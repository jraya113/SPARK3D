#pragma once

#include <cstdint>
#include <string>
#include <string_view>

struct sqlite3;
struct sqlite3_stmt;

namespace spark3d::services::pdm {

/// The rows of a query.
class Statement {
public:
    Statement(sqlite3* database, std::string_view sql);
    ~Statement();
    Statement(Statement&& other) noexcept;
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
    Statement& operator=(Statement&&) = delete;

    void Bind(std::int64_t value);
    void Bind(const std::string& value);
    /// Goes to the next row. False after the last one.
    bool Next();
    [[nodiscard]] std::int64_t Number(int column) const;
    [[nodiscard]] int Int(int column) const { return static_cast<int>(Number(column)); }
    [[nodiscard]] std::string Text(int column) const;

private:
    [[noreturn]] void Fail() const;
    sqlite3* database_;
    sqlite3_stmt* statement_ = nullptr;
    int bound_ = 0;
};

/// An SQLite database. Everything throws VaultError when it fails.
class Database {
public:
    explicit Database(const std::string& file);
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    /// Runs several statements that take no values.
    void Script(const std::string& sql);
    template <typename... Values>
    [[nodiscard]] Statement Query(std::string_view sql, const Values&... values) {
        Statement statement(handle_, sql);
        (statement.Bind(values), ...);
        return statement;
    }
    template <typename... Values>
    void Run(std::string_view sql, const Values&... values) {
        auto statement = Query(sql, values...);
        while (statement.Next()) {
        }
    }
    [[nodiscard]] std::int64_t LastId() const;
    /// Writes a copy that is complete, also while the server is at work.
    void CopyTo(const std::string& file);

private:
    sqlite3* handle_ = nullptr;
};

/// Undoes everything since it was made, unless Commit is called.
class Transaction {
public:
    explicit Transaction(Database& database) : database_(database) { database_.Script("BEGIN IMMEDIATE"); }
    ~Transaction();
    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;
    void Commit() {
        database_.Script("COMMIT");
        open_ = false;
    }

private:
    Database& database_;
    bool open_ = true;
};

} // namespace spark3d::services::pdm
