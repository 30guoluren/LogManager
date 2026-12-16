#include "core/monitor_source.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>
#include <string>
#include <vector>

namespace {

class MonitorSourceTest : public ::testing::Test {
protected:
    void SetUp() override {
        directory_ = std::filesystem::temp_directory_path() / "logmanager_monitor_source_tests";
        std::error_code error;
        std::filesystem::remove_all(directory_, error);
        std::filesystem::create_directories(directory_);
    }

    void TearDown() override {
        std::error_code error;
        std::filesystem::remove_all(directory_, error);
    }

    void add_file(const std::filesystem::path& path) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream output(path, std::ios::binary);
        ASSERT_TRUE(output);
        output << "log\n";
    }

    std::vector<std::string> names(const logmanager::MonitorSource& source) const {
        std::vector<std::string> result;
        for (const auto& path : logmanager::enumerate(source)) result.push_back(path.filename().string());
        return result;
    }

    std::filesystem::path directory_;
};

TEST_F(MonitorSourceTest, MatchesSingleStar) {
    add_file(directory_ / "app.log");
    add_file(directory_ / "app.txt");
    EXPECT_EQ(names({directory_, "*.log", false}), (std::vector<std::string>{"app.log"}));
}

TEST_F(MonitorSourceTest, MatchesMultipleStarsAndQuestionMark) {
    add_file(directory_ / "app-server-1.log");
    add_file(directory_ / "app-client-2.log");
    add_file(directory_ / "app-server-12.log");
    EXPECT_EQ(names({directory_, "app-*-?.log", false}),
              (std::vector<std::string>{"app-client-2.log", "app-server-1.log"}));
}

TEST_F(MonitorSourceTest, MatchesCharacterSequence) {
    add_file(directory_ / "service-a.log");
    add_file(directory_ / "service-b.log");
    add_file(directory_ / "service-c.log");
    EXPECT_EQ(names({directory_, "service-[ab].log", false}),
              (std::vector<std::string>{"service-a.log", "service-b.log"}));
}

TEST_F(MonitorSourceTest, ReturnsEmptyForNoMatches) {
    add_file(directory_ / "app.txt");
    EXPECT_TRUE(logmanager::enumerate({directory_, "*.json", false}).empty());
}

TEST_F(MonitorSourceTest, EmptyDirectoryReturnsEmpty) {
    EXPECT_TRUE(logmanager::enumerate({directory_, "*", false}).empty());
}

TEST_F(MonitorSourceTest, MissingDirectoryReturnsEmpty) {
    EXPECT_TRUE(logmanager::enumerate({directory_ / "missing", "*", true}).empty());
}

TEST_F(MonitorSourceTest, RecursiveControlsSubdirectoryEnumeration) {
    add_file(directory_ / "top.log");
    add_file(directory_ / "nested" / "child.log");
    EXPECT_EQ(names({directory_, "*.log", false}), (std::vector<std::string>{"top.log"}));
    const auto recursive = logmanager::enumerate({directory_, "*.log", true});
    ASSERT_EQ(recursive.size(), 2U);
    EXPECT_EQ(recursive.front().filename(), "child.log");
    EXPECT_EQ(recursive.back().filename(), "top.log");
}

TEST_F(MonitorSourceTest, EmptyGlobMatchesAllRegularFiles) {
    add_file(directory_ / "a.log");
    add_file(directory_ / "b.txt");
    std::filesystem::create_directory(directory_ / "folder.log");
    EXPECT_EQ(names({directory_, "", false}), (std::vector<std::string>{"a.log", "b.txt"}));
}

TEST_F(MonitorSourceTest, ResultsAreSortedByPath) {
    add_file(directory_ / "z.log");
    add_file(directory_ / "a.log");
    add_file(directory_ / "m.log");
    const auto results = logmanager::enumerate({directory_, "*.log", false});
    ASSERT_EQ(results.size(), 3U);
    EXPECT_TRUE(std::is_sorted(results.begin(), results.end()));
    EXPECT_EQ(names({directory_, "*.log", false}),
              (std::vector<std::string>{"a.log", "m.log", "z.log"}));
}

}  // namespace
