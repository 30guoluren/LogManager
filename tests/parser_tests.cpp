#include "core/log_reader.h"
#include "parser/log_filter.h"
#include "parser/log_parser.h"

#include <gtest/gtest.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using logmanager::Level;
using logmanager::LogFilter;
using logmanager::LogParser;
using logmanager::LogReader;

TEST(LogRecordTest, LevelNamesMatchStableLogLiterals) {
    const std::array<std::pair<Level, const char*>, 6> expected{{
        {Level::trace, "TRACE"}, {Level::debug, "DEBUG"}, {Level::info, "INFO"},
        {Level::warn, "WARN"}, {Level::error, "ERROR"}, {Level::fatal, "FATAL"},
    }};
    for (const auto& [level, name] : expected) EXPECT_STREQ(logmanager::level_name(level), name);
}

TEST(LogReaderTest, ReadsSampleFile) {
    const auto result = LogReader::load_file(std::string(TESTDATA_DIR) + "/sample.log");
    ASSERT_TRUE(result.ok) << result.error_message;
    EXPECT_EQ(result.parse_result.records.size(), 30U);
    EXPECT_EQ(result.parse_result.error_count, 0U);
}

TEST(LogReaderTest, ReportsMissingFile) {
    const auto result = LogReader::load_file(std::string(TESTDATA_DIR) + "/does-not-exist.log");
    EXPECT_FALSE(result.ok);
    EXPECT_FALSE(result.error_message.empty());
}

TEST(LogReaderTest, ConvertsGbkLogMessagesToUtf8) {
    const auto result = LogReader::load_file(std::string(TESTDATA_DIR) + "/gbk_sample.log");
    ASSERT_TRUE(result.ok) << result.error_message;
    ASSERT_EQ(result.parse_result.records.size(), 3U);
    EXPECT_EQ(result.parse_result.error_count, 0U);
    EXPECT_EQ(result.parse_result.records[0].message, "连接成功");
    EXPECT_EQ(result.parse_result.records[1].message, "解析警告");
    EXPECT_EQ(result.parse_result.records[2].message, "写入失败");
}

TEST(LogReaderTest, PreservesUtf8CharacterSplitAcrossReadChunk) {
    constexpr std::size_t chunk_size = 4U * 1024U * 1024U;
    const auto path = std::filesystem::temp_directory_path() / "logmanager_utf8_chunk_boundary.log";
    const std::string prefix = "2026-12-14 10:00:00 [INFO] [Boundary] ";
    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(output);
        output << prefix << std::string(chunk_size - prefix.size() - 1, 'x') << "你\n"
               << "2026-12-14 10:00:01 [INFO] [Boundary] after\n";
    }
    const auto loaded = LogReader::load_file(path.string());
    std::error_code ec;
    std::filesystem::remove(path, ec);
    ASSERT_TRUE(loaded.ok) << loaded.error_message;
    ASSERT_EQ(loaded.parse_result.records.size(), 2U);
    EXPECT_EQ(loaded.parse_result.records.front().message.substr(
                  loaded.parse_result.records.front().message.size() - std::string("你").size()), "你");
    EXPECT_EQ(loaded.parse_result.records.back().message, "after");
    EXPECT_EQ(loaded.parse_result.error_count, 0U);
}

TEST(LogReaderTest, PreservesGbkPairSplitAcrossReadChunk) {
    constexpr std::size_t chunk_size = 4U * 1024U * 1024U;
    const auto path = std::filesystem::temp_directory_path() / "logmanager_gbk_chunk_boundary.log";
    const std::string gbk_ni{"\xC4\xE3", 2};
    const std::string prefix = "2026-12-14 10:00:00 [INFO] [Boundary] " + gbk_ni + " ";
    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        ASSERT_TRUE(output);
        output << prefix << std::string(chunk_size - prefix.size() - 1, 'x') << gbk_ni << "\n"
               << "2026-12-14 10:00:01 [INFO] [Boundary] after\n";
    }
    const auto loaded = LogReader::load_file(path.string());
    std::error_code ec;
    std::filesystem::remove(path, ec);
    ASSERT_TRUE(loaded.ok) << loaded.error_message;
    ASSERT_EQ(loaded.parse_result.records.size(), 2U);
    EXPECT_EQ(loaded.parse_result.records.front().message.substr(
                  loaded.parse_result.records.front().message.size() - std::string("你").size()), "你");
    EXPECT_EQ(loaded.parse_result.records.back().message, "after");
    EXPECT_EQ(loaded.parse_result.error_count, 0U);
}

TEST(LogParserTest, ParsesValidLine) {
    const auto record = LogParser::parse_line(
        "2026-12-11 15:30:22 [INFO] [Network] Connected successfully");
    ASSERT_TRUE(record.has_value());
    EXPECT_EQ(record->timestamp, "2026-12-11 15:30:22");
    EXPECT_EQ(record->level, Level::info);
    EXPECT_EQ(record->module, "Network");
    EXPECT_EQ(record->message, "Connected successfully");
    EXPECT_EQ(record->raw_line,
              "2026-12-11 15:30:22 [INFO] [Network] Connected successfully");
}

TEST(LogParserTest, CountsMalformedLinesInStream) {
    std::istringstream input(
        "2026-12-11 15:30:22 [INFO] [Network] Connected\n"
        "this is not a log line\n"
        "2026-12-11 15:30:23 [ERROR] [Storage] Write failed\n"
        "2026-13-11 15:30:24 [WARN] [Parser] Invalid month\n"
        "2026-12-11 15:30:25 [DEBUG] [UI] Ready\n");

    const auto result = LogParser::parse_stream(input);
    EXPECT_EQ(result.records.size(), 3U);
    EXPECT_EQ(result.error_count, 2U);

    std::ifstream malformed(std::string(TESTDATA_DIR) + "/malformed.log");
    ASSERT_TRUE(malformed.is_open());
    const auto malformed_result = LogParser::parse_stream(malformed);
    EXPECT_EQ(malformed_result.records.size(), 2U);
    EXPECT_EQ(malformed_result.error_count, 3U);
}

TEST(LogFilterTest, FiltersKeywordCaseInsensitivelyAcrossModuleAndMessage) {
    std::vector<logmanager::LogRecord> records{
        {"2026-12-11 15:30:22", Level::info, "Network", "Connected", "raw1"},
        {"2026-12-11 15:30:23", Level::error, "Storage", "Disk ERROR", "raw2"},
        {"2026-12-11 15:30:24", Level::warn, "ErrorHandler", "Recovered", "raw3"},
    };

    const auto filtered = LogFilter::filter(records, {}, "error");
    ASSERT_EQ(filtered.size(), 2U);
    EXPECT_EQ(filtered[0].module, "Storage");
    EXPECT_EQ(filtered[1].module, "ErrorHandler");

    std::ifstream sample(std::string(TESTDATA_DIR) + "/sample.log");
    ASSERT_TRUE(sample.is_open());
    const auto sample_result = LogParser::parse_stream(sample);
    EXPECT_EQ(sample_result.records.size(), 30U);
    EXPECT_EQ(sample_result.error_count, 0U);
}

TEST(LogFilterTest, IncludesSelectedLevelAndAllHigherLevels) {
    std::vector<logmanager::LogRecord> records{
        {"t", Level::trace, "M", "trace", ""},
        {"t", Level::debug, "M", "debug", ""},
        {"t", Level::info, "M", "info", ""},
        {"t", Level::warn, "M", "warn", ""},
        {"t", Level::error, "M", "error", ""},
        {"t", Level::fatal, "M", "fatal", ""},
    };
    const auto levels = LogFilter::levels_at_or_above(Level::warn);
    const auto filtered = LogFilter::filter(records, levels);
    ASSERT_EQ(filtered.size(), 3U);
    EXPECT_EQ(filtered[0].level, Level::warn);
    EXPECT_EQ(filtered[1].level, Level::error);
    EXPECT_EQ(filtered[2].level, Level::fatal);
}
