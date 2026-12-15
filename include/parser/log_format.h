#ifndef LOGMANAGER_PARSER_LOG_FORMAT_H
#define LOGMANAGER_PARSER_LOG_FORMAT_H

#include <map>
#include <string>

namespace logmanager {

enum class ParseFormat {
    Text,
    Json,
    Csv
};

struct RegexFormat {
    std::string regex_pattern;
    // Maps named capture groups to timestamp, level, module, or message.
    std::map<std::string, std::string> mapping;
};

}  // namespace logmanager

#endif  // LOGMANAGER_PARSER_LOG_FORMAT_H
