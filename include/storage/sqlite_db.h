#ifndef LOGMANAGER_STORAGE_SQLITE_DB_H
#define LOGMANAGER_STORAGE_SQLITE_DB_H

#include <cstdint>
#include <cstddef>
#include <string>
#include <variant>
#include <vector>

struct sqlite3;
struct sqlite3_stmt;

namespace logmanager {

using SqlValue = std::variant<std::nullptr_t, std::int64_t, std::string>;

class SqliteDb {
public:
    class Statement {
    public:
        Statement() = default;
        explicit Statement(sqlite3_stmt* statement);
        ~Statement();
        Statement(Statement&& other) noexcept;
        Statement& operator=(Statement&& other) noexcept;
        Statement(const Statement&) = delete;
        Statement& operator=(const Statement&) = delete;
        std::string bind(int index, const SqlValue& value);
        int step();
        std::string reset();
        int columns() const;
        SqlValue value(int column) const;
        sqlite3_stmt* native() const noexcept { return statement_; }
    private:
        sqlite3_stmt* statement_ = nullptr;
    };

    explicit SqliteDb(const std::string& path);
    ~SqliteDb();
    SqliteDb(const SqliteDb&) = delete;
    SqliteDb& operator=(const SqliteDb&) = delete;
    bool is_open() const noexcept;
    std::string error() const;
    std::string exec(const std::string& sql);
    std::string prepare(const std::string& sql, Statement& statement);
    std::string query(const std::string& sql, const std::vector<SqlValue>& bindings,
                      std::vector<std::vector<SqlValue>>& rows) const;
    sqlite3* native() const noexcept { return db_; }

private:
    sqlite3* db_ = nullptr;
    std::string open_error_;
};

}  // namespace logmanager

#endif
