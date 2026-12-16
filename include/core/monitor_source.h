#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace logmanager {

struct MonitorSource {
    std::filesystem::path directory;
    std::string glob;
    bool recursive = false;
};

std::vector<std::filesystem::path> enumerate(const MonitorSource& source);

}  // namespace logmanager
