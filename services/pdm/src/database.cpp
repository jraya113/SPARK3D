#include "database.hpp"

#include "spark3d/services/pdm/vault_types.hpp"

#include <sqlite3.h>

#include <string>
#include <utility>

namespace spark3d::services::pdm {

namespace {

[[noreturn]] void FailWith(sqlite3* database) {
    throw VaultError(std::string("The database of the vault reported: ") + (database ? sqlite3_errmsg(database) : "out of memory"));
}

} // namespace

Statement::Statement(sqlite3* database, std::string_view sql) : database_(database) {
    if (sqlite3_prepare_v2(database_, sql.data(), static_cast<int>(sql.size()), &statement_, nullptr) != SQLITE_OK) {
        Fail();
    }
}

Statement::~Statement() {
    sqlite3_finalize(statement_);
}

Statement::Statement(Statement&& other) noexcept
    : database_(other.database_), statement_(std::exchange(other.statement_, nullptr)), bound_(other.bound_) {}

void Statement::Fail() const {
    FailWith(database_);
}

void Statement::Bind(std::int64_t value) {
    if (sqlite3_bind_int64(statement_, ++bound_, value) != SQLITE_OK) {
        Fail();
    }
}

void Statement::Bind(const std::string& value) {
    // Null tells SQLite to copy the text (SQLITE_TRANSIENT is an old-style cast, which GCC warns about).
    static const auto kCopy = reinterpret_cast<sqlite3_destructor_type>(static_cast<std::intptr_t>(-1));
    if (sqlite3_bind_text(statement_, ++bound_, value.data(), static_cast<int>(value.size()), kCopy) != SQLITE_OK) {
        Fail();
    }
}

bool Statement::Next() {
    const int result = sqlite3_step(statement_);
    if (result != SQLITE_ROW && result != SQLITE_DONE) {
        Fail();
    }
    return result == SQLITE_ROW;
}

std::int64_t Statement::Number(int column) const {
    return sqlite3_column_int64(statement_, column);
}

std::string Statement::Text(int column) const {
    const auto* text = sqlite3_column_text(statement_, column);
    return text ? std::string(reinterpret_cast<const char*>(text), static_cast<std::size_t>(sqlite3_column_bytes(statement_, column)))
                : std::string();
}

Database::Database(const std::string& file) {
    if (sqlite3_open_v2(file.c_str(), &handle_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE | SQLITE_OPEN_FULLMUTEX, nullptr) != SQLITE_OK) {
        const std::string reason = handle_ ? sqlite3_errmsg(handle_) : "out of memory";
        sqlite3_close(handle_);
        throw VaultError("The database of the vault cannot be opened: " + reason);
    }
    sqlite3_busy_timeout(handle_, 10000);
    try {
        // FULL: a version that the server has confirmed survives a power cut.
        Script("PRAGMA journal_mode = WAL; PRAGMA synchronous = FULL; PRAGMA foreign_keys = ON; "
               "PRAGMA secure_delete = ON;"); // What is deleted is overwritten.
    } catch (...) {
        sqlite3_close(handle_);
        throw;
    }
}

Database::~Database() {
    sqlite3_close(handle_);
}

void Database::Script(const std::string& sql) {
    if (sqlite3_exec(handle_, sql.c_str(), nullptr, nullptr, nullptr) != SQLITE_OK) {
        FailWith(handle_);
    }
}

std::int64_t Database::LastId() const {
    return sqlite3_last_insert_rowid(handle_);
}

void Database::CopyTo(const std::string& file) {
    sqlite3* target = nullptr;
    int result = sqlite3_open(file.c_str(), &target);
    if (result == SQLITE_OK) {
        if (auto* backup = sqlite3_backup_init(target, "main", handle_, "main")) {
            sqlite3_backup_step(backup, -1);
            sqlite3_backup_finish(backup);
        }
        result = sqlite3_errcode(target);
    }
    const std::string reason = target ? sqlite3_errmsg(target) : "out of memory";
    sqlite3_close(target);
    if (result != SQLITE_OK) {
        throw VaultError("The database could not be copied: " + reason);
    }
}

Transaction::Transaction(Database& database) : database_(database), level_(database.open_) {
    database_.Script(level_ == 0 ? std::string("BEGIN IMMEDIATE") : "SAVEPOINT inner" + std::to_string(level_));
    ++database_.open_;
}

void Transaction::Commit() {
    database_.Script(level_ == 0 ? std::string("COMMIT") : "RELEASE inner" + std::to_string(level_));
    open_ = false;
    --database_.open_;
}

Transaction::~Transaction() {
    if (open_) {
        --database_.open_;
        try {
            const std::string inner = "inner" + std::to_string(level_);
            database_.Script(level_ == 0 ? std::string("ROLLBACK") : "ROLLBACK TO " + inner + "; RELEASE " + inner);
        } catch (const VaultError&) {
            // SQLite has undone it already, for example because the disk is full.
        }
    }
}

} // namespace spark3d::services::pdm
