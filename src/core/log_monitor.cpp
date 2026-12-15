#include "core/log_monitor.h"

#include "core/file_tailer.h"
#include "parser/log_parser.h"
#include "storage/log_storage.h"

#include <QMetaObject>
#include <chrono>
#include <sstream>

namespace logmanager {
LogMonitor::LogMonitor(QObject* parent) : QObject(parent) {}
LogMonitor::~LogMonitor() { stop(); }

bool LogMonitor::start(const std::filesystem::path& file, const std::string& db_path,
                       ParseFormat format, std::optional<RegexFormat> regex) {
    stop();
    FileTailer probe;
    if (!probe.Open(file)) return false;
    file_ = file; db_path_ = db_path; format_ = format; regex_ = std::move(regex);
    stopping_ = false; appended_count_ = 0; parse_error_count_ = 0;
    append_latency_us_ = 0; append_batches_ = 0; error_.clear();
    worker_ = std::thread(&LogMonitor::run, this);
    return true;
}

void LogMonitor::stop() {
    stopping_ = true;
    if (worker_.joinable()) worker_.join();
}

double LogMonitor::average_append_latency_ms() const noexcept {
    const auto batches = append_batches_.load();
    return batches ? static_cast<double>(append_latency_us_.load()) / batches / 1000.0 : 0.0;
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
        std::string pending;
        while (!stopping_) {
            const auto state = tailer.Poll();
            if (state.status == TailerState::Status::OpenError) throw std::runtime_error("Monitored file became unavailable");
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
                    if (!parsed.records.empty()) {
                        const auto started = std::chrono::steady_clock::now();
                        std::string error;
                        const auto count = storage.append_batch(parsed.records, &error);
                        if (!error.empty()) throw std::runtime_error(error);
                        append_latency_us_ += static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count());
                        ++append_batches_; appended_count_ += count;
                        QMetaObject::invokeMethod(this, [this, count] { emit recordsAppended(static_cast<int>(count)); }, Qt::QueuedConnection);
                    }
                }
            }
            for (int i = 0; i < 50 && !stopping_; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
    } catch (const std::exception& ex) {
        stopping_ = true;
        const auto message = QString::fromLocal8Bit(ex.what());
        QMetaObject::invokeMethod(this, [this, message] { error_ = message; emit monitorError(message); }, Qt::QueuedConnection);
    }
}
}  // namespace logmanager
