#include "core/file_watcher.h"

#include <chrono>
#include <array>
#include <cstddef>
#include <condition_variable>
#include <cwchar>
#include <mutex>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace logmanager {

PollingFileWatcher::~PollingFileWatcher() { Stop(); }

bool PollingFileWatcher::Start(const std::filesystem::path& file, FileChangeNotify notify) {
    Stop();
    if (file.empty() || !notify) return false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        file_ = file;
        notify_ = std::move(notify);
        stopping_ = false;
    }
    thread_ = std::thread(&PollingFileWatcher::run, this);
    return true;
}

void PollingFileWatcher::Stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
    }
    condition_.notify_all();
    if (thread_.joinable()) thread_.join();
    std::lock_guard<std::mutex> lock(mutex_);
    notify_ = {};
    file_.clear();
}

void PollingFileWatcher::run() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (!stopping_) {
        if (condition_.wait_for(lock, std::chrono::milliseconds(500), [this] { return stopping_; })) break;
        auto notify = notify_;
        lock.unlock();
        if (notify) notify();
        lock.lock();
    }
}

RdcwFileWatcher::~RdcwFileWatcher() { Stop(); }

#ifndef _WIN32

bool RdcwFileWatcher::Start(const std::filesystem::path& file, FileChangeNotify notify) {
    return fallback_.Start(file, std::move(notify));
}

bool RdcwFileWatcher::StartDirectory(const std::filesystem::path& directory, FileChangeNotify notify) {
    return fallback_.Start(directory, std::move(notify));
}

void RdcwFileWatcher::Stop() { fallback_.Stop(); }

#else

bool RdcwFileWatcher::Start(const std::filesystem::path& file, FileChangeNotify notify) {
    return start(file, std::move(notify), false);
}

bool RdcwFileWatcher::StartDirectory(const std::filesystem::path& directory, FileChangeNotify notify) {
    return start(directory, std::move(notify), true);
}

bool RdcwFileWatcher::start(const std::filesystem::path& path, FileChangeNotify notify,
                            bool watch_directory) {
    Stop();
    if (path.empty() || !notify) return false;
    if (watch_directory) {
        std::error_code error;
        if (!std::filesystem::is_directory(path, error) || error) return false;
    }
    const auto directory = watch_directory
        ? path
        : (path.parent_path().empty() ? std::filesystem::current_path() : path.parent_path());
    const HANDLE directory_handle = CreateFileW(
        directory.c_str(), FILE_LIST_DIRECTORY,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    if (directory_handle == INVALID_HANDLE_VALUE) return false;
    const HANDLE stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    const HANDLE io_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stop_event || !io_event) {
        if (stop_event) CloseHandle(stop_event);
        if (io_event) CloseHandle(io_event);
        CloseHandle(directory_handle);
        return false;
    }
    file_ = path;
    notify_ = std::move(notify);
    watch_directory_ = watch_directory;
    directory_handle_ = directory_handle;
    stop_event_ = stop_event;
    io_event_ = io_event;
    thread_ = std::thread(&RdcwFileWatcher::run, this);
    return true;
}

void RdcwFileWatcher::Stop() {
    const HANDLE stop_event = static_cast<HANDLE>(stop_event_);
    if (stop_event) SetEvent(stop_event);
    if (thread_.joinable()) thread_.join();
    if (directory_handle_) CloseHandle(static_cast<HANDLE>(directory_handle_));
    if (stop_event_) CloseHandle(static_cast<HANDLE>(stop_event_));
    if (io_event_) CloseHandle(static_cast<HANDLE>(io_event_));
    directory_handle_ = nullptr;
    stop_event_ = nullptr;
    io_event_ = nullptr;
    watch_directory_ = false;
    notify_ = {};
    file_.clear();
}

bool RdcwFileWatcher::is_target_file(const wchar_t* name, std::size_t length) const {
    if (watch_directory_) return true;
    const auto target = file_.filename().wstring();
    return target.size() == length && _wcsnicmp(name, target.c_str(), length) == 0;
}

void RdcwFileWatcher::run() {
    HANDLE handles[] = {static_cast<HANDLE>(stop_event_), static_cast<HANDLE>(io_event_)};
    alignas(DWORD) std::array<std::byte, 16 * 1024> buffer{};
    WIN32_FILE_ATTRIBUTE_DATA previous{};
    bool had_previous = GetFileAttributesExW(file_.c_str(), GetFileExInfoStandard, &previous) != FALSE;
    while (true) {
        ResetEvent(handles[1]);
        OVERLAPPED overlapped{};
        overlapped.hEvent = handles[1];
        const BOOL requested = ReadDirectoryChangesW(
            static_cast<HANDLE>(directory_handle_), buffer.data(), static_cast<DWORD>(buffer.size()), FALSE,
            FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE,
            nullptr, &overlapped, nullptr);
        if (requested == FALSE && GetLastError() != ERROR_IO_PENDING) return;
        DWORD result = WAIT_TIMEOUT;
        while (result == WAIT_TIMEOUT) {
            result = WaitForMultipleObjects(2, handles, FALSE, 25);
            if (result == WAIT_OBJECT_0) {
                CancelIoEx(static_cast<HANDLE>(directory_handle_), &overlapped);
                return;
            }
            if (result != WAIT_TIMEOUT) break;
            WIN32_FILE_ATTRIBUTE_DATA attributes{};
            const bool exists = GetFileAttributesExW(file_.c_str(), GetFileExInfoStandard, &attributes) != FALSE;
            const bool changed = exists != had_previous ||
                (exists && (attributes.nFileSizeHigh != previous.nFileSizeHigh ||
                            attributes.nFileSizeLow != previous.nFileSizeLow ||
                            attributes.ftLastWriteTime.dwHighDateTime != previous.ftLastWriteTime.dwHighDateTime ||
                            attributes.ftLastWriteTime.dwLowDateTime != previous.ftLastWriteTime.dwLowDateTime));
            if (changed) {
                previous = attributes;
                had_previous = exists;
                auto notify = notify_;
                if (notify) notify();
            }
        }
        if (result != WAIT_OBJECT_0 + 1) return;
        DWORD transferred = 0;
        if (GetOverlappedResult(static_cast<HANDLE>(directory_handle_), &overlapped, &transferred, FALSE) == FALSE) {
            const auto error = GetLastError();
            if (error == ERROR_NOTIFY_ENUM_DIR) {
                auto notify = notify_;
                if (notify) notify();
                continue;
            }
            return;
        }
        auto* current = reinterpret_cast<FILE_NOTIFY_INFORMATION*>(buffer.data());
        while (transferred >= offsetof(FILE_NOTIFY_INFORMATION, FileName)) {
            const auto name_length = current->FileNameLength / sizeof(wchar_t);
            if (is_target_file(current->FileName, name_length)) {
                WIN32_FILE_ATTRIBUTE_DATA attributes{};
                if (GetFileAttributesExW(file_.c_str(), GetFileExInfoStandard, &attributes) != FALSE) {
                    previous = attributes;
                    had_previous = true;
                }
                auto notify = notify_;
                if (notify) notify();
            }
            if (current->NextEntryOffset == 0 || current->NextEntryOffset >= transferred) break;
            transferred -= current->NextEntryOffset;
            current = reinterpret_cast<FILE_NOTIFY_INFORMATION*>(
                reinterpret_cast<std::byte*>(current) + current->NextEntryOffset);
        }
    }
}

#endif

std::unique_ptr<FileWatcher> make_file_watcher(bool use_rdcw) {
#ifdef _WIN32
    if (use_rdcw) return std::make_unique<RdcwFileWatcher>();
    return std::make_unique<PollingFileWatcher>();
#else
    (void)use_rdcw;
    return std::make_unique<PollingFileWatcher>();
#endif
}

}  // namespace logmanager
