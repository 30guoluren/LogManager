#ifndef LOGMANAGER_PARSER_LOG_PARSER_H
#define LOGMANAGER_PARSER_LOG_PARSER_H

#include "core/log_record.h"

#include <cstddef>
#include <istream>
#include <optional>
#include <string>
#include <vector>

namespace logmanager {

struct ParseResult {
    std::vector<LogRecord> records;
    std::size_t error_count = 0;
};

class LogParser {
public:
    static std::optional<LogRecord> parse_line(const std::string& line);
    static ParseResult parse_stream(std::istream& input);
};

}  // namespace logmanager

#endif  // LOGMANAGER_PARSER_LOG_PARSER_H
