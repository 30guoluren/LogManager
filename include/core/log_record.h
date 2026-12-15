#ifndef LOGMANAGER_CORE_LOG_RECORD_H
#define LOGMANAGER_CORE_LOG_RECORD_H

#include <string>

namespace logmanager {

enum class Level {
    trace,
    debug,
    info,
    warn,
    error,
    fatal
};

struct LogRecord {
    std::string timestamp;
    Level level;
    std::string module;
    std::string message;
    std::string raw_line;
    std::string source_file = {};
};

}  // namespace logmanager

#endif  // LOGMANAGER_CORE_LOG_RECORD_H
