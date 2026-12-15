#include "core/log_reader.h"
#include "core/encoding.h"

#include <fstream>
#include <iterator>
#include <sstream>
#include <utility>

namespace logmanager {

LoadResult LogReader::load_file(const std::string& path, ParseFormat format) {
    LoadResult result;
    std::ifstream input(path, std::ios::in | std::ios::binary);
    if (!input.is_open()) {
        result.error_message = "Unable to open log file: " + path;
        return result;
    }

    const std::string raw_bytes{std::istreambuf_iterator<char>(input),
                                std::istreambuf_iterator<char>()};
    if (input.bad()) {
        result.error_message = "Error while reading log file: " + path;
        return result;
    }

    const auto decoded = to_utf8(raw_bytes);
    if (!decoded.mapped) {
        result.error_message = decoded.error_message;
        return result;
    }
    std::istringstream utf8_input(decoded.utf8);
    result.parse_result = LogParser::parse_stream(utf8_input, format);
    for (auto& record : result.parse_result.records) record.source_file = path;
    result.ok = true;
    return result;
}

LoadResult LogReader::load_files(const std::vector<std::string>& paths, ParseFormat format) {
    LoadResult combined;
    std::size_t successful_files = 0;
    for (const auto& path : paths) {
        auto loaded = load_file(path, format);
        if (!loaded.ok) {
            combined.errors.push_back(path + ": " + loaded.error_message);
            ++combined.parse_result.error_count;
            continue;
        }
        ++successful_files;
        combined.parse_result.error_count += loaded.parse_result.error_count;
        if (loaded.parse_result.error_count > 0) {
            combined.errors.push_back(path + ": " + std::to_string(loaded.parse_result.error_count) +
                                      " line(s) failed to parse");
        }
        combined.parse_result.records.insert(
            combined.parse_result.records.end(),
            std::make_move_iterator(loaded.parse_result.records.begin()),
            std::make_move_iterator(loaded.parse_result.records.end()));
    }
    combined.ok = successful_files > 0;
    combined.partial_success = combined.ok && !combined.errors.empty();
    if (!combined.ok && !combined.errors.empty()) {
        combined.error_message = combined.errors.front();
    }
    return combined;
}

}  // namespace logmanager
