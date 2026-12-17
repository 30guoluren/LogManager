#include "core/directory_monitor.h"
#include "core/native_path.h"
#include "core/trace_extractor.h"

#include "core/file_tailer.h"
#include "core/file_watcher.h"
#include "core/writer_timestamp.h"
#include "parser/log_parser.h"
#include "storage/log_storage.h"

#include <QMetaObject>

#include <chrono>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include <utility>

namespace logmanager {

struct DirectoryMonitor::TrackedFile {
    FileTailer tailer;
    std::string pending;
    std::uint64_t consumed_offset = 0;
};

namespace {
struct Snapshot { std::uintmax_t size; std::int64_t mtime; std::uint64_t offset; };
std::string hex_path(const std::string& value) {
    static constexpr char digits[] = "0123456789abcdef";
    std::string result; result.reserve(value.size() * 2);
    for (unsigned char ch : value) { result += digits[ch >> 4]; result += digits[ch & 15]; }
    return result;
}
std::string unhex_path(const std::string& value) {
    std::string result;
    for (std::size_t i = 0; i + 1 < value.size(); i += 2)
        result += static_cast<char>(std::stoi(value.substr(i, 2), nullptr, 16));
    return result;
}
std::map<std::string, Snapshot> load_snapshot(const std::string& file) {
    std::map<std::string, Snapshot> result;
    std::ifstream input(file);
    std::string path; Snapshot item{};
    while (input >> path >> item.size >> item.mtime >> item.offset)
        result.emplace(unhex_path(path), item);
    return result;
}
void save_snapshot(const std::string& file, const std::map<std::string, Snapshot>& entries) {
    const auto temporary = file + ".tmp";
    { std::ofstream output(temporary, std::ios::trunc);
      if (!output) return;
      for (const auto& [path, item] : entries)
          output << hex_path(path) << '\t' << item.size << '\t' << item.mtime << '\t' << item.offset << '\n';
      output.flush(); if (!output) return; }
    std::error_code error;
    std::filesystem::rename(temporary, file, error);
    if (error) { std::filesystem::remove(file, error); error.clear(); std::filesystem::rename(temporary, file, error); }
}
std::int64_t mtime_ticks(const std::filesystem::path& path) {
    std::error_code error;
    const auto time = std::filesystem::last_write_time(path, error);
    return error ? 0 : static_cast<std::int64_t>(time.time_since_epoch().count());
}
// Path keys for the snapshot map, SQLite source_file values, and status-bar
// display must be the OS native/ANSI byte form (to_native_bytes): that is what
// LogStorage and QFile::encodeName expect. The legacy path.string() call threw
// filesystem_error ("Cannot convert character sequence: Illegal byte sequence")
// on MinGW once a path contained non-ASCII characters, e.g. the Chinese folder
// "闲聊", which took the whole worker thread — and thus the GUI process — down.
}

DirectoryMonitor::DirectoryMonitor(QObject* parent) : QObject(parent) {}
DirectoryMonitor::~DirectoryMonitor() { stop(); }

std::size_t DirectoryMonitor::capture_latency_sample_count() const noexcept {
    std::lock_guard<std::mutex> lock(latency_mutex_);
    return capture_latency_us_.size();
}

double DirectoryMonitor::percentile_capture_latency_ms(double percentile) const noexcept {
    std::vector<std::uint64_t> samples;
    { std::lock_guard<std::mutex> lock(latency_mutex_); samples = capture_latency_us_; }
    if (samples.empty()) return 0.0;
    std::sort(samples.begin(), samples.end());
    const auto rank = static_cast<std::size_t>(std::ceil(std::clamp(percentile, 0.0, 1.0) * samples.size()));
    return static_cast<double>(samples[rank == 0 ? 0 : std::min(rank - 1, samples.size() - 1)]) / 1000.0;
}

bool DirectoryMonitor::start(const MonitorSource& source, const std::string& db_path,
                             ParseFormat format, std::optional<RegexFormat> regex,
                             bool use_rdcw, bool from_beginning) {
    stop();
    std::error_code error;
    if (!std::filesystem::is_directory(source.directory, error) || error) return false;
    source_ = source;
    db_path_ = db_path;
    format_ = format;
    regex_ = std::move(regex);
    use_rdcw_ = use_rdcw;
    from_beginning_ = from_beginning;
    parse_error_count_ = 0;
    emitted_parse_error_count_ = 0;
    { std::lock_guard<std::mutex> lock(latency_mutex_); capture_latency_us_.clear(); }
    stopping_ = false;
    {
        std::lock_guard<std::mutex> lock(wake_mutex_);
        wake_requested_ = true;
    }
    worker_ = std::thread(&DirectoryMonitor::run, this);
    return true;
}

void DirectoryMonitor::stop() {
    stopping_ = true;
    wake_condition_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void DirectoryMonitor::run() {
    try {
        auto snapshot_path = std::filesystem::path(db_path_);
        snapshot_path.replace_extension(".meta");
        const auto snapshot_file = to_native_bytes(snapshot_path);
        // A from_beginning run intentionally bypasses the saved snapshot so the
        // existing files are re-read from zero; storage.replace_source_file
        // clears their old rows first, so a re-scan never duplicates rows. The
        // freshly consumed offsets are still saved below, so later normal
        // restarts resume as usual.
        auto snapshot = from_beginning_ ? std::map<std::string, Snapshot>{} : load_snapshot(snapshot_file);
        LogStorage storage(db_path_);
        const auto init_error = storage.init();
        if (!init_error.empty()) throw std::runtime_error(init_error);

        auto watcher = make_file_watcher(use_rdcw_);
        const auto notify = [this] {
            {
                std::lock_guard<std::mutex> lock(wake_mutex_);
                wake_requested_ = true;
            }
            wake_condition_.notify_one();
        };
        if (!watcher->StartDirectory(source_.directory, notify)) {
            watcher = make_file_watcher(false);
            if (!watcher->StartDirectory(source_.directory, notify))
                throw std::runtime_error("Unable to start directory file watcher");
        }

        std::map<std::filesystem::path, TrackedFile> tracked;
        while (!stopping_) {
            {
                std::unique_lock<std::mutex> lock(wake_mutex_);
                wake_condition_.wait_for(lock, std::chrono::seconds(2), [this] {
                    return stopping_ || wake_requested_;
                });
                wake_requested_ = false;
            }
            if (stopping_) break;

            const auto paths = enumerate(source_);
            std::map<std::filesystem::path, bool> present;
            for (const auto& path : paths) present.emplace(path, true);

            int added = 0;
            int removed = 0;
            std::filesystem::path newest;

            for (auto current = tracked.begin(); current != tracked.end();) {
                if (present.find(current->first) == present.end()) {
                    std::string error;
                    storage.replace_source_file(to_native_bytes(current->first), {}, &error);
                    if (!error.empty()) throw std::runtime_error(error);
                    snapshot.erase(to_native_bytes(current->first));
                    current = tracked.erase(current);
                    ++removed;
                } else {
                    ++current;
                }
            }

            for (const auto& path : paths) {
                auto [entry, inserted] = tracked.try_emplace(path);
                if (inserted) {
                    if (!entry->second.tailer.Open(path)) {
                        tracked.erase(entry);
                        continue;
                    }
                    const auto saved = snapshot.find(to_native_bytes(path));
                    std::error_code size_error;
                    const auto size = std::filesystem::file_size(path, size_error);
                    if (saved != snapshot.end() && !size_error && size >= saved->second.size &&
                        mtime_ticks(path) == saved->second.mtime && entry->second.tailer.Seek(saved->second.offset)) {
                        entry->second.consumed_offset = saved->second.offset;
                    } else {
                        std::string error;
                        storage.replace_source_file(to_native_bytes(path), {}, &error);
                        if (!error.empty()) throw std::runtime_error(error);
                    }
                    ++added;
                    newest = path;
                }
                auto state = entry->second.tailer.Poll();
                if (state.status == TailerState::Status::OpenError) continue;
                if (state.status == TailerState::Status::Truncated ||
                    state.status == TailerState::Status::Replaced) {
                    std::string error;
                    storage.replace_source_file(to_native_bytes(path), {}, &error);
                    if (!error.empty()) throw std::runtime_error(error);
                    entry->second.pending.clear();
                    entry->second.consumed_offset = 0;
                }
                if (state.status != TailerState::Status::Added || state.new_text.empty()) continue;

                const auto captured_us = std::chrono::duration_cast<std::chrono::microseconds>(
                    std::chrono::system_clock::now().time_since_epoch()).count();
                entry->second.pending += state.new_text;
                const auto last_newline = entry->second.pending.find_last_of('\n');
                if (last_newline == std::string::npos) continue;
                const auto complete = entry->second.pending.substr(0, last_newline + 1);
                entry->second.pending.erase(0, last_newline + 1);
                entry->second.consumed_offset = entry->second.tailer.offset() - entry->second.pending.size();
                std::istringstream stream(complete);
                auto parsed = regex_ ? LogParser::parse_stream(stream, *regex_)
                                     : LogParser::parse_stream(stream, format_);
                extract_trace_ids(parsed.records, regex_);
                const auto total_parse_errors = parse_error_count_.load() + parsed.error_count;
                parse_error_count_ = total_parse_errors;
                if (total_parse_errors != emitted_parse_error_count_) {
                    emitted_parse_error_count_ = total_parse_errors;
                    QMetaObject::invokeMethod(this, [this, total_parse_errors] {
                        emit parseErrorCount(total_parse_errors);
                    }, Qt::QueuedConnection);
                }
                for (auto& record : parsed.records) record.source_file = to_native_bytes(path);
                {
                    std::lock_guard<std::mutex> lock(latency_mutex_);
                    for (const auto& record : parsed.records) {
                        if (const auto written = writer_timestamp_us(record.message); written && captured_us >= 0 &&
                            static_cast<std::uint64_t>(captured_us) >= *written)
                            capture_latency_us_.push_back(static_cast<std::uint64_t>(captured_us) - *written);
                    }
                }
                if (parsed.records.empty()) continue;
                std::string error;
                const auto count = storage.append_batch(parsed.records, &error);
                if (!error.empty()) throw std::runtime_error(error);
                QMetaObject::invokeMethod(this, [this, count] { emit rowsAppended(static_cast<int>(count)); },
                                          Qt::QueuedConnection);
            }

            for (const auto& [path, file] : tracked) {
                std::error_code size_error;
                const auto size = std::filesystem::file_size(path, size_error);
                if (!size_error) snapshot[to_native_bytes(path)] = {size, mtime_ticks(path), file.consumed_offset};
            }
            save_snapshot(snapshot_file, snapshot);

            if (added != 0 || removed != 0) {
                QMetaObject::invokeMethod(this, [this, added, removed, newest] {
                    emit sourceChanged(added, removed, QString::fromLocal8Bit(to_native_bytes(newest).c_str()));
                }, Qt::QueuedConnection);
            }
        }
        for (const auto& [path, file] : tracked) {
            std::error_code size_error;
            const auto size = std::filesystem::file_size(path, size_error);
            if (!size_error) snapshot[to_native_bytes(path)] = {size, mtime_ticks(path), file.consumed_offset};
        }
        save_snapshot(snapshot_file, snapshot);
    } catch (const std::exception& ex) {
        stopping_ = true;
        last_error_ = ex.what();
        const auto message = QString::fromLocal8Bit(ex.what());
        QMetaObject::invokeMethod(this, [this, message] { emit monitorError(message); }, Qt::QueuedConnection);
    }
}

}  // namespace logmanager
