#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace logmanager {

using FileChangeNotify = std::function<void()>;

class FileWatcher {
public:
    virtual ~FileWatcher() = default;
    virtual bool Start(const std::filesystem::path& file, FileChangeNotify notify) = 0;
    virtual void Stop() = 0;
};

class PollingFileWatcher final : public FileWatcher {
public:
    ~PollingFileWatcher() override;
    bool Start(const std::filesystem::path& file, FileChangeNotify notify) override;
    void Stop() override;

private:
    void run();

    std::filesystem::path file_;
    FileChangeNotify notify_;
    std::mutex mutex_;
    std::condition_variable condition_;
    bool stopping_ = false;
    std::thread thread_;
};

class RdcwFileWatcher final : public FileWatcher {
public:
    ~RdcwFileWatcher() override;
    bool Start(const std::filesystem::path& file, FileChangeNotify notify) override;
    void Stop() override;

private:
#ifdef _WIN32
    void run();
    bool is_target_file(const wchar_t* name, std::size_t length) const;

    std::filesystem::path file_;
    FileChangeNotify notify_;
    void* directory_handle_ = nullptr;
    void* stop_event_ = nullptr;
    void* io_event_ = nullptr;
    bool watch_directory_ = false;
    std::thread thread_;
#else
    PollingFileWatcher fallback_;
#endif
};

std::unique_ptr<FileWatcher> make_file_watcher(bool use_rdcw);

}  // namespace logmanager
