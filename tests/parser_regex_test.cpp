#include "parser/log_parser.h"

#include <gtest/gtest.h>

TEST(FormatDetectionTest, DetectsJsonCsvAndDefaultsToText) {
    EXPECT_EQ(logmanager::detect_format("trace.JSON"), logmanager::ParseFormat::Json);
    EXPECT_EQ(logmanager::detect_format("trace.csv"), logmanager::ParseFormat::Csv);
    EXPECT_EQ(logmanager::detect_format("trace.log"), logmanager::ParseFormat::Text);
    EXPECT_EQ(logmanager::detect_format("trace"), logmanager::ParseFormat::Text);
}

#include <fstream>
#include <string>

namespace {

logmanager::RegexFormat pipe_format() {
    return {
        R"((?P<timestamp>\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2})\|(?P<level>[A-Z]+)\|(?P<module>\w+)\|(?P<message>.+))",
        {{"timestamp", "timestamp"}, {"level", "level"},
         {"module", "module"}, {"message", "message"}}};
}

}  // namespace

TEST(ParserRegexTest, ParsesNamedFieldsAndFallsBackToInfoForUnknownLevel) {
    std::ifstream input(std::string(TESTDATA_DIR) + "/regex_sample.log");
    ASSERT_TRUE(input.is_open());
    const auto result = logmanager::LogParser::parse_stream(input, pipe_format());
    ASSERT_EQ(result.records.size(), 3U);
    EXPECT_EQ(result.error_count, 0U);
    EXPECT_EQ(result.records[0].timestamp, "2026-12-13 09:15:00");
    EXPECT_EQ(result.records[0].level, logmanager::Level::info);  // ERR is not a standard level, so INFO is the fallback.
    EXPECT_EQ(result.records[0].module, "db");
    EXPECT_EQ(result.records[0].message, u8"\u8fde\u63a5\u6c60\u8017\u5c3d");
    EXPECT_EQ(result.records[1].level, logmanager::Level::info);
    EXPECT_EQ(result.records[2].level, logmanager::Level::warn);
}

TEST(ParserRegexTest, ReportsInvalidPatternsAndMissingRequiredGroups) {
    const logmanager::RegexFormat invalid_pattern{"(?P<timestamp>[", {{"timestamp", "timestamp"}, {"message", "message"}}};
    const auto syntax_error = logmanager::LogParser::validate_regex_format(invalid_pattern);
    ASSERT_TRUE(syntax_error);
    EXPECT_NE(syntax_error->find("Invalid regex pattern"), std::string::npos);

    const logmanager::RegexFormat missing_timestamp{"(?P<text>.+)", {{"text", "message"}}};
    const auto mapping_error = logmanager::LogParser::validate_regex_format(missing_timestamp);
    ASSERT_TRUE(mapping_error);
    EXPECT_NE(mapping_error->find("timestamp and message"), std::string::npos);
}
