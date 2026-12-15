#include "core/log_reader.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

TEST(LogReaderMultiTest, MergesFilesAndReportsMissingPathWithoutStopping) {
    const std::string first = std::string(TESTDATA_DIR) + "/multi/sample_a.log";
    const std::string missing = std::string(TESTDATA_DIR) + "/multi/missing.log";
    const std::string second = std::string(TESTDATA_DIR) + "/multi/sample_b.log";
    const auto result = logmanager::LogReader::load_files(
        {first, missing, second}, logmanager::ParseFormat::Text);

    ASSERT_TRUE(result.ok);
    EXPECT_TRUE(result.partial_success);
    ASSERT_EQ(result.parse_result.records.size(), 10U);
    EXPECT_EQ(result.parse_result.error_count, 1U);
    ASSERT_EQ(result.errors.size(), 1U);
    EXPECT_NE(result.errors.front().find(missing), std::string::npos);

    std::size_t first_count = 0;
    std::size_t second_count = 0;
    for (const auto& record : result.parse_result.records) {
        if (record.source_file == first) ++first_count;
        else if (record.source_file == second) ++second_count;
        else ADD_FAILURE() << "Unexpected source file: " << record.source_file;
    }
    EXPECT_EQ(first_count, 5U);
    EXPECT_EQ(second_count, 5U);
}

TEST(LogReaderMultiTest, ReportsLineParseFailuresAndKeepsSuccessfulFile) {
    const std::string path = std::string(TESTDATA_DIR) + "/sample.csv";
    const auto result = logmanager::LogReader::load_files({path}, logmanager::ParseFormat::Csv);

    ASSERT_TRUE(result.ok);
    EXPECT_TRUE(result.partial_success);
    EXPECT_EQ(result.parse_result.error_count, 2U);
    ASSERT_EQ(result.errors.size(), 1U);
    EXPECT_NE(result.errors.front().find(path), std::string::npos);
    EXPECT_NE(result.errors.front().find("2"), std::string::npos);
}

TEST(LogReaderMultiTest, HasNoErrorsForAllNormalFiles) {
    const std::string first = std::string(TESTDATA_DIR) + "/multi/sample_a.log";
    const std::string second = std::string(TESTDATA_DIR) + "/multi/sample_b.log";
    const auto result = logmanager::LogReader::load_files(
        {first, second}, logmanager::ParseFormat::Text);

    ASSERT_TRUE(result.ok);
    EXPECT_FALSE(result.partial_success);
    EXPECT_TRUE(result.errors.empty());
    EXPECT_EQ(result.parse_result.error_count, 0U);
}
