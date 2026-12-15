#include "parser/log_parser.h"

#include <array>
#include <string_view>

namespace logmanager {
namespace {

constexpr std::array<std::pair<std::string_view, Level>, 6> kLevels{{
    {"TRACE", Level::trace},
    {"DEBUG", Level::debug},
    {"INFO", Level::info},
    {"WARN", Level::warn},
    {"ERROR", Level::error},
    {"FATAL", Level::fatal},
}};

bool valid_digits(const std::string& line, std::size_t start, std::size_t count) {
    for (std::size_t i = start; i < start + count; ++i) {
        if (line[i] < '0' || line[i] > '9') {
            return false;
        }
    }
    return true;
}

bool valid_timestamp(const std::string& line) {
    if (line.size() < 19 || !valid_digits(line, 0, 4) || line[4] != '-' ||
        !valid_digits(line, 5, 2) || line[7] != '-' ||
        !valid_digits(line, 8, 2) || line[10] != ' ' ||
        !valid_digits(line, 11, 2) || line[13] != ':' ||
        !valid_digits(line, 14, 2) || line[16] != ':' ||
        !valid_digits(line, 17, 2)) {
        return false;
    }
    const auto number = [&line](std::size_t start, std::size_t count) {
        int value = 0;
        for (std::size_t i = start; i < start + count; ++i) {
            value = value * 10 + (line[i] - '0');
        }
        return value;
    };
    const int month = number(5, 2);
    const int day = number(8, 2);
    const int hour = number(11, 2);
    return month >= 1 && month <= 12 && day >= 1 && day <= 31 && hour <= 23;
}

}  // namespace

std::optional<LogRecord> LogParser::parse_line(const std::string& line) {
    if (!valid_timestamp(line) || line.size() < 25 || line[19] != ' ' || line[20] != '[') {
        return std::nullopt;
    }

    const auto level_end = line.find(']', 21);
    if (level_end == std::string::npos || level_end + 2 >= line.size() ||
        line[level_end + 1] != ' ' || line[level_end + 2] != '[') {
        return std::nullopt;
    }

    const std::string_view level_text(line.data() + 21, level_end - 21);
    Level level{};
    bool found_level = false;
    for (const auto& candidate : kLevels) {
        if (candidate.first == level_text) {
            level = candidate.second;
            found_level = true;
            break;
        }
    }
    if (!found_level) {
        return std::nullopt;
    }

    const auto module_start = level_end + 3;
    const auto module_end = line.find(']', module_start);
    if (module_end == std::string::npos || module_end == module_start ||
        module_end + 1 >= line.size() || line[module_end + 1] != ' ' ||
        module_end + 2 >= line.size()) {
        return std::nullopt;
    }

    return LogRecord{line.substr(0, 19), level,
                     line.substr(module_start, module_end - module_start),
                     line.substr(module_end + 2), line};
}

ParseResult LogParser::parse_stream(std::istream& input) {
    ParseResult result;
    std::string line;
    while (std::getline(input, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        auto record = parse_line(line);
        if (record) {
            result.records.push_back(std::move(*record));
        } else {
            ++result.error_count;
        }
    }
    return result;
}

}  // namespace logmanager
