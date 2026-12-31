// What the administrator decides for the whole vault, and the part numbers that it gives.
#include "vault_impl.hpp"
#include "wire.hpp"

#include <algorithm>
#include <iterator>
#include <set>
#include <utility>

namespace spark3d::services::pdm {

namespace {

constexpr const char* kSettings = "settings"; // In the table meta
constexpr int kMostNumbers = 10000;           // At once

std::string Described(const VaultSettings& settings) {
    std::string text = settings.numbers.pattern.empty() ? "No part numbers"
                                                        : "Part numbers " + settings.numbers.pattern + ", next " + std::to_string(settings.numbers.next);
    const auto& [pdf, dxf, step] = settings.releases;
    std::string kinds;
    for (const auto& [isMade, name] : {std::pair{pdf, "PDF"}, std::pair{dxf, "DXF"}, std::pair{step, "STEP"}}) {
        if (isMade) {
            kinds += (kinds.empty() ? "" : ", ") + std::string(name);
        }
    }
    return text + ". Files at a release: " + (kinds.empty() ? "none" : kinds) + (settings.reviews.secondPerson ? ". A second person approves" : "") +
           (settings.reviews.notesDone ? ". Comments are done before a release" : "");
}

/// The numbers of a property, also of kInnerNumbersProperty
void AddNumbers(const std::string& value, std::set<std::string>& numbers) {
    numbers.insert(value); // A number can have a comma in it.
    for (std::size_t from = 0; from < value.size();) {
        const std::size_t to = std::min(value.find(", ", from), value.size());
        numbers.insert(value.substr(from, to - from));
        from = to + 2;
    }
}

} // namespace

void Vault::Impl::Store(const VaultSettings& settings) {
    db.Run("INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)", kSettings, nlohmann::json(settings).dump());
}

VaultSettings Vault::Impl::Settings() const {
    const auto saved = nlohmann::json::parse(Meta(kSettings), nullptr, false);
    return saved.is_object() ? saved.get<VaultSettings>() : VaultSettings{};
}

VaultSettings Vault::Settings() const {
    return impl_->Settings();
}

void Vault::ChangeSettings(const User& by, const VaultSettings& settings) {
    Need(by, Role::Administrator);
    if (const auto problem = PatternProblem(settings.numbers.pattern)) {
        throw VaultError(*problem);
    }
    if (settings.numbers.next < 1 || settings.numbers.next > 999'999'999'999) {
        throw VaultError("The next number has to be 1 or more.");
    }
    if (settings == Settings()) {
        return;
    }
    Transaction all(impl_->db);
    impl_->Store(settings);
    impl_->Log(0, by, "Changed the settings of the vault", Described(settings));
    all.Commit();
}

std::vector<std::string> Vault::TakeNumbers(const User& by, int count) {
    Need(by, Role::Editor);
    if (count < 1 || count > kMostNumbers) {
        throw VaultError("The vault cannot give this many part numbers at once.");
    }
    auto settings = Settings();
    if (settings.numbers.pattern.empty()) {
        throw VaultError("This vault gives no part numbers.");
    }
    // Of all versions, also the deleted ones: a number is never given twice.
    std::set<std::string> used;
    for (auto rows = impl_->db.Query("SELECT DISTINCT value FROM properties WHERE name = ? OR name = ?", kNumberProperty, kInnerNumbersProperty);
         rows.Next();) {
        AddNumbers(rows.Text(0), used);
    }
    for (auto rows = impl_->db.Query("SELECT number FROM items"); rows.Next();) {
        used.insert(rows.Text(0));
    }
    std::vector<std::string> numbers;
    while (static_cast<int>(numbers.size()) < count) {
        std::string number = NumberFor(settings.numbers.pattern, settings.numbers.next++);
        if (!used.contains(number)) {
            numbers.push_back(std::move(number));
        }
    }
    Transaction all(impl_->db);
    impl_->Store(settings);
    impl_->Log(0, by, "Gave part numbers", numbers.size() == 1 ? numbers.front() : numbers.front() + " to " + numbers.back());
    all.Commit();
    return numbers;
}

std::vector<std::string> Vault::UsedNumbers(const std::vector<std::string>& numbers) const {
    std::set<std::string> there;
    auto rows = impl_->db.Query("SELECT DISTINCT p.value FROM files f JOIN versions v ON v.file = f.id AND v.number = f.version JOIN properties p ON p.version = v.id "
                                "WHERE f.deleted = 0 AND (p.name = ? OR p.name = ?)", kNumberProperty, kInnerNumbersProperty);
    while (rows.Next()) {
        AddNumbers(rows.Text(0), there);
    }
    std::vector<std::string> used;
    std::ranges::copy_if(numbers, std::back_inserter(used), [&there](const std::string& number) { return there.contains(number); });
    return used;
}

} // namespace spark3d::services::pdm
