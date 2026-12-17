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

TEST(ParserFormatTest, ParsesGinAccessLogLineAndMapsHttpStatusClass) {
    const auto record = logmanager::LogParser::parse_line(
        "[GIN] 2026-12-17 - 14:52:20 | 200 |     1.23ms |     127.0.0.1 | POST \"/api/tags\"");
    ASSERT_TRUE(record);
    EXPECT_EQ(record->timestamp, "2026-12-17 14:52:20");
    EXPECT_EQ(record->level, logmanager::Level::info);
    EXPECT_EQ(record->module, "GIN");
    EXPECT_EQ(record->message, "200 |     1.23ms |     127.0.0.1 | POST \"/api/tags\"");
    EXPECT_EQ(record->raw_line, "[GIN] 2026-12-17 - 14:52:20 | 200 |     1.23ms |     127.0.0.1 | POST \"/api/tags\"");

    const auto warn = logmanager::LogParser::parse_line(
        "[GIN] 2026/12/17 - 15:00:00 | 404 |     0.05ms |     10.0.0.2 | GET \"/missing\"");
    ASSERT_TRUE(warn);
    EXPECT_EQ(warn->timestamp, "2026-12-17 15:00:00");
    EXPECT_EQ(warn->level, logmanager::Level::warn);

    const auto fatal = logmanager::LogParser::parse_line(
        "[GIN] 2026-12-17 - 15:30:00 | 500 |     2.00ms |     10.0.0.3 | POST \"/boom\"");
    ASSERT_TRUE(fatal);
    EXPECT_EQ(fatal->level, logmanager::Level::error);

    const auto redirect = logmanager::LogParser::parse_line(
        "[GIN] 2026-12-17 - 15:30:01 | 301 |     0.01ms |     10.0.0.3 | GET \"/old\"");
    ASSERT_TRUE(redirect);
    EXPECT_EQ(redirect->level, logmanager::Level::info);

    // Malformed GIN lines are not silently swallowed.
    EXPECT_FALSE(logmanager::LogParser::parse_line("[GIN] 2026-12-17 - 14:52:20 | abc | x"));
    EXPECT_FALSE(logmanager::LogParser::parse_line("[GIN] 2026-12-17 - 25:99:99 | 200 | 0.1ms"));
}

TEST(ParserFormatTest, CountsTimestampFreeLinesAsParseErrors) {
    std::istringstream input(
        R"([GIN] 2026-12-17 - 14:52:20 | 200 |     1.23ms |     127.0.0.1 | GET "/api/tags"
)"
        "INFO:     127.0.0.1:40100 - \"POST /mcp/abc HTTP/1.1\" 200 OK\n"
        R"([GIN] 2026-12-17 - 14:52:21 | 200 |     0.40ms |     127.0.0.1 | GET "/health"
)");
    const auto result = logmanager::LogParser::parse_stream(input, logmanager::ParseFormat::Text);
    ASSERT_EQ(result.records.size(), 2U);
    EXPECT_EQ(result.error_count, 1U);
    EXPECT_EQ(result.records.front().level, logmanager::Level::info);
}

