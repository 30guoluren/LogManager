#include "core/file_tailer.h"

#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>
#include <string>

class FileTailerTest : public ::testing::Test {
protected:
    void SetUp() override {
        path_ = std::filesystem::temp_directory_path() / "logmanager_tailer_test.log";
        std::error_code ec;
        std::filesystem::remove(path_, ec);
    }
    void TearDown() override {
        std::error_code ec;
        std::filesystem::remove(path_, ec);
    }
    void write(const std::string& text, std::ios::openmode mode = std::ios::trunc) {
        std::ofstream out(path_, std::ios::binary | mode);
        ASSERT_TRUE(out);
        out << text;
    }
    std::filesystem::path path_;
};

TEST_F(FileTailerTest, ReadsAppendedContent) {
    write("a\nb\nc\n");
    logmanager::FileTailer tailer;
    ASSERT_TRUE(tailer.Open(path_));
    auto first = tailer.Poll();
    EXPECT_EQ(first.status, logmanager::TailerState::Status::Added);
    EXPECT_EQ(first.new_text, "a\nb\nc\n");
    write("d\ne\n", std::ios::app);
    auto second = tailer.Poll();
    EXPECT_EQ(second.status, logmanager::TailerState::Status::Added);
    EXPECT_EQ(second.new_text, "d\ne\n");
}

TEST_F(FileTailerTest, DetectsTruncationAndReadsAgain) {
    write("first\nsecond\n");
    logmanager::FileTailer tailer;
    ASSERT_TRUE(tailer.Open(path_));
    ASSERT_EQ(tailer.Poll().new_text, "first\nsecond\n");
    write("one\n");
    EXPECT_EQ(tailer.Poll().status, logmanager::TailerState::Status::Truncated);
    EXPECT_EQ(tailer.Poll().new_text, "one\n");
}

TEST_F(FileTailerTest, DetectsReplacement) {
    write("old content\n");
    logmanager::FileTailer tailer;
    ASSERT_TRUE(tailer.Open(path_));
    ASSERT_EQ(tailer.Poll().new_text, "old content\n");
    write("different text\n");
    EXPECT_EQ(tailer.Poll().status, logmanager::TailerState::Status::Replaced);
    EXPECT_EQ(tailer.Poll().new_text, "different text\n");
}

TEST_F(FileTailerTest, HandlesDeleteAndRecovery) {
    write("recover\n");
    logmanager::FileTailer tailer;
    ASSERT_TRUE(tailer.Open(path_));
    ASSERT_EQ(tailer.Poll().new_text, "recover\n");
    std::filesystem::remove(path_);
    EXPECT_EQ(tailer.Poll().status, logmanager::TailerState::Status::OpenError);
    write("back\n");
    const auto recovered = tailer.Poll();
    EXPECT_EQ(recovered.status, logmanager::TailerState::Status::Added);
    EXPECT_EQ(recovered.new_text, "back\n");
}
