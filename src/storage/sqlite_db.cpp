#include "storage/sqlite_db.h"

#include <sqlite3.h>
#include <utility>

namespace logmanager {

SqliteDb::Statement::Statement(sqlite3_stmt* statement) : statement_(statement) {}
SqliteDb::Statement::~Statement() { if (statement_) sqlite3_finalize(statement_); }
SqliteDb::Statement::Statement(Statement&& other) noexcept : statement_(other.statement_) { other.statement_ = nullptr; }
SqliteDb::Statement& SqliteDb::Statement::operator=(Statement&& other) noexcept {
    if (this != &other) { if (statement_) sqlite3_finalize(statement_); statement_ = other.statement_; other.statement_ = nullptr; }
    return *this;
}

std::string SqliteDb::Statement::bind(int index, const SqlValue& value) {
    int rc = SQLITE_MISUSE;
    if (std::holds_alternative<std::nullptr_t>(value)) rc = sqlite3_bind_null(statement_, index);
    else if (const auto* integer = std::get_if<std::int64_t>(&value)) rc = sqlite3_bind_int64(statement_, index, *integer);
    else { const auto& text = std::get<std::string>(value); rc = sqlite3_bind_text(statement_, index, text.data(), static_cast<int>(text.size()), SQLITE_TRANSIENT); }
    return rc == SQLITE_OK ? std::string{} : sqlite3_errstr(rc);
}
int SqliteDb::Statement::step() { return statement_ ? sqlite3_step(statement_) : SQLITE_MISUSE; }
std::string SqliteDb::Statement::reset() {
    if (!statement_) return "Invalid SQLite statement";
    int rc = sqlite3_reset(statement_);
    if (rc == SQLITE_OK) rc = sqlite3_clear_bindings(statement_);
    return rc == SQLITE_OK ? std::string{} : sqlite3_errstr(rc);
}
int SqliteDb::Statement::columns() const { return statement_ ? sqlite3_column_count(statement_) : 0; }
SqlValue SqliteDb::Statement::value(int column) const {
    switch (sqlite3_column_type(statement_, column)) {
    case SQLITE_INTEGER: return static_cast<std::int64_t>(sqlite3_column_int64(statement_, column));
    case SQLITE_TEXT: { const auto* text = reinterpret_cast<const char*>(sqlite3_column_text(statement_, column)); const int size = sqlite3_column_bytes(statement_, column); return std::string(text ? text : "", static_cast<std::size_t>(size)); }
    default: return nullptr;
    }
}

SqliteDb::SqliteDb(const std::string& path) {
    const int rc = sqlite3_open(path.c_str(), &db_);
    if (rc != SQLITE_OK) { open_error_ = db_ ? sqlite3_errmsg(db_) : sqlite3_errstr(rc); if (db_) { sqlite3_close(db_); db_ = nullptr; } }
    else {
        // Retry briefly on SQLITE_BUSY instead of failing the first blocked
        // operation: concurrent readers (another process or test connection
        // holding a read transaction) must not kill the monitor worker.
        if (sqlite3_busy_timeout(db_, 5000) != SQLITE_OK && db_)
            open_error_ = sqlite3_errmsg(db_);
    }
}
SqliteDb::~SqliteDb() { if (db_) sqlite3_close(db_); }
bool SqliteDb::is_open() const noexcept { return db_ != nullptr; }
std::string SqliteDb::error() const { return db_ ? sqlite3_errmsg(db_) : open_error_; }
std::string SqliteDb::exec(const std::string& sql) {
    if (!db_) return error();
    char* message = nullptr;
    const int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &message);
    std::string result;
    if (rc != SQLITE_OK) result = message != nullptr ? message : sqlite3_errmsg(db_);
    sqlite3_free(message);
    return result;
}
std::string SqliteDb::prepare(const std::string& sql, Statement& statement) {
    sqlite3_stmt* raw = nullptr;
    const int rc = sqlite3_prepare_v2(db_, sql.c_str(), -1, &raw, nullptr);
    if (rc != SQLITE_OK) { if (raw) sqlite3_finalize(raw); return error(); }
    statement = Statement(raw);
    return {};
}
std::string SqliteDb::query(const std::string& sql, const std::vector<SqlValue>& bindings,
                            std::vector<std::vector<SqlValue>>& rows) const {
    sqlite3_stmt* raw = nullptr;
    int rc = sqlite3_prepare_v2(db_, sql.c_str(), -1, &raw, nullptr);
    if (rc != SQLITE_OK) return error();
    Statement statement(raw);
    for (std::size_t i = 0; i < bindings.size(); ++i) { const auto err = statement.bind(static_cast<int>(i + 1), bindings[i]); if (!err.empty()) return err; }
    while ((rc = statement.step()) == SQLITE_ROW) {
        std::vector<SqlValue> row;
        row.reserve(static_cast<std::size_t>(statement.columns()));
        for (int col = 0; col < statement.columns(); ++col) row.push_back(statement.value(col));
        rows.push_back(std::move(row));
    }
    return rc == SQLITE_DONE ? std::string{} : error();
}

}  // namespace logmanager
