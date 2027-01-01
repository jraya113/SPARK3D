// What the vault knows about part numbers, and where the lists for the workshop differ from the designs.
#include "vault_impl.hpp"

#include <QString>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <set>

namespace spark3d::services::pdm {

namespace {

constexpr std::size_t kMostItems = 20'000; // In one change
constexpr const char* kItemColumns = "SELECT number, description, source, unit, supplier, supplier_number, cost, currency, notes FROM items ";
constexpr const char* kChangeColumns = "SELECT parent, part, kind, quantity FROM list_changes ";

std::vector<Item> ReadItems(Statement rows) {
    std::vector<Item> items;
    while (rows.Next()) {
        items.push_back({rows.Text(0), rows.Text(1), rows.Int(2) == static_cast<int>(Source::Bought) ? Source::Bought : Source::Made, rows.Text(3), rows.Text(4), rows.Text(5),
                         rows.Text(6), rows.Text(7), rows.Text(8)});
    }
    return items;
}

std::vector<ListChange> ReadChanges(Statement rows) {
    std::vector<ListChange> changes;
    while (rows.Next()) {
        changes.push_back({rows.Text(0), rows.Text(1), static_cast<ListChange::Kind>(rows.Int(2)), CostOf(rows.Text(3)).value_or(0.0)});
    }
    return changes;
}

void NeedNumber(const std::string& number) {
    if (number.empty() || number.front() == ' ' || number.back() == ' ' ||
        std::ranges::any_of(number, [](char c) { return static_cast<unsigned char>(c) < 0x20; })) {
        throw VaultError("An item needs a part number without spaces at its ends.");
    }
    if (number.size() > kLongestNumber) {
        throw VaultError("This part number is too long.");
    }
}

void NeedGood(const Item& item) {
    NeedNumber(item.number);
    if (item.source != Source::Made && item.source != Source::Bought) {
        throw VaultError(item.number + " has to be made or bought.");
    }
    for (const auto* text : {&item.description, &item.unit, &item.supplier, &item.supplierNumber, &item.cost, &item.currency, &item.notes}) {
        if (text->size() > kLongestItemText) {
            throw VaultError("A text of " + item.number + " is too long.");
        }
    }
    if (!item.cost.empty() && !CostOf(item.cost)) {
        throw VaultError("The cost of " + item.number + " is not a number: " + item.cost);
    }
}

/// Names a few of them, for the history
std::string Some(const std::vector<std::string>& numbers) {
    constexpr std::size_t kNamed = 5;
    std::string text;
    for (std::size_t i = 0; i < std::min(numbers.size(), kNamed); ++i) {
        text += (i == 0 ? "" : ", ") + numbers[i];
    }
    return numbers.size() > kNamed ? text + " and " + std::to_string(numbers.size() - kNamed) + " more" : text;
}

std::string NumberText(double number) {
    return QString::number(number, 'g', 15).toStdString();
}

} // namespace

ItemBook Vault::Items(const std::vector<std::string>& numbers) const {
    auto& db = impl_->db;
    if (numbers.empty()) {
        return {ReadItems(db.Query(std::string(kItemColumns) + "ORDER BY key")), ReadChanges(db.Query(std::string(kChangeColumns) + "ORDER BY parent_key, part_key"))};
    }
    ItemBook book;
    std::set<std::string> keys;
    for (const auto& number : numbers) {
        keys.insert(KeyOf(number));
    }
    std::set<std::string> added;
    for (const auto& key : keys) {
        for (auto& change : ReadChanges(db.Query(std::string(kChangeColumns) + "WHERE parent_key = ? ORDER BY part_key", key))) {
            added.insert(KeyOf(change.part));
            book.changes.push_back(std::move(change));
        }
    }
    keys.merge(added);
    for (const auto& key : keys) {
        std::ranges::move(ReadItems(db.Query(std::string(kItemColumns) + "WHERE key = ?", key)), std::back_inserter(book.items));
    }
    return book;
}

void Vault::StoreItems(const User& by, const std::vector<Item>& items) {
    Need(by, Role::Editor);
    if (items.size() > kMostItems) {
        throw VaultError("These are too many items at once.");
    }
    Transaction all(impl_->db);
    std::vector<std::string> changed;
    for (const auto& item : items) {
        NeedGood(item);
        const std::string key = KeyOf(item.number);
        const auto before = ReadItems(impl_->db.Query(std::string(kItemColumns) + "WHERE key = ?", key));
        if (!before.empty() && before.front() == item) {
            continue;
        }
        impl_->db.Run("INSERT OR REPLACE INTO items (key, number, description, source, unit, supplier, supplier_number, cost, currency, notes) "
                      "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)",
                      key, item.number, item.description, static_cast<Id>(item.source), item.unit, item.supplier, item.supplierNumber, item.cost, item.currency, item.notes);
        changed.push_back(item.number + (item.cost.empty() ? "" : " (" + item.cost + (item.currency.empty() ? "" : " " + item.currency) + ")"));
    }
    if (!changed.empty()) {
        impl_->Log(0, by, "Changed items", Some(changed));
    }
    all.Commit();
}

void Vault::RemoveItems(const User& by, const std::vector<std::string>& numbers) {
    Need(by, Role::Editor);
    Transaction all(impl_->db);
    std::vector<std::string> removed;
    for (const auto& number : numbers) {
        const std::string key = KeyOf(number);
        if (auto user = impl_->db.Query("SELECT parent FROM list_changes WHERE part_key = ? AND kind = ? LIMIT 1", key, static_cast<Id>(ListChange::Kind::Add)); user.Next()) {
            throw VaultError(number + " was added to the manufacturing list of " + user.Text(0) + ". Take it out there first.");
        }
        if (impl_->db.Query("SELECT 1 FROM items WHERE key = ?", key).Next()) {
            impl_->db.Run("DELETE FROM items WHERE key = ?", key);
            removed.push_back(number);
        }
    }
    if (!removed.empty()) {
        impl_->Log(0, by, "Deleted items", Some(removed));
    }
    all.Commit();
}

void Vault::ChangeList(const User& by, const std::string& parent, const std::vector<ListChange>& changes) {
    Need(by, Role::Editor);
    NeedNumber(parent);
    if (changes.size() > kMostItems) {
        throw VaultError("These are too many changes at once.");
    }
    const std::string key = KeyOf(parent);
    const auto before = ReadChanges(impl_->db.Query(std::string(kChangeColumns) + "WHERE parent_key = ? ORDER BY part_key", key));
    Transaction all(impl_->db);
    impl_->db.Run("DELETE FROM list_changes WHERE parent_key = ?", key);
    for (const auto& change : changes) {
        NeedNumber(change.part);
        if (KeyOf(change.part) == key) {
            throw VaultError(parent + " cannot be a part of itself.");
        }
        if (change.kind != ListChange::Kind::Add && change.kind != ListChange::Kind::Quantity && change.kind != ListChange::Kind::LeaveOut) {
            throw VaultError("There is no such change of a list.");
        }
        const bool isOut = change.kind == ListChange::Kind::LeaveOut;
        if (!isOut && !(std::isfinite(change.quantity) && change.quantity > 0.0 && change.quantity <= kLargestQuantity)) {
            throw VaultError("The quantity of " + change.part + " has to be more than 0.");
        }
        impl_->db.Run("INSERT OR REPLACE INTO list_changes (parent_key, part_key, parent, part, kind, quantity) VALUES (?, ?, ?, ?, ?, ?)", key, KeyOf(change.part), parent,
                      change.part, static_cast<Id>(change.kind), NumberText(isOut ? 0.0 : change.quantity));
    }
    const auto after = ReadChanges(impl_->db.Query(std::string(kChangeColumns) + "WHERE parent_key = ? ORDER BY part_key", key));
    if (after == before) {
        return;
    }
    std::vector<std::string> parts;
    for (const auto& change : after) {
        parts.push_back(change.kind == ListChange::Kind::LeaveOut ? change.part + " left out" : NumberText(change.quantity) + " x " + change.part);
    }
    impl_->Log(0, by, "Changed a manufacturing list", parent + ": " + (parts.empty() ? "as in the design" : Some(parts)));
    all.Commit();
}

} // namespace spark3d::services::pdm
