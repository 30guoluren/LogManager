#include "storage/log_storage.h"
#include "core/trace_extractor.h"
#include <sqlite3.h>

#include <algorithm>
#include <cctype>
#include <sstream>
#include <utility>
#include <map>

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
// FTS5 同步 trigger 的建表 SQL 常量：init() 用它建 trigger，import_records 在导入前
// 逐个 DROP、导入成功 rebuild FTS 后原样重建（见 log_storage.h 的取舍说明）。
constexpr char kLogsAiTriggerSql[] =
    "CREATE TRIGGER IF NOT EXISTS logs_ai AFTER INSERT ON logs BEGIN INSERT INTO logs_fts(rowid,message,trace_id) VALUES(new.id,new.message,new.trace_id); END;";
constexpr char kLogsAdTriggerSql[] =
    "CREATE TRIGGER IF NOT EXISTS logs_ad AFTER DELETE ON logs BEGIN INSERT INTO logs_fts(logs_fts,rowid,message,trace_id) VALUES('delete',old.id,old.message,old.trace_id); END;";
constexpr char kLogsAuTriggerSql[] =
    "CREATE TRIGGER IF NOT EXISTS logs_au AFTER UPDATE ON logs BEGIN INSERT INTO logs_fts(logs_fts,rowid,message,trace_id) VALUES('delete',old.id,old.message,old.trace_id); INSERT INTO logs_fts(rowid,message,trace_id) VALUES(new.id,new.message,new.trace_id); END;";

// 导入时挂起、成功后重建的次级 B-tree 索引（1M 行实测：逐行维护 3 个索引比挂起后
// 一次性重建慢一个数量级，故 import_records 先 DROP、导入后 CREATE）。
constexpr char kIdxLogsTimestampSql[] = "CREATE INDEX IF NOT EXISTS idx_logs_timestamp ON logs(timestamp);";
constexpr char kIdxLogsLevelSql[] = "CREATE INDEX IF NOT EXISTS idx_logs_level ON logs(level);";
constexpr char kIdxLogsModuleSql[] = "CREATE INDEX IF NOT EXISTS idx_logs_module ON logs(module);";
constexpr char kIdxTraceSql[] = "CREATE INDEX IF NOT EXISTS idx_trace ON logs(trace_id);";

std::string fts_trigger_sqls() {
    return std::string(kLogsAiTriggerSql) + kLogsAdTriggerSql + kLogsAuTriggerSql;
}

std::string import_index_sqls() {
    return std::string(kIdxLogsTimestampSql) + kIdxLogsLevelSql + kIdxLogsModuleSql;
}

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
        // Keyword search is the union of FTS token hits, module substrings, and
        // message substrings. The LIKE branches keep module and substring search
        // useful while the FTS branch preserves indexed whole-word lookup.
        if (use_fts) {
            parts.where += " AND (id IN (SELECT rowid FROM logs_fts WHERE logs_fts MATCH ?)"
                           " OR module LIKE '%'||?||'%' OR message LIKE '%'||?||'%')";
            parts.binds.emplace_back(fts_query(keyword));
            parts.binds.emplace_back(keyword);
            parts.binds.emplace_back(keyword);
        } else {
            parts.where += " AND (module LIKE '%'||?||'%' OR message LIKE '%'||?||'%')";
            parts.binds.emplace_back(keyword);
            parts.binds.emplace_back(keyword);
        }
    }
    return parts;
}

bool run_records(const SqliteDb& db, const std::string& sql, const std::vector<SqlValue>& bindings,
                 std::vector<LogRecord>& records, std::string& error) {
    std::vector<std::vector<SqlValue>> rows;
    error = db.query(sql, bindings, rows);
    if (!error.empty()) return false;
    for (const auto& row : rows) records.push_back({as_text(row[0]), as_level(row[1]), as_text(row[2]), as_text(row[3]), {}, as_text(row[4]), as_text(row[5])});
    return true;
}

}  // namespace

LogStorage::LogStorage(const std::string& path) : db_(std::make_unique<SqliteDb>(path)) {}

std::string LogStorage::init() {
    if (!db_->is_open()) return db_->error();
    const std::string trigger_sql = fts_trigger_sqls();
    auto error = db_->exec(
        "CREATE TABLE IF NOT EXISTS logs(id INTEGER PRIMARY KEY, timestamp TEXT NOT NULL, level INTEGER NOT NULL, module TEXT NOT NULL, message TEXT NOT NULL, source_file TEXT NOT NULL DEFAULT '');"
        );
    if (!error.empty()) return error;
    std::vector<std::vector<SqlValue>> columns;
    error = db_->query("PRAGMA table_info(logs)", {}, columns);
    if (!error.empty()) return error;
    bool has_trace = false;
    for (const auto& column : columns) if (as_text(column[1]) == "trace_id") has_trace = true;
    if (!has_trace && !(error = db_->exec("ALTER TABLE logs ADD COLUMN trace_id TEXT NOT NULL DEFAULT '';")).empty()) return error;
    error = db_->exec(import_index_sqls() + kIdxTraceSql +
        "DROP TRIGGER IF EXISTS logs_ai; DROP TRIGGER IF EXISTS logs_ad; DROP TRIGGER IF EXISTS logs_au;"
        "DROP TABLE IF EXISTS logs_fts;"
        "CREATE VIRTUAL TABLE logs_fts USING fts5(message, trace_id, content='logs', content_rowid='id');" + trigger_sql);
    if (error.empty()) error = db_->exec("INSERT INTO logs_fts(logs_fts) VALUES('rebuild');");
    return error;
}

std::size_t LogStorage::import_records(const std::vector<LogRecord>& records,
                                       std::string* error, std::size_t commit_batch) {
    return import_records(records, commit_batch, error);
}

std::size_t LogStorage::import_records(const std::vector<LogRecord>& records,
                                       std::size_t commit_batch, std::string* error) {
    // 提速 PRAGMA：WAL + synchronous=NORMAL 免去逐事务全量 fsync，temp_store=MEMORY
    // 把排序/临时表放内存。journal_mode 会持久保留为 WAL，synchronous 导入结束恢复 FULL。
    std::string message = db_->exec("PRAGMA journal_mode=WAL;");
    if (message.empty()) message = db_->exec("PRAGMA synchronous=NORMAL;");
    if (message.empty()) message = db_->exec("PRAGMA temp_store=MEMORY;");
    // 分批提交会让 WAL 保持 ~全库大小，默认 1000 页的 autocheckpoint 会在每个
    // commit 边界反复对整个 WAL 做 checkpoint（1M 行时实测占导入总时长的大头），
    // 所以导入期间关掉 autocheckpoint，结束后显式 checkpoint 一次再恢复默认 1000。
    if (message.empty()) message = db_->exec("PRAGMA wal_autocheckpoint=0;");
    if (!message.empty()) { if (error) *error = message; return 0; }
    // 导入期间挂起 FTS5 同步 trigger（见头文件取舍说明），成功后一次性 rebuild。
    message = db_->exec("DROP TRIGGER IF EXISTS logs_ai; DROP TRIGGER IF EXISTS logs_ad; DROP TRIGGER IF EXISTS logs_au;");
    if (!message.empty()) { if (error) *error = message; return 0; }
    // 同样挂起三个次级 B-tree 索引：逐行维护 B-tree 比导入后一次性 CREATE 慢约 10 倍
    // （1M 行实测 inserts 阶段 18.7s vs 2s）。索引在导入全部成功后重建，失败时在收尾
    // 阶段补建，避免留下"无索引"的退化库。
    message = db_->exec("DROP INDEX IF EXISTS idx_logs_timestamp; DROP INDEX IF EXISTS idx_logs_level; DROP INDEX IF EXISTS idx_logs_module;");
    if (!message.empty()) { if (error) *error = message; return 0; }

    const std::size_t batch = commit_batch == 0 ? 5000 : commit_batch;
    std::size_t imported = 0;
    bool failed = false;
    std::string batch_error;
    for (std::size_t offset = 0; !failed && offset < records.size(); offset += batch) {
        const std::size_t count = std::min(batch, records.size() - offset);
        message = db_->exec("BEGIN;");
        if (!message.empty()) break;
        SqliteDb::Statement statement;
        message = db_->prepare("INSERT INTO logs(timestamp,level,module,message,source_file,trace_id) VALUES(?,?,?,?,?,?)", statement);
        for (std::size_t i = 0; message.empty() && i < count; ++i) {
            const auto& record = records[offset + i];
            const std::vector<SqlValue> values{record.timestamp, level_value(record.level), record.module, record.message, record.source_file, record.trace_id.empty() ? extract_trace_id(record.message) : record.trace_id};
            for (std::size_t v = 0; v < values.size(); ++v) {
                message = statement.bind(static_cast<int>(v + 1), values[v]);
                if (!message.empty()) break;
            }
            if (message.empty() && statement.step() != SQLITE_DONE) message = db_->error();
            if (message.empty()) message = statement.reset();
        }
        if (message.empty()) message = db_->exec("COMMIT;");
        if (!message.empty()) {
            // 单批失败：回滚该批，保留已提交批次，停止后续批次并跳过 FTS rebuild。
            batch_error = message;
            failed = true;
            db_->exec("ROLLBACK;");
        } else {
            imported += count;
        }
    }
    if (!failed) {
        // 全部插入成功：重建 FTS 索引（rebuild 与逐条 trigger 插入结果等价，见
        // tests/storage_tests.cpp 的 FtsRebuildEquivalence）、重建 trigger 和次级索引。
        message = db_->exec("INSERT INTO logs_fts(logs_fts) VALUES('rebuild');");
        if (message.empty()) message = db_->exec(fts_trigger_sqls());
        if (message.empty()) message = db_->exec(import_index_sqls());
    } else {
        // 失败路径也补建次级索引，保证库不处于"无索引"退化状态（数据保留已提交批次）。
        db_->exec(import_index_sqls());
    }
    message = failed ? batch_error : message;
    db_->exec("PRAGMA synchronous=FULL;");  // 无论成败都恢复（journal_mode 保留为 WAL）
    db_->exec("PRAGMA wal_autocheckpoint=1000;");
    db_->exec("PRAGMA wal_checkpoint(TRUNCATE);");  // 收尾 checkpoint，避免留下巨大的 .db-wal
    if (error) *error = message;
    return message.empty() || failed ? imported : 0;
}

std::size_t LogStorage::append_batch(const std::vector<LogRecord>& records, std::string* error) {
    if (records.empty()) { if (error) error->clear(); return 0; }
    std::string message = db_->exec("BEGIN;");
    SqliteDb::Statement statement;
    if (message.empty()) message = db_->prepare("INSERT INTO logs(timestamp,level,module,message,source_file,trace_id) VALUES(?,?,?,?,?,?)", statement);
    for (const auto& record : records) {
        const std::vector<SqlValue> values{record.timestamp, level_value(record.level), record.module, record.message, record.source_file, record.trace_id.empty() ? extract_trace_id(record.message) : record.trace_id};
        for (std::size_t i = 0; message.empty() && i < values.size(); ++i) message = statement.bind(static_cast<int>(i + 1), values[i]);
        if (message.empty() && statement.step() != SQLITE_DONE) message = db_->error();
        if (message.empty()) message = statement.reset();
        if (!message.empty()) break;
    }
    if (message.empty()) message = db_->exec("COMMIT;");
    else db_->exec("ROLLBACK;");
    if (error) *error = message;
    return message.empty() ? records.size() : 0;
}

std::size_t LogStorage::replace_source_file(const std::string& source_file,
                                             const std::vector<LogRecord>& records,
                                             std::string* error) {
    std::string message = db_->exec("BEGIN;");
    SqliteDb::Statement delete_statement;
    if (message.empty()) message = db_->prepare("DELETE FROM logs WHERE source_file=?", delete_statement);
    if (message.empty()) message = delete_statement.bind(1, source_file);
    if (message.empty() && delete_statement.step() != SQLITE_DONE) message = db_->error();

    SqliteDb::Statement insert_statement;
    if (message.empty()) message = db_->prepare("INSERT INTO logs(timestamp,level,module,message,source_file,trace_id) VALUES(?,?,?,?,?,?)", insert_statement);
    std::size_t inserted = 0;
    for (const auto& record : records) {
        const std::vector<SqlValue> values{record.timestamp, level_value(record.level), record.module,
                                           record.message, record.source_file, record.trace_id.empty() ? extract_trace_id(record.message) : record.trace_id};
        for (std::size_t i = 0; message.empty() && i < values.size(); ++i)
            message = insert_statement.bind(static_cast<int>(i + 1), values[i]);
        if (message.empty() && insert_statement.step() != SQLITE_DONE) message = db_->error();
        if (message.empty()) message = insert_statement.reset();
        if (!message.empty()) break;
        ++inserted;
    }
    if (message.empty()) message = db_->exec("COMMIT;");
    else db_->exec("ROLLBACK;");
    if (error) *error = message;
    return message.empty() ? inserted : 0;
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

std::array<std::size_t, 6> LogStorage::level_counts(std::string* error) const {
    std::array<std::size_t, 6> counts{};
    std::vector<std::vector<SqlValue>> rows;
    const auto message = db_->query("SELECT level, COUNT(*) FROM logs GROUP BY level", {}, rows);
    if (message.empty()) {
        for (const auto& row : rows) {
            const auto level = std::get<std::int64_t>(row[0]);
            if (level >= 0 && level < static_cast<std::int64_t>(counts.size()))
                counts[static_cast<std::size_t>(level)] = static_cast<std::size_t>(std::get<std::int64_t>(row[1]));
        }
    }
    if (error) *error = message;
    return counts;
}

std::vector<std::tuple<std::string, std::array<std::size_t, 6>>> LogStorage::level_counts_by_minute(
    const std::string& start, const std::string& end, std::string* error) const {
    // Compare at minute granularity: the window bounds are minute strings
    // ("YYYY-MM-DD HH:MM") but stored timestamps carry ":SS"; a raw string
    // comparison would exclude the boundary minute's own rows ("HH:MM:00"
    // sorts after "HH:MM").
    std::string sql = "SELECT substr(timestamp,1,16), level, COUNT(*) FROM logs WHERE 1=1";
    std::vector<SqlValue> binds;
    if (!start.empty()) { sql += " AND substr(timestamp,1,16)>=?"; binds.emplace_back(start.substr(0, 16)); }
    if (!end.empty()) { sql += " AND substr(timestamp,1,16)<=?"; binds.emplace_back(end.substr(0, 16)); }
    sql += " GROUP BY substr(timestamp,1,16), level ORDER BY substr(timestamp,1,16)";
    std::vector<std::vector<SqlValue>> rows;
    const auto message = db_->query(sql, binds, rows);
    std::map<std::string, std::array<std::size_t, 6>> grouped;
    for (const auto& row : rows) {
        auto& counts = grouped[as_text(row[0])];
        const auto level = std::get<std::int64_t>(row[1]);
        if (level >= 0 && level < static_cast<std::int64_t>(counts.size())) counts[static_cast<std::size_t>(level)] = static_cast<std::size_t>(std::get<std::int64_t>(row[2]));
    }
    std::vector<std::tuple<std::string, std::array<std::size_t, 6>>> result;
    for (auto& entry : grouped) result.emplace_back(entry.first, entry.second);
    if (error) *error = message;
    return result;
}

std::vector<std::string> LogStorage::distinct_modules(std::string* error) const {
    std::vector<std::vector<SqlValue>> rows;
    const auto message = db_->query("SELECT DISTINCT module FROM logs ORDER BY module", {}, rows);
    std::vector<std::string> result;
    if (message.empty()) for (const auto& row : rows) result.push_back(std::get<std::string>(row[0]));
    if (error) *error = message;
    return result;
}

std::vector<LogRecord> LogStorage::query_page(std::size_t offset, std::size_t limit,
                                              const std::set<Level>& levels, const std::string& keyword,
                                              const std::string& module, std::string* error) const {
    std::string message;
    auto parts = make_where(levels, keyword, module, true);
    auto bindings = parts.binds; bindings.emplace_back(static_cast<std::int64_t>(limit)); bindings.emplace_back(static_cast<std::int64_t>(offset));
    std::vector<LogRecord> records;
    const std::string base = "SELECT timestamp,level,module,message,source_file,trace_id FROM logs WHERE 1=1" + parts.where + " ORDER BY timestamp,id LIMIT ? OFFSET ?";
    if (!run_records(*db_, base, bindings, records, message) && !keyword.empty()) {
        parts = make_where(levels, keyword, module, false); bindings = parts.binds;
        bindings.emplace_back(static_cast<std::int64_t>(limit)); bindings.emplace_back(static_cast<std::int64_t>(offset)); records.clear();
        run_records(*db_, "SELECT timestamp,level,module,message,source_file,trace_id FROM logs WHERE 1=1" + parts.where + " ORDER BY timestamp,id LIMIT ? OFFSET ?", bindings, records, message);
    }
    if (error) *error = message;
    return records;
}

std::size_t LogStorage::for_each_filtered(
    const ClusterQuery& query,
    const std::function<bool(std::int64_t id, std::string_view message)>& visitor,
    std::string* error) const {
    std::set<Level> levels;
    for (const int level : query.levels) levels.insert(static_cast<Level>(level));
    std::string message_error;
    auto execute = [&](bool use_fts, bool may_fallback) {
        auto parts = make_where(levels, query.keyword, query.module, use_fts);
        SqliteDb::Statement statement;
        message_error = db_->prepare("SELECT id,message FROM logs WHERE 1=1" + parts.where + " ORDER BY id", statement);
        if (!message_error.empty()) return std::pair<std::size_t, bool>{0, false};
        for (std::size_t i = 0; i < parts.binds.size(); ++i) {
            message_error = statement.bind(static_cast<int>(i + 1), parts.binds[i]);
            if (!message_error.empty()) return std::pair<std::size_t, bool>{0, false};
        }
        std::size_t visited = 0;
        int rc = SQLITE_OK;
        while ((rc = statement.step()) == SQLITE_ROW) {
            const auto id = std::get<std::int64_t>(statement.value(0));
            const auto row_value = statement.value(1);
            const auto text = std::get_if<std::string>(&row_value);
            const std::string row_message = text ? *text : std::string{};
            ++visited;
            if (visitor && !visitor(id, row_message)) {
                message_error.clear();
                return std::pair<std::size_t, bool>{visited, true};
            }
        }
        if (rc == SQLITE_DONE) {
            message_error.clear();
            return std::pair<std::size_t, bool>{visited, true};
        }
        message_error = db_->error();
        return std::pair<std::size_t, bool>{visited, !may_fallback || visited != 0};
    };
    auto result = execute(true, true);
    if (!result.second && !query.keyword.empty()) result = execute(false, false);
    if (error) *error = message_error;
    return result.first;
}

std::vector<LogRecord> LogStorage::query_by_ids(const std::vector<std::int64_t>& ids,
                                               std::size_t offset, std::size_t limit,
                                               std::string* error) const {
    std::vector<LogRecord> records;
    if (ids.empty() || limit == 0) { if (error) error->clear(); return records; }
    std::vector<std::int64_t> ordered = ids;
    std::sort(ordered.begin(), ordered.end());
    ordered.erase(std::unique(ordered.begin(), ordered.end()), ordered.end());
    std::size_t skipped = 0;
    std::string message_error;
    constexpr std::size_t kBindChunk = 500;
    for (std::size_t base = 0; base < ordered.size() && records.size() < limit; base += kBindChunk) {
        const auto count = std::min(kBindChunk, ordered.size() - base);
        std::string sql = "SELECT timestamp,level,module,message,source_file,trace_id FROM logs WHERE id IN (";
        std::vector<SqlValue> binds;
        binds.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            if (i != 0) sql += ',';
            sql += '?';
            binds.emplace_back(ordered[base + i]);
        }
        sql += ") ORDER BY id";
        std::vector<std::vector<SqlValue>> rows;
        message_error = db_->query(sql, binds, rows);
        if (!message_error.empty()) break;
        for (const auto& row : rows) {
            if (skipped < offset) { ++skipped; continue; }
            records.push_back({as_text(row[0]), as_level(row[1]), as_text(row[2]), as_text(row[3]), {}, as_text(row[4]), as_text(row[5])});
            if (records.size() == limit) break;
        }
    }
    if (error) *error = message_error;
    return records;
}

std::vector<std::pair<std::int64_t, Level>> LogStorage::query_id_levels_by_ids(
    const std::vector<std::int64_t>& ids, std::string* error) const {
    std::vector<std::pair<std::int64_t, Level>> result;
    if (ids.empty()) { if (error) error->clear(); return result; }
    std::vector<std::int64_t> ordered = ids;
    std::sort(ordered.begin(), ordered.end());
    ordered.erase(std::unique(ordered.begin(), ordered.end()), ordered.end());
    std::string message_error;
    constexpr std::size_t kBindChunk = 500;
    for (std::size_t base = 0; base < ordered.size(); base += kBindChunk) {
        const auto count = std::min(kBindChunk, ordered.size() - base);
        std::string sql = "SELECT id,level FROM logs WHERE id IN (";
        std::vector<SqlValue> binds;
        binds.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            if (i != 0) sql += ',';
            sql += '?';
            binds.emplace_back(ordered[base + i]);
        }
        sql += ") ORDER BY id";
        std::vector<std::vector<SqlValue>> rows;
        message_error = db_->query(sql, binds, rows);
        if (!message_error.empty()) break;
        for (const auto& row : rows) result.emplace_back(std::get<std::int64_t>(row[0]), as_level(row[1]));
    }
    if (error) *error = message_error;
    return result;
}

std::vector<LogRecord> LogStorage::query_by_trace(const std::string& trace, std::size_t offset,
                                                  std::size_t limit, std::string* error) const {
    std::vector<std::vector<SqlValue>> rows;
    auto message = db_->query("SELECT timestamp,level,module,message,source_file,trace_id FROM logs WHERE trace_id=? ORDER BY timestamp,id LIMIT ? OFFSET ?",
        {trace, static_cast<std::int64_t>(limit), static_cast<std::int64_t>(offset)}, rows);
    std::vector<LogRecord> records;
    for (const auto& row : rows) records.push_back({as_text(row[0]), as_level(row[1]), as_text(row[2]), as_text(row[3]), {}, as_text(row[4]), as_text(row[5])});
    if (error) *error = message;
    return records;
}

std::size_t LogStorage::trace_count(const std::string& trace, std::string* error) const {
    std::vector<std::vector<SqlValue>> rows;
    const auto message = db_->query("SELECT COUNT(*) FROM logs WHERE trace_id=?", {trace}, rows);
    if (error) *error = message;
    return message.empty() && !rows.empty() ? static_cast<std::size_t>(std::get<std::int64_t>(rows[0][0])) : 0;
}

std::size_t LogStorage::trace_source_file_count(const std::string& trace, std::string* error) const {
    std::vector<std::vector<SqlValue>> rows;
    const auto message = db_->query("SELECT COUNT(DISTINCT source_file) FROM logs WHERE trace_id=?", {trace}, rows);
    if (error) *error = message;
    return message.empty() && !rows.empty() ? static_cast<std::size_t>(std::get<std::int64_t>(rows[0][0])) : 0;
}

std::size_t LogStorage::distinct_trace_count(const std::string& start, const std::string& end, std::string* error) const {
    std::string sql = "SELECT COUNT(DISTINCT trace_id) FROM logs WHERE trace_id<>''";
    std::vector<SqlValue> binds;
    if (!start.empty()) { sql += " AND timestamp>=?"; binds.emplace_back(start); }
    if (!end.empty()) { sql += " AND timestamp<=?"; binds.emplace_back(end); }
    std::vector<std::vector<SqlValue>> rows;
    const auto message = db_->query(sql, binds, rows);
    if (error) *error = message;
    return message.empty() && !rows.empty() ? static_cast<std::size_t>(std::get<std::int64_t>(rows[0][0])) : 0;
}

}  // namespace logmanager
