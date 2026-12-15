#include "logger/logger.h"

#include <spdlog/async.h>
#include <spdlog/sinks/basic_file_sink.h>
#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/pattern_formatter.h>

#include <mutex>
#include <stdexcept>
#include <utility>
#include <vector>

namespace logmanager {
namespace {

class LevelFlag final : public spdlog::custom_flag_formatter {
public:
    void format(const spdlog::details::log_msg& message, const std::tm& tm_time,
                spdlog::memory_buf_t& destination) override {
        (void)tm_time;
        Level level = Level::info;
        switch (message.level) {
        case spdlog::level::trace: level = Level::trace; break;
        case spdlog::level::debug: level = Level::debug; break;
        case spdlog::level::info: level = Level::info; break;
        case spdlog::level::warn: level = Level::warn; break;
        case spdlog::level::err: level = Level::error; break;
        case spdlog::level::critical: level = Level::fatal; break;
        default: break;
        }
        const char* name = level_name(level);
        destination.append(name, name + std::char_traits<char>::length(name));
    }

    std::unique_ptr<custom_flag_formatter> clone() const override {
        return spdlog::details::make_unique<LevelFlag>();
    }
};

void set_log_format(const std::shared_ptr<spdlog::logger>& logger) {
    logger->set_level(spdlog::level::trace);
    auto formatter = std::make_unique<spdlog::pattern_formatter>();
    formatter->add_flag<LevelFlag>('L').set_pattern("%Y-%m-%d %H:%M:%S [%L] [%n] %v");
    logger->set_formatter(std::move(formatter));
}

std::shared_ptr<spdlog::logger> make_logger(const std::string& module,
                                             spdlog::sink_ptr sink) {
    auto logger = std::make_shared<spdlog::logger>(module, std::move(sink));
    set_log_format(logger);
    return logger;
}

}  // namespace

Logger::Logger(std::shared_ptr<spdlog::logger> logger) : logger_(std::move(logger)) {}

Logger Logger::console(const std::string& module) {
    return Logger(make_logger(module, std::make_shared<spdlog::sinks::stdout_color_sink_mt>()));
}

Logger Logger::file(const std::string& module, const std::string& path) {
    return Logger(make_logger(module, std::make_shared<spdlog::sinks::basic_file_sink_mt>(path, true)));
}

Logger Logger::rotating_file(const std::string& module, const std::string& path,
                             std::size_t max_size, std::size_t max_files) {
    return Logger(make_logger(module, std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
                                        path, max_size, max_files, true)));
}

Logger Logger::async_file(const std::string& module, const std::string& path) {
    static std::once_flag pool_once;
    std::call_once(pool_once, [] { spdlog::init_thread_pool(8192, 1); });
    std::vector<spdlog::sink_ptr> sinks{
        std::make_shared<spdlog::sinks::basic_file_sink_mt>(path, true)};
    auto logger = std::make_shared<spdlog::async_logger>(
        module, sinks.begin(), sinks.end(), spdlog::thread_pool(),
        spdlog::async_overflow_policy::block);
    set_log_format(logger);
    return Logger(std::move(logger));
}

void Logger::log(Level level, const std::string& message) const {
    switch (level) {
    case Level::trace: logger_->log(spdlog::level::trace, "{}", message); break;
    case Level::debug: logger_->log(spdlog::level::debug, "{}", message); break;
    case Level::info: logger_->log(spdlog::level::info, "{}", message); break;
    case Level::warn: logger_->log(spdlog::level::warn, "{}", message); break;
    case Level::error: logger_->log(spdlog::level::err, "{}", message); break;
    case Level::fatal: logger_->log(spdlog::level::critical, "{}", message); break;
    }
}

void Logger::trace(const std::string& message) const { log(Level::trace, message); }
void Logger::debug(const std::string& message) const { log(Level::debug, message); }
void Logger::info(const std::string& message) const { log(Level::info, message); }
void Logger::warn(const std::string& message) const { log(Level::warn, message); }
void Logger::error(const std::string& message) const { log(Level::error, message); }
void Logger::fatal(const std::string& message) const { log(Level::fatal, message); }
void Logger::flush() const { logger_->flush(); }

}  // namespace logmanager
