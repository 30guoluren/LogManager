#ifndef LOGMANAGER_PARSER_LOG_PARSER_H
#define LOGMANAGER_PARSER_LOG_PARSER_H

#include "core/log_record.h"
#include "parser/log_format.h"

#include <cstddef>
#include <istream>
#include <optional>
#include <string>
#include <vector>

namespace logmanager {

struct ParseResult {
    std::vector<LogRecord> records;
    std::size_t error_count = 0;
    std::string error_message;
};

class LogParser {
public:
    static std::optional<LogRecord> parse_line(const std::string& line,
                                               ParseFormat format = ParseFormat::Text);
    static ParseResult parse_stream(std::istream& input,
                                    ParseFormat format = ParseFormat::Text);
    // std::regex is compiled for each call; caching is intentionally deferred
    // because this first regex-format stage prioritizes a small, simple API.
    static std::optional<std::string> validate_regex_format(const RegexFormat& format);
    static std::optional<LogRecord> parse_line(const std::string& line,
                                               const RegexFormat& format);
    static ParseResult parse_stream(std::istream& input, const RegexFormat& format);
};

}  // namespace logmanager

#endif  // LOGMANAGER_PARSER_LOG_PARSER_H
