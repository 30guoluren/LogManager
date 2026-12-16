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

inline const char* level_name(Level level) noexcept {
    switch (level) {
    case Level::trace: return "TRACE";
    case Level::debug: return "DEBUG";
    case Level::info: return "INFO";
    case Level::warn: return "WARN";
    case Level::error: return "ERROR";
    case Level::fatal: return "FATAL";
    }
    return "INFO";
}

struct LogRecord {
    std::string timestamp;
    Level level;
    std::string module;
    std::string message;
    std::string raw_line;
    std::string source_file = {};
    std::string trace_id = {};
};

}  // namespace logmanager

#endif  // LOGMANAGER_CORE_LOG_RECORD_H
