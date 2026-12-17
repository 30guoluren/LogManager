#pragma once

#include "core/monitor_source.h"
#include "parser/log_format.h"

#include <QObject>
#include <atomic>
#include <condition_variable>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <cstdint>
#include <vector>

namespace logmanager {

class DirectoryMonitor final : public QObject {
    Q_OBJECT
public:
    explicit DirectoryMonitor(QObject* parent = nullptr);
    ~DirectoryMonitor() override;

    bool start(const MonitorSource& source, const std::string& db_path,
               ParseFormat format = ParseFormat::Text,
               std::optional<RegexFormat> regex = std::nullopt,
               bool use_rdcw = true,
               bool from_beginning = false);
    void stop();
    std::size_t parse_error_count() const noexcept { return parse_error_count_.load(); }
    std::size_t capture_latency_sample_count() const noexcept;
    double percentile_capture_latency_ms(double percentile) const noexcept;
    // Set directly on the worker thread when it terminates via exception;
    // safe to read after stop() has joined the worker.
    const std::string& last_error() const noexcept { return last_error_; }

signals:
    void rowsAppended(int count);
    void sourceChanged(int added, int removed, const QString& newest_path);
    void monitorError(const QString& message);
    // Cumulative parse-error total for this run; emitted when it changes so the
    // UI can surface why a monitored directory produced no rows.
    void parseErrorCount(std::size_t total);

private:
    struct TrackedFile;
    void run();

    MonitorSource source_;
    std::string db_path_;
    ParseFormat format_ = ParseFormat::Text;
    std::optional<RegexFormat> regex_;
    bool use_rdcw_ = true;
    bool from_beginning_ = false;
    std::thread worker_;
    std::atomic<bool> stopping_{false};
    std::mutex wake_mutex_;
    std::condition_variable wake_condition_;
    bool wake_requested_ = false;
    std::atomic<std::size_t> parse_error_count_{0};
    std::atomic<std::size_t> emitted_parse_error_count_{0};
    mutable std::mutex latency_mutex_;
    std::vector<std::uint64_t> capture_latency_us_;
    std::string last_error_;  // written by the worker thread; valid after stop()
};

}  // namespace logmanager
