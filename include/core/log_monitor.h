#pragma once

#include "parser/log_format.h"

#include <QObject>
#include <QString>
#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <mutex>
#include <vector>
#include <condition_variable>

namespace logmanager {
class LogStorage;

class LogMonitor final : public QObject {
    Q_OBJECT
public:
    explicit LogMonitor(QObject* parent = nullptr);
    ~LogMonitor() override;
    bool start(const std::filesystem::path& file, const std::string& db_path,
               ParseFormat format = ParseFormat::Text,
               std::optional<RegexFormat> regex = std::nullopt,
               bool use_rdcw = true);
    void stop();
    std::size_t appended_count() const noexcept { return appended_count_.load(); }
    std::size_t parse_error_count() const noexcept { return parse_error_count_.load(); }
    double average_append_latency_ms() const noexcept;
    std::size_t capture_latency_sample_count() const noexcept;
    std::size_t watcher_notification_count() const noexcept { return watcher_notification_count_.load(); }
    double percentile_capture_latency_ms(double percentile) const noexcept;
    QString error() const;

signals:
    void recordsAppended(int count);
    void fileStateChanged(int status);
    void monitorError(const QString& message);

private:
    void run();
    std::filesystem::path file_;
    std::string db_path_;
    ParseFormat format_ = ParseFormat::Text;
    std::optional<RegexFormat> regex_;
    bool use_rdcw_ = true;
    std::thread worker_;
    std::atomic<bool> stopping_{false};
    std::atomic<std::size_t> appended_count_{0};
    std::atomic<std::size_t> parse_error_count_{0};
    std::atomic<std::uint64_t> append_latency_us_{0};
    std::atomic<std::size_t> append_batches_{0};
    std::atomic<std::size_t> watcher_notification_count_{0};
    mutable std::mutex capture_latency_mutex_;
    std::vector<std::uint64_t> capture_latency_us_;
    std::mutex watcher_mutex_;
    std::condition_variable watcher_condition_;
    bool file_change_notified_ = false;
    QString error_;
};
}  // namespace logmanager
