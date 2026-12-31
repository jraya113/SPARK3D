// The changes of the vault one after the other, for programs that follow it.
#include "vault_impl.hpp"

#include <algorithm>

namespace spark3d::services::pdm {

VaultChanges Vault::ChangesAfter(Id change, int count) const {
    constexpr int kMost = 1000;
    VaultChanges list;
    list.last = std::max(change, Id{0});
    auto rows = impl_->db.Query("SELECT id, file, time, user, action, detail FROM events WHERE id > ? ORDER BY id LIMIT ?", list.last, std::clamp(count, 1, kMost));
    while (rows.Next()) {
        const Id file = rows.Number(1);
        list.last = rows.Number(0);
        list.changes.push_back({list.last, file, {}, rows.Number(2), rows.Text(3), rows.Text(4), rows.Text(5)});
        if (file != 0) {
            list.changes.back().path = impl_->File(file).path;
        }
    }
    return list;
}

} // namespace spark3d::services::pdm
