#include "core/log_reader.h"

#include <fstream>

namespace logmanager {

LoadResult LogReader::load_file(const std::string& path) {
    LoadResult result;
    std::ifstream input(path, std::ios::in | std::ios::binary);
    if (!input.is_open()) {
        result.error_message = "Unable to open log file: " + path;
        return result;
    }

    result.parse_result = LogParser::parse_stream(input);
    if (input.bad()) {
        result.error_message = "Error while reading log file: " + path;
        return result;
    }

    result.ok = true;
    return result;
}

}  // namespace logmanager
