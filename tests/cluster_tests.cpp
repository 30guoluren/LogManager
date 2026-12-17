#include <gtest/gtest.h>

#include "analysis/message_template.h"
#include "parser/log_filter.h"
#include "storage/log_storage.h"
#include "storage/sql_log_source.h"

#include <array>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

TEST(MessageTemplateTest, CollapsesVariableValues) {
    EXPECT_EQ(logmanager::normalize_message_template("request 42 retry 1234"), "request 4 retry 1");
    EXPECT_EQ(logmanager::normalize_message_template("id=edc8a1b2c3d4abcd"), "id=*");
    EXPECT_EQ(logmanager::normalize_message_template("peer 127.0.0.1:58754"), "peer 0.0.0.0:0");
    EXPECT_EQ(logmanager::normalize_message_template("value=\"private value\""), "value=\"*\"");
}

TEST(MessageTemplateTest, KeepsAccessLogAndGinStatuses) {
    const std::string first = "INFO:     127.0.0.1:58754 - \"GET /health/edc8a1b2c3d4abcd HTTP/1.1\" 200 OK";
    const std::string second = "INFO:     10.20.30.40:43210 - \"GET /health/7a9bcdef01234567 HTTP/1.1\" 200 OK";
    const auto normalized = logmanager::normalize_message_template(first);
    EXPECT_EQ(normalized, logmanager::normalize_message_template(second));
    EXPECT_NE(normalized.find("/health/*"), std::string::npos);
    EXPECT_NE(normalized.find("200 OK"), std::string::npos);
    EXPECT_EQ(logmanager::normalize_message_template("200 | GET /health/edc8a1b2c3d4abcd | 1234 ms"),
              "200 | GET /health/* | 1 ms");
}

TEST(MessageTemplateTest, UvicornLikeDistinctLinesCollapseToOneGroup) {
    std::vector<std::string> lines;
    std::set<std::string> templates;
    for (int i = 0; i < 100; ++i) {
        const auto ip = "10." + std::to_string((i / 50) + 1) + "." + std::to_string((i / 10) % 5) + "." + std::to_string(i + 1);
        const auto port = std::to_string(40000 + i);
        const auto id = "edc8" + std::string(10 - std::to_string(i).size(), 'a') + std::to_string(i) + "cafe";
        lines.push_back("INFO:     " + ip + ":" + port + " - \"GET /health/" + id + " HTTP/1.1\" 200 OK");
        templates.insert(logmanager::normalize_message_template(lines.back()));
    }
    ASSERT_EQ(lines.size(), 100U);
    EXPECT_EQ(templates.size(), 1U);
    EXPECT_NE(templates.begin()->find("200 OK"), std::string::npos);
}

TEST(MessageTemplateTest, HandlesShortInputAndIsIdempotent) {
    EXPECT_TRUE(logmanager::normalize_message_template("").empty());
    EXPECT_EQ(logmanager::normalize_message_template("x"), "x");
    const auto once = logmanager::normalize_message_template(
        "INFO: 127.0.0.1:58754 - \"GET /health/edc8a1b2c3d4abcd HTTP/1.1\" 200 OK");
    EXPECT_EQ(logmanager::normalize_message_template(once), once);
}

namespace {
std::vector<logmanager::LogRecord> cluster_fixture() {
    return {
        {"2026-12-17 10:00:01", logmanager::Level::info, "api", "request 42", {}, "a.log"},
        {"2026-12-17 10:00:02", logmanager::Level::error, "api", "timeout for user 1234", {}, "a.log"},
        {"2026-12-17 10:00:03", logmanager::Level::warn, "worker", "timeout for user 7654", {}, "b.log"},
        {"2026-12-17 10:00:04", logmanager::Level::error, "api", "healthy", {}, "a.log"},
    };
}
}

TEST(ClusterStorageTest, StreamsCurrentFiltersAndStopsOnVisitorRequest) {
    logmanager::LogStorage storage(":memory:");
    ASSERT_TRUE(storage.init().empty());
    ASSERT_EQ(storage.import_records(cluster_fixture(), nullptr), 4U);

    logmanager::ClusterQuery query;
    query.levels = {static_cast<int>(logmanager::Level::error), static_cast<int>(logmanager::Level::warn)};
    query.keyword = "timeout";
    query.module = "api";
    std::vector<std::string> messages;
    std::string error;
    EXPECT_EQ(storage.for_each_filtered(query, [&](std::int64_t, std::string_view text) {
        messages.emplace_back(text);
        return true;
    }, &error), 1U) << error;
    EXPECT_EQ(messages, (std::vector<std::string>{"timeout for user 1234"}));

    query = {};
    query.keyword = "timeout";
    EXPECT_EQ(storage.for_each_filtered(query, [&](std::int64_t, std::string_view) { return true; }, &error), 2U) << error;
    query = {};
    query.levels = {static_cast<int>(logmanager::Level::info)};
    query.module = "api";
    EXPECT_EQ(storage.for_each_filtered(query, [&](std::int64_t, std::string_view) { return true; }, &error), 1U) << error;

    std::size_t callbacks = 0;
    EXPECT_EQ(storage.for_each_filtered({}, [&](std::int64_t, std::string_view) {
        ++callbacks;
        return callbacks < 2;
    }, &error), 2U) << error;
    EXPECT_EQ(callbacks, 2U);
}

TEST(ClusterStorageTest, QueriesIdsInStoredOrderAndPages) {
    logmanager::LogStorage storage(":memory:");
    ASSERT_TRUE(storage.init().empty());
    ASSERT_EQ(storage.import_records(cluster_fixture(), nullptr), 4U);
    std::string error;
    const std::vector<std::int64_t> shuffled{4, 1, 3, 2};
    const auto page = storage.query_by_ids(shuffled, 1, 2, &error);
    ASSERT_TRUE(error.empty()) << error;
    ASSERT_EQ(page.size(), 2U);
    EXPECT_EQ(page[0].message, "timeout for user 1234");
    EXPECT_EQ(page[1].message, "timeout for user 7654");
    EXPECT_TRUE(storage.query_by_ids({}, 0, 10, &error).empty());
    EXPECT_TRUE(error.empty());
}

TEST(ClusterStorageTest, SqlSourceWrapperUsesItsActiveFilters) {
    logmanager::SqlLogSource source;
    ASSERT_TRUE(source.init(":memory:", cluster_fixture()).empty());
    source.apply_filter(logmanager::LogFilter::levels_at_or_above(logmanager::Level::warn), "timeout", {});
    std::string error;
    EXPECT_EQ(source.for_each_filtered([](std::int64_t, std::string_view) { return true; }, &error), 2U) << error;
}
