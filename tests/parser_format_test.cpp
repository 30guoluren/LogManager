#include "parser/log_parser.h"

#include <gtest/gtest.h>

#include <fstream>
#include <sstream>
#include <string>

TEST(ParserFormatTest, ParsesTextFormat) {
    const auto record = logmanager::LogParser::parse_line(
        "2026-12-11 15:30:22 [INFO] [Network] Text message");
    ASSERT_TRUE(record);
    EXPECT_EQ(record->timestamp, "2026-12-11 15:30:22");
    EXPECT_EQ(record->level, logmanager::Level::info);
    EXPECT_EQ(record->module, "Network");
    EXPECT_EQ(record->message, "Text message");
}

TEST(ParserFormatTest, ParsesJsonLinesAndCountsInvalidJson) {
    std::ifstream input(std::string(TESTDATA_DIR) + "/sample.json");
    ASSERT_TRUE(input.is_open());
    const auto result = logmanager::LogParser::parse_stream(input, logmanager::ParseFormat::Json);
    ASSERT_EQ(result.records.size(), 10U);
    EXPECT_EQ(result.error_count, 1U);
    EXPECT_EQ(result.records.front().timestamp, "2026-12-11 15:20:22");
    EXPECT_EQ(result.records.front().level, logmanager::Level::trace);
    EXPECT_EQ(result.records.front().module, "Network");
    EXPECT_EQ(result.records.front().message, "Event 0");
    EXPECT_EQ(result.records[3].level, logmanager::Level::warn);
    EXPECT_EQ(result.records[5].level, logmanager::Level::fatal);
}

TEST(ParserFormatTest, DecodesJsonSurrogatePairsAndRejectsOrphanSurrogates) {
    std::istringstream input(
        R"({"timestamp":"2026-12-11 15:20:22","level":"INFO","module":"UI","message":"Hi \uD83D\uDE00"})"
        "\n"
        R"({"timestamp":"2026-12-11 15:20:22","level":"INFO","module":"UI","message":"\uD83D"})"
        "\n");
    const auto result = logmanager::LogParser::parse_stream(input, logmanager::ParseFormat::Json);
    ASSERT_EQ(result.records.size(), 1U);
    EXPECT_EQ(result.records.front().message, std::string("Hi \xF0\x9F\x98\x80", 7));
    EXPECT_EQ(result.error_count, 1U);
}

TEST(ParserFormatTest, ParsesCsvHeaderAndCountsRowsWithWrongColumnCount) {
    std::ifstream input(std::string(TESTDATA_DIR) + "/sample.csv");
    ASSERT_TRUE(input.is_open());
    const auto result = logmanager::LogParser::parse_stream(input, logmanager::ParseFormat::Csv);
    ASSERT_EQ(result.records.size(), 10U);
    EXPECT_EQ(result.error_count, 2U);
    EXPECT_EQ(result.records.front().timestamp, "2026-12-11 15:20:22");
    EXPECT_EQ(result.records.front().level, logmanager::Level::trace);
    EXPECT_EQ(result.records.front().module, "Network");
    EXPECT_EQ(result.records.front().message, "CSV event 0");
    EXPECT_EQ(result.records[3].level, logmanager::Level::warn);
    EXPECT_EQ(result.records[5].level, logmanager::Level::fatal);
}

TEST(ParserFormatTest, ParsesQuotedCsvCommaAsPartOfOneOfFourFields) {
    const auto record = logmanager::LogParser::parse_line(
        "2026-12-11 15:20:22,INFO,UI,\"message, with comma\"", logmanager::ParseFormat::Csv);
    ASSERT_TRUE(record);
    EXPECT_EQ(record->message, "message, with comma");
    EXPECT_FALSE(logmanager::LogParser::parse_line(
        "2026-12-11 15:20:22,INFO,UI,message,extra", logmanager::ParseFormat::Csv));
}
