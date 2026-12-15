#include "core/file_tailer.h"

#include <algorithm>
#include <fstream>
#include <system_error>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace logmanager {
namespace {

std::string identify_file(const std::filesystem::path& path) {
#ifdef _WIN32
    HANDLE handle = CreateFileW(path.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                                nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) return {};
    BY_HANDLE_FILE_INFORMATION info{};
    const BOOL ok = GetFileInformationByHandle(handle, &info);
    CloseHandle(handle);
    if (ok == FALSE) return {};
    return std::to_string(info.dwVolumeSerialNumber) + ":" +
           std::to_string(info.nFileIndexHigh) + ":" + std::to_string(info.nFileIndexLow);
#else
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) return {};
    const auto modified = std::filesystem::last_write_time(path, ec);
    if (ec) return {};
    return std::to_string(size) + ":" + std::to_string(modified.time_since_epoch().count());
#endif
}

}  // namespace

bool FileTailer::Open(const std::filesystem::path& path) {
    path_ = path;
    offset_ = 0;
    tail_cache_.clear();
    file_id_ = identify_file(path_);
    opened_ = !file_id_.empty();
    unavailable_ = false;
    return opened_;
}

bool FileTailer::refresh_identity() {
    const auto id = identify_file(path_);
    if (id.empty()) return false;
    file_id_ = id;
    return true;
}

bool FileTailer::read_at(std::uint64_t offset, std::size_t count, std::string& output) const {
    std::ifstream input(path_, std::ios::binary);
    if (!input) return false;
    input.seekg(static_cast<std::streamoff>(offset));
    if (!input) return false;
    output.assign(count, '\0');
    input.read(output.data(), static_cast<std::streamsize>(count));
    output.resize(static_cast<std::size_t>(input.gcount()));
    return input.good() || input.eof();
}

bool FileTailer::read_to_end(std::uint64_t offset, std::string& output) const {
    std::ifstream input(path_, std::ios::binary);
    if (!input) return false;
    input.seekg(static_cast<std::streamoff>(offset));
    if (!input) return false;
    output.assign(std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>());
    return input.eof() || input.good();
}

TailerState FileTailer::Poll() {
    if (!opened_) return {TailerState::Status::OpenError, {}};
    const auto current_id = identify_file(path_);
    if (current_id.empty()) {
        unavailable_ = true;
        return {TailerState::Status::OpenError, {}};
    }
    if (unavailable_) {
        unavailable_ = false;
        file_id_ = current_id;
        offset_ = 0;
        tail_cache_.clear();
    }
    std::error_code ec;
    const auto size = std::filesystem::file_size(path_, ec);
    if (ec) return {TailerState::Status::OpenError, {}};

    if (current_id != file_id_) {
        file_id_ = current_id;
        offset_ = 0;
        tail_cache_.clear();
        return {TailerState::Status::Replaced, {}};
    }
    if (size < offset_) {
        offset_ = 0;
        tail_cache_.clear();
        refresh_identity();
        return {TailerState::Status::Truncated, {}};
    }
    if (offset_ > 0 && !tail_cache_.empty()) {
        const auto compare_count = tail_cache_.size();
        std::string actual;
        if (!read_at(offset_ - compare_count, compare_count, actual))
            return {TailerState::Status::OpenError, {}};
        if (actual != tail_cache_) {
            offset_ = 0;
            tail_cache_.clear();
            file_id_ = current_id;
            return {TailerState::Status::Replaced, {}};
        }
    }

    std::string added;
    if (!read_to_end(offset_, added)) return {TailerState::Status::OpenError, {}};
    offset_ += added.size();
    if (!added.empty()) {
        const auto cache_size = std::min<std::size_t>(64, offset_);
        if (!read_at(offset_ - cache_size, cache_size, tail_cache_))
            return {TailerState::Status::OpenError, {}};
    }
    return {TailerState::Status::Added, std::move(added)};
}

}  // namespace logmanager
