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

namespace logmanager {

class DirectoryMonitor final : public QObject {
    Q_OBJECT
public:
    explicit DirectoryMonitor(QObject* parent = nullptr);
    ~DirectoryMonitor() override;

    bool start(const MonitorSource& source, const std::string& db_path,
               ParseFormat format = ParseFormat::Text,
               std::optional<RegexFormat> regex = std::nullopt,
               bool use_rdcw = true);
    void stop();

signals:
    void rowsAppended(int count);
    void sourceChanged(int added, int removed, const QString& newest_path);
    void monitorError(const QString& message);

private:
    struct TrackedFile;
    void run();

    MonitorSource source_;
    std::string db_path_;
    ParseFormat format_ = ParseFormat::Text;
    std::optional<RegexFormat> regex_;
    bool use_rdcw_ = true;
    std::thread worker_;
    std::atomic<bool> stopping_{false};
    std::mutex wake_mutex_;
    std::condition_variable wake_condition_;
    bool wake_requested_ = false;
};

}  // namespace logmanager
