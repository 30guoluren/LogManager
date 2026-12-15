#include "storage/log_storage.h"
#include <sqlite3.h>

#include <algorithm>
#include <cctype>
#include <sstream>
#include <utility>

namespace logmanager {
namespace {

std::int64_t level_value(Level level) { return static_cast<std::int64_t>(level); }
Level as_level(const SqlValue& value) { return static_cast<Level>(std::get<std::int64_t>(value)); }
std::string as_text(const SqlValue& value) { return std::get_if<std::string>(&value) ? std::get<std::string>(value) : std::string{}; }

std::vector<std::string> words(const std::string& keyword) {
    std::istringstream stream(keyword);
    std::vector<std::string> result;
    std::string word;
    while (stream >> word) result.push_back(std::move(word));
    return result;
}

std::string fts_query(const std::string& keyword) {
    std::string result;
    for (const auto& word : words(keyword)) {
        if (!result.empty()) result += ' ';
        result += '"';
        for (char ch : word) { if (ch == '"') result += '"'; result += ch; }
        result += '"';
    }
    return result;
}

struct QueryParts { std::string where; std::vector<SqlValue> binds; };
QueryParts make_where(const std::set<Level>& levels, const std::string& keyword,
                      const std::string& module, bool use_fts) {
    QueryParts parts;
    if (!levels.empty()) {
        parts.where += " AND level IN (";
        bool first = true;
        for (auto level : levels) { if (!first) parts.where += ','; first = false; parts.where += '?'; parts.binds.emplace_back(level_value(level)); }
        parts.where += ')';
    }
    if (!module.empty()) { parts.where += " AND module=?"; parts.binds.emplace_back(module); }
    if (!keyword.empty()) {
        if (use_fts) { parts.where += " AND id IN (SELECT rowid FROM logs_fts WHERE logs_fts MATCH ?)"; parts.binds.emplace_back(fts_query(keyword)); }
        else { parts.where += " AND message LIKE '%'||?||'%'"; parts.binds.emplace_back(keyword); }
    }
    return parts;
}

bool run_records(const SqliteDb& db, const std::string& sql, const std::vector<SqlValue>& bindings,
                 std::vector<LogRecord>& records, std::string& error) {
    std::vector<std::vector<SqlValue>> rows;
    error = db.query(sql, bindings, rows);
    if (!error.empty()) return false;
    for (const auto& row : rows) records.push_back({as_text(row[0]), as_level(row[1]), as_text(row[2]), as_text(row[3]), {}, as_text(row[4])});
    return true;
}

}  // namespace

LogStorage::LogStorage(const std::string& path) : db_(std::make_unique<SqliteDb>(path)) {}

std::string LogStorage::init() {
    if (!db_->is_open()) return db_->error();
    return db_->exec(
        "CREATE TABLE IF NOT EXISTS logs(id INTEGER PRIMARY KEY, timestamp TEXT NOT NULL, level INTEGER NOT NULL, module TEXT NOT NULL, message TEXT NOT NULL, source_file TEXT NOT NULL DEFAULT '');"
        "CREATE INDEX IF NOT EXISTS idx_logs_timestamp ON logs(timestamp);"
        "CREATE INDEX IF NOT EXISTS idx_logs_level ON logs(level);"
        "CREATE INDEX IF NOT EXISTS idx_logs_module ON logs(module);"
        "CREATE VIRTUAL TABLE IF NOT EXISTS logs_fts USING fts5(message, content='logs', content_rowid='id');"
        "CREATE TRIGGER IF NOT EXISTS logs_ai AFTER INSERT ON logs BEGIN INSERT INTO logs_fts(rowid,message) VALUES(new.id,new.message); END;"
        "CREATE TRIGGER IF NOT EXISTS logs_ad AFTER DELETE ON logs BEGIN INSERT INTO logs_fts(logs_fts,rowid,message) VALUES('delete',old.id,old.message); END;"
        "CREATE TRIGGER IF NOT EXISTS logs_au AFTER UPDATE ON logs BEGIN INSERT INTO logs_fts(logs_fts,rowid,message) VALUES('delete',old.id,old.message); INSERT INTO logs_fts(rowid,message) VALUES(new.id,new.message); END;");
}

std::size_t LogStorage::import_records(const std::vector<LogRecord>& records,
                                       std::size_t commit_batch, std::string* error) {
    (void)commit_batch;
    std::string message = db_->exec("BEGIN;");
    if (!message.empty()) { if(error)*error=message; return 0; }
    SqliteDb::Statement statement;
    message = db_->prepare("INSERT INTO logs(timestamp,level,module,message,source_file) VALUES(?,?,?,?,?)", statement);
    std::size_t imported = 0;
    for (const auto& record : records) {
        if (!message.empty()) break;
        const std::vector<SqlValue> values{record.timestamp, level_value(record.level), record.module, record.message, record.source_file};
        for (std::size_t i = 0; i < values.size(); ++i) { message = statement.bind(static_cast<int>(i + 1), values[i]); if (!message.empty()) break; }
        if (message.empty() && statement.step() != SQLITE_DONE) message = db_->error();
        if (message.empty()) { ++imported; message = statement.reset(); }
    }
    if (message.empty()) message = db_->exec("COMMIT;");
    if (!message.empty()) { db_->exec("ROLLBACK;"); imported = 0; }
    if (error) *error = message;
    return imported;
}

std::size_t LogStorage::count_total(const std::set<Level>& levels, const std::string& keyword,
                                    const std::string& module, std::string* error) const {
    std::string message;
    auto parts = make_where(levels, keyword, module, true);
    std::vector<std::vector<SqlValue>> rows;
    message = db_->query("SELECT COUNT(*) FROM logs WHERE 1=1" + parts.where, parts.binds, rows);
    if (!message.empty() && !keyword.empty()) {
        parts = make_where(levels, keyword, module, false); rows.clear();
        message = db_->query("SELECT COUNT(*) FROM logs WHERE 1=1" + parts.where, parts.binds, rows);
    }
    if (error) *error = message;
    return message.empty() && !rows.empty() ? static_cast<std::size_t>(std::get<std::int64_t>(rows[0][0])) : 0;
}

std::vector<LogRecord> LogStorage::query_page(std::size_t offset, std::size_t limit,
                                              const std::set<Level>& levels, const std::string& keyword,
                                              const std::string& module, std::string* error) const {
    std::string message;
    auto parts = make_where(levels, keyword, module, true);
    auto bindings = parts.binds; bindings.emplace_back(static_cast<std::int64_t>(limit)); bindings.emplace_back(static_cast<std::int64_t>(offset));
    std::vector<LogRecord> records;
    const std::string base = "SELECT timestamp,level,module,message,source_file FROM logs WHERE 1=1" + parts.where + " ORDER BY timestamp LIMIT ? OFFSET ?";
    if (!run_records(*db_, base, bindings, records, message) && !keyword.empty()) {
        parts = make_where(levels, keyword, module, false); bindings = parts.binds;
        bindings.emplace_back(static_cast<std::int64_t>(limit)); bindings.emplace_back(static_cast<std::int64_t>(offset)); records.clear();
        run_records(*db_, "SELECT timestamp,level,module,message,source_file FROM logs WHERE 1=1" + parts.where + " ORDER BY timestamp LIMIT ? OFFSET ?", bindings, records, message);
    }
    if (error) *error = message;
    return records;
}

}  // namespace logmanager
