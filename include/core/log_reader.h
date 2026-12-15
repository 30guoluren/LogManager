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
    // Decoding currently holds input bytes and converted UTF-8 text while parsing.
    // Records retain one raw_line copy each, so large files need transient extra memory.
    static LoadResult load_file(const std::string& path,
                                ParseFormat format = ParseFormat::Text);
    static LoadResult load_files(const std::vector<std::string>& paths,
                                 ParseFormat format = ParseFormat::Text);
};

}  // namespace logmanager

#endif  // LOGMANAGER_CORE_LOG_READER_H
