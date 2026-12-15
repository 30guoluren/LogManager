#include "core/log_monitor.h"

#include "core/file_tailer.h"
#include "core/file_watcher.h"
#include "parser/log_parser.h"
#include "storage/log_storage.h"

#include <QMetaObject>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cmath>
#include <sstream>

namespace {

std::optional<std::uint64_t> writer_timestamp_us(const std::string& message) {
    constexpr char marker[] = "[__write_us=";
    const auto begin = message.find(marker);
    if (begin == std::string::npos) return std::nullopt;
    const auto value_begin = begin + sizeof(marker) - 1;
    const auto value_end = message.find(']', value_begin);
    if (value_end == std::string::npos || value_end == value_begin) return std::nullopt;
    try {
        std::size_t parsed = 0;
        const auto value = std::stoull(message.substr(value_begin, value_end - value_begin), &parsed);
        return parsed == value_end - value_begin ? std::optional<std::uint64_t>(value) : std::nullopt;
    } catch (...) {
        return std::nullopt;
    }
}

}  // namespace

namespace logmanager {
LogMonitor::LogMonitor(QObject* parent) : QObject(parent) {}
LogMonitor::~LogMonitor() { stop(); }

bool LogMonitor::start(const std::filesystem::path& file, const std::string& db_path,
                       ParseFormat format, std::optional<RegexFormat> regex, bool use_rdcw) {
    stop();
    FileTailer probe;
    if (!probe.Open(file)) return false;
    file_ = file; db_path_ = db_path; format_ = format; regex_ = std::move(regex); use_rdcw_ = use_rdcw;
    stopping_ = false; appended_count_ = 0; parse_error_count_ = 0;
    append_latency_us_ = 0; append_batches_ = 0; error_.clear();
    watcher_notification_count_ = 0;
    {
        std::lock_guard<std::mutex> lock(watcher_mutex_);
        file_change_notified_ = false;
    }
    {
        std::lock_guard<std::mutex> lock(capture_latency_mutex_);
        capture_latency_us_.clear();
    }
    worker_ = std::thread(&LogMonitor::run, this);
    return true;
}

void LogMonitor::stop() {
    stopping_ = true;
    watcher_condition_.notify_all();
    if (worker_.joinable()) worker_.join();
}

double LogMonitor::average_append_latency_ms() const noexcept {
    const auto batches = append_batches_.load();
    return batches != 0 ? static_cast<double>(append_latency_us_.load()) / batches / 1000.0 : 0.0;
}

std::size_t LogMonitor::capture_latency_sample_count() const noexcept {
    std::lock_guard<std::mutex> lock(capture_latency_mutex_);
    return capture_latency_us_.size();
}

double LogMonitor::percentile_capture_latency_ms(double percentile) const noexcept {
    std::vector<std::uint64_t> samples;
    {
        std::lock_guard<std::mutex> lock(capture_latency_mutex_);
        samples = capture_latency_us_;
    }
    if (samples.empty()) return 0.0;
    std::sort(samples.begin(), samples.end());
    const auto rank = static_cast<std::size_t>(std::ceil(std::clamp(percentile, 0.0, 1.0) * samples.size()));
    const auto index = rank == 0 ? 0 : std::min(rank - 1, samples.size() - 1);
    return static_cast<double>(samples[index]) / 1000.0;
}

QString LogMonitor::error() const { return error_; }

void LogMonitor::run() {
    try {
        FileTailer tailer;
        if (!tailer.Open(file_)) throw std::runtime_error("Unable to open monitored file");
        (void)tailer.Poll();  // Existing bytes were imported when the file was opened.
        LogStorage storage(db_path_);
        const auto init_error = storage.init();
        if (!init_error.empty()) throw std::runtime_error(init_error);
        auto watcher = make_file_watcher(use_rdcw_);
        if (!watcher->Start(file_, [this] {
                ++watcher_notification_count_;
                {
                    std::lock_guard<std::mutex> lock(watcher_mutex_);
                    file_change_notified_ = true;
                }
                watcher_condition_.notify_one();
            })) {
            if (use_rdcw_) {
                watcher = make_file_watcher(false);
                if (!watcher->Start(file_, [this] {
                        ++watcher_notification_count_;
                        {
                            std::lock_guard<std::mutex> lock(watcher_mutex_);
                            file_change_notified_ = true;
                        }
                        watcher_condition_.notify_one();
                    })) throw std::runtime_error("Unable to start file watcher");
            } else {
                throw std::runtime_error("Unable to start file watcher");
            }
        }
        std::string pending;
        bool replace_pending = false;
        while (!stopping_) {
            {
                std::unique_lock<std::mutex> lock(watcher_mutex_);
                watcher_condition_.wait_for(lock, std::chrono::seconds(2), [this] {
                    return stopping_ || file_change_notified_;
                });
                file_change_notified_ = false;
            }
            if (stopping_) break;
            const auto state = tailer.Poll();
            if (state.status == TailerState::Status::OpenError) throw std::runtime_error("Monitored file became unavailable");
            const auto captured_at = std::chrono::system_clock::now();
            if (state.status == TailerState::Status::Truncated || state.status == TailerState::Status::Replaced) {
                pending.clear();
                replace_pending = true;
                std::string error;
                storage.replace_source_file(file_.string(), {}, &error);
                if (!error.empty()) throw std::runtime_error(error);
                const auto status = static_cast<int>(state.status);
                QMetaObject::invokeMethod(this, [this, status] { emit fileStateChanged(status); }, Qt::QueuedConnection);
            }
            if (state.status == TailerState::Status::Added && !state.new_text.empty()) {
                pending += state.new_text;
                const auto last_newline = pending.find_last_of('\n');
                if (last_newline != std::string::npos) {
                    const auto complete = pending.substr(0, last_newline + 1);
                    pending.erase(0, last_newline + 1);
                    std::istringstream stream(complete);
                    auto parsed = regex_ ? LogParser::parse_stream(stream, *regex_) : LogParser::parse_stream(stream, format_);
                    parse_error_count_ += parsed.error_count;
                    for (auto& record : parsed.records) record.source_file = file_.string();
                    const auto captured_us = std::chrono::duration_cast<std::chrono::microseconds>(
                        captured_at.time_since_epoch()).count();
                    {
                        std::lock_guard<std::mutex> lock(capture_latency_mutex_);
                        for (const auto& record : parsed.records) {
                            if (const auto written_us = writer_timestamp_us(record.message)) {
                                if (captured_us >= static_cast<std::int64_t>(*written_us))
                                    capture_latency_us_.push_back(static_cast<std::uint64_t>(captured_us) - *written_us);
                            }
                        }
                    }
                    if (!parsed.records.empty()) {
                        const auto started = std::chrono::steady_clock::now();
                        std::string error;
                        const auto count = replace_pending
                            ? storage.replace_source_file(file_.string(), parsed.records, &error)
                            : storage.append_batch(parsed.records, &error);
                        if (!error.empty()) throw std::runtime_error(error);
                        replace_pending = false;
                        append_latency_us_ += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count());
                        ++append_batches_; appended_count_ += count;
                        QMetaObject::invokeMethod(this, [this, count] { emit recordsAppended(static_cast<int>(count)); }, Qt::QueuedConnection);
                    }
                }
            }
            {
                // Cooldown throttles repeated polls; a new watcher notification or
                // stop preempts it within 10ms so detection latency stays far below
                // the 500ms polling period.
                std::unique_lock<std::mutex> lock(watcher_mutex_);
                for (int i = 0; i < 50; ++i) {
                    if (stopping_ || file_change_notified_) break;
                    watcher_condition_.wait_for(lock, std::chrono::milliseconds(10));
                }
            }
        }
    } catch (const std::exception& ex) {
        stopping_ = true;
        watcher_condition_.notify_all();
        const auto message = QString::fromLocal8Bit(ex.what());
        QMetaObject::invokeMethod(this, [this, message] { error_ = message; emit monitorError(message); }, Qt::QueuedConnection);
    }
}
}  // namespace logmanager
