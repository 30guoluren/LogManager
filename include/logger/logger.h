#ifndef LOGMANAGER_LOGGER_LOGGER_H
#define LOGMANAGER_LOGGER_LOGGER_H

#include "core/log_record.h"

#include <cstddef>
#include <memory>
#include <string>

namespace spdlog { class logger; }

namespace logmanager {

class Logger {
public:
    static Logger console(const std::string& module);
    static Logger file(const std::string& module, const std::string& path);
    static Logger rotating_file(const std::string& module, const std::string& path,
                                std::size_t max_size, std::size_t max_files);
    static Logger async_file(const std::string& module, const std::string& path);

    void log(Level level, const std::string& message) const;
    void trace(const std::string& message) const;
    void debug(const std::string& message) const;
    void info(const std::string& message) const;
    void warn(const std::string& message) const;
    void error(const std::string& message) const;
    void fatal(const std::string& message) const;
    void flush() const;

private:
    explicit Logger(std::shared_ptr<spdlog::logger> logger);
    std::shared_ptr<spdlog::logger> logger_;
};

}  // namespace logmanager

#endif  // LOGMANAGER_LOGGER_LOGGER_H
