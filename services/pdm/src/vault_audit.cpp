// The record about releases, which nobody can change without a trace.
#include "vault_impl.hpp"

#include <QCryptographicHash>

#include <nlohmann/json.hpp>

namespace spark3d::services::pdm {

namespace {

/// Everything that a line says, and the hash of the line before it.
std::string HashOfRecord(const AuditRecord& record, Id order, const std::string& previous) {
    const std::string text =
        nlohmann::json::array({previous, record.id, record.time, record.user, order, record.action, record.reason, record.files}).dump();
    return QCryptographicHash::hash(QByteArray::fromStdString(text), QCryptographicHash::Sha256).toHex().toStdString();
}

constexpr const char* kRecord = "SELECT id, time, user, action, reason, files, hash, change_order FROM audit ";

AuditRecord ReadRecord(const Statement& row) {
    return {row.Number(0), row.Number(1), row.Text(2), row.Text(3), row.Text(4), row.Text(5), row.Text(6)};
}

} // namespace

void Vault::Impl::Audit(const User& by, const std::string& action, const std::string& reason, const std::string& files, Id order) {
    if (rules < 4) {
        return; // Every copy of a vault in Google Drive has the same record.
    }
    AuditRecord record{0, Clock(), by.name, action, reason, files, {}};
    std::string previous;
    if (auto last = db.Query("SELECT id, hash FROM audit ORDER BY id DESC LIMIT 1"); last.Next()) {
        record.id = last.Number(0);
        previous = last.Text(1);
    }
    ++record.id;
    db.Run("INSERT INTO audit (id, time, user, change_order, action, reason, files, hash) VALUES (?, ?, ?, ?, ?, ?, ?, ?)", record.id, record.time,
           record.user, order, record.action, record.reason, record.files, HashOfRecord(record, order, previous));
}

std::vector<AuditRecord> Vault::Impl::RecordOf(Id order) const {
    std::vector<AuditRecord> lines;
    for (auto rows = db.Query(std::string(kRecord) + "WHERE change_order = ? ORDER BY id", order); rows.Next();) {
        lines.push_back(ReadRecord(rows));
    }
    return lines;
}

bool Vault::Impl::IsRecordIntact() const {
    std::string previous;
    Id number = 0;
    for (auto rows = db.Query(std::string(kRecord) + "ORDER BY id"); rows.Next();) {
        const auto record = ReadRecord(rows);
        if (record.id != ++number || record.hash != HashOfRecord(record, rows.Number(7), previous)) {
            return false;
        }
        previous = record.hash;
    }
    return true;
}

} // namespace spark3d::services::pdm
