#include "logger/logger.h"
#include "core/log_reader.h"

#include <gtest/gtest.h>

#include <array>
#include <filesystem>
#include <string>
#include <vector>

TEST(LoggerRoundTripTest, RotatingFilePreservesLevelsModuleAndMessages) {
    const auto path = std::filesystem::temp_directory_path() / "logmanager_roundtrip.log";
    std::error_code ignored;
    std::filesystem::remove(path, ignored);
    std::filesystem::remove(path.string() + ".1", ignored);

    const std::array<logmanager::Level, 6> levels{
        logmanager::Level::trace, logmanager::Level::debug, logmanager::Level::info,
        logmanager::Level::warn, logmanager::Level::error, logmanager::Level::fatal};
    const std::array<std::string, 6> messages{
        "trace message", "debug message", "info message", "warn message",
        "error message", "fatal message"};

    {
        auto logger = logmanager::Logger::rotating_file("RoundTrip", path.string(), 1024 * 1024, 2);
        for (std::size_t i = 0; i < levels.size(); ++i) {
            logger.log(levels[i], messages[i]);
        }
        logger.flush();
    }

    const auto loaded = logmanager::LogReader::load_file(path.string());
    ASSERT_TRUE(loaded.ok) << loaded.error_message;
    ASSERT_EQ(loaded.parse_result.records.size(), levels.size());
    EXPECT_EQ(loaded.parse_result.error_count, 0U);
    for (std::size_t i = 0; i < levels.size(); ++i) {
        EXPECT_EQ(loaded.parse_result.records[i].level, levels[i]);
        EXPECT_EQ(loaded.parse_result.records[i].module, "RoundTrip");
        EXPECT_EQ(loaded.parse_result.records[i].message, messages[i]);
    }

    std::filesystem::remove(path, ignored);
    std::filesystem::remove(path.string() + ".1", ignored);
}
