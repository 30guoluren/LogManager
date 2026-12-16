#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace logmanager {

struct TailerState {
    enum class Status { Added, Truncated, Replaced, Unchanged, OpenError } status;
    std::string new_text;
};

// Not thread-safe. All methods must be called from a single thread.
class FileTailer {
public:
    bool Open(const std::filesystem::path& path);
    bool Seek(std::uint64_t offset);
    std::uint64_t offset() const noexcept { return offset_; }
    TailerState Poll();

private:
    bool refresh_identity();
    bool read_at(std::uint64_t offset, std::size_t count, std::string& output) const;
    bool read_to_end(std::uint64_t offset, std::string& output) const;

    std::filesystem::path path_;
    std::string file_id_;
    std::uint64_t offset_ = 0;
    std::string tail_cache_;
    bool opened_ = false;
    bool unavailable_ = false;
};

}  // namespace logmanager
