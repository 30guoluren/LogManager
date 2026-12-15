#ifndef LOGMANAGER_CORE_LOG_READER_H
#define LOGMANAGER_CORE_LOG_READER_H

#include "parser/log_parser.h"

#include <string>

namespace logmanager {

struct LoadResult {
    bool ok = false;
    std::string error_message;
    ParseResult parse_result;
};

class LogReader {
public:
    // Parsing is line-by-line. Only parsed records are retained; raw_line is the
    // record's single raw-text copy, so the Reader adds no second full-file buffer.
    static LoadResult load_file(const std::string& path);
};

}  // namespace logmanager

#endif  // LOGMANAGER_CORE_LOG_READER_H
