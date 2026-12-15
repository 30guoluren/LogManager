#ifndef LOGMANAGER_CORE_LOG_READER_H
#define LOGMANAGER_CORE_LOG_READER_H

#include "parser/log_parser.h"

#include <string>
#include <vector>

namespace logmanager {

struct LoadResult {
    bool ok = false;
    std::string error_message;
    ParseResult parse_result;
    std::vector<std::string> errors;
    // True when at least one file loaded but a file or one or more lines failed.
    bool partial_success = false;
};

class LogReader {
public:
    // Reads and decodes in fixed-size chunks. Parsed records still remain in the
    // returned result, so memory is proportional to the number of records.
    static LoadResult load_file(const std::string& path,
                                ParseFormat format = ParseFormat::Text);
    static LoadResult load_files(const std::vector<std::string>& paths,
                                 ParseFormat format = ParseFormat::Text);
};

}  // namespace logmanager

#endif  // LOGMANAGER_CORE_LOG_READER_H
