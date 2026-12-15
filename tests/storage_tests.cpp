#include <gtest/gtest.h>
#include <sqlite3.h>

TEST(StorageTest, Fts5Available) {
    sqlite3* db = nullptr;
    ASSERT_EQ(sqlite3_open(":memory:", &db), SQLITE_OK);
    char* error = nullptr;
    const int rc = sqlite3_exec(db, "CREATE VIRTUAL TABLE t USING fts5(x)", nullptr, nullptr, &error);
    const std::string detail = error ? error : sqlite3_errmsg(db);
    sqlite3_free(error);
    sqlite3_close(db);
    EXPECT_EQ(rc, SQLITE_OK) << "FTS5 unavailable: " << detail;
}
