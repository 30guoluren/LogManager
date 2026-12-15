#ifndef LOGMANAGER_PARSER_LOG_FILTER_H
#define LOGMANAGER_PARSER_LOG_FILTER_H

#include "core/log_record.h"

#include <set>
#include <string>
#include <vector>

namespace logmanager {

class LogFilter {
public:
    static std::set<Level> levels_at_or_above(Level minimum_level);
    static std::vector<LogRecord> filter(const std::vector<LogRecord>& records,
                                         const std::set<Level>& levels = {},
                                         const std::string& keyword = {},
                                         const std::string& module = {});
};

}  // namespace logmanager

#endif  // LOGMANAGER_PARSER_LOG_FILTER_H
