#include "core/directory_monitor.h"

#include "core/file_tailer.h"
#include "core/file_watcher.h"
#include "parser/log_parser.h"
#include "storage/log_storage.h"

#include <QMetaObject>

#include <chrono>
#include <sstream>
#include <utility>

namespace logmanager {

struct DirectoryMonitor::TrackedFile {
    FileTailer tailer;
    std::string pending;
};

DirectoryMonitor::DirectoryMonitor(QObject* parent) : QObject(parent) {}
DirectoryMonitor::~DirectoryMonitor() { stop(); }

bool DirectoryMonitor::start(const MonitorSource& source, const std::string& db_path,
                             ParseFormat format, std::optional<RegexFormat> regex,
                             bool use_rdcw) {
    stop();
    std::error_code error;
    if (!std::filesystem::is_directory(source.directory, error) || error) return false;
    source_ = source;
    db_path_ = db_path;
    format_ = format;
    regex_ = std::move(regex);
    use_rdcw_ = use_rdcw;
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
                    storage.replace_source_file(current->first.string(), {}, &error);
                    if (!error.empty()) throw std::runtime_error(error);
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
                    ++added;
                    newest = path;
                }
                auto state = entry->second.tailer.Poll();
                if (state.status == TailerState::Status::OpenError) continue;
                if (state.status == TailerState::Status::Truncated ||
                    state.status == TailerState::Status::Replaced) {
                    std::string error;
                    storage.replace_source_file(path.string(), {}, &error);
                    if (!error.empty()) throw std::runtime_error(error);
                    entry->second.pending.clear();
                }
                if (state.status != TailerState::Status::Added || state.new_text.empty()) continue;

                entry->second.pending += state.new_text;
                const auto last_newline = entry->second.pending.find_last_of('\n');
                if (last_newline == std::string::npos) continue;
                const auto complete = entry->second.pending.substr(0, last_newline + 1);
                entry->second.pending.erase(0, last_newline + 1);
                std::istringstream stream(complete);
                auto parsed = regex_ ? LogParser::parse_stream(stream, *regex_)
                                     : LogParser::parse_stream(stream, format_);
                for (auto& record : parsed.records) record.source_file = path.string();
                if (parsed.records.empty()) continue;
                std::string error;
                const auto count = storage.append_batch(parsed.records, &error);
                if (!error.empty()) throw std::runtime_error(error);
                QMetaObject::invokeMethod(this, [this, count] { emit rowsAppended(static_cast<int>(count)); },
                                          Qt::QueuedConnection);
            }

            if (added != 0 || removed != 0) {
                QMetaObject::invokeMethod(this, [this, added, removed, newest] {
                    emit sourceChanged(added, removed, QString::fromStdString(newest.string()));
                }, Qt::QueuedConnection);
            }
        }
    } catch (const std::exception& ex) {
        stopping_ = true;
        const auto message = QString::fromLocal8Bit(ex.what());
        QMetaObject::invokeMethod(this, [this, message] { emit monitorError(message); }, Qt::QueuedConnection);
    }
}

}  // namespace logmanager
