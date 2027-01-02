// The rules by which a company annotates its parts. The vault hands them to everyone who connects.
#include "vault_impl.hpp"

#include <nlohmann/json.hpp>

#include <cstddef>
#include <set>

namespace spark3d::services::pdm {

namespace {

constexpr const char* kAnnotationRules = "annotation-rules"; // In the table meta
constexpr std::size_t kMostSets = 100;
constexpr std::size_t kMostText = std::size_t{1024} * 1024; // Of all together

/// The names for the history, one after the other. Throws when this is not a list of rules.
std::string NamesOf(const std::vector<std::string>& rules) {
    if (rules.size() > kMostSets) {
        throw VaultError("These are too many sets of rules.");
    }
    std::size_t size = 0;
    std::set<std::string> names;
    std::string text;
    for (const auto& each : rules) {
        size += each.size();
        const auto read = nlohmann::json::parse(each, nullptr, false);
        const auto name = read.is_object() && read.contains("name") && read["name"].is_string() ? read["name"].get<std::string>() : std::string();
        if (name.empty()) {
            throw VaultError("These are no rules for annotations.");
        }
        if (!names.insert(name).second) {
            throw VaultError("There are two sets of rules with the name " + name + ".");
        }
        text += (text.empty() ? "" : ", ") + name;
    }
    if (size > kMostText) {
        throw VaultError("These rules are too large.");
    }
    return text.empty() ? "None" : text;
}

} // namespace

std::vector<std::string> Vault::AnnotationRules() const {
    const auto saved = nlohmann::json::parse(impl_->Meta(kAnnotationRules), nullptr, false);
    return saved.is_array() ? saved.get<std::vector<std::string>>() : std::vector<std::string>{};
}

void Vault::ChangeAnnotationRules(const User& by, const std::vector<std::string>& before, const std::vector<std::string>& rules) {
    Need(by, Role::Administrator);
    const auto names = NamesOf(rules);
    const auto now = AnnotationRules();
    if (now != before) {
        throw VaultError("Someone else has changed the rules of the company. Close this window and open it again to see them.");
    }
    if (now == rules) {
        return;
    }
    Transaction all(impl_->db);
    impl_->db.Run("INSERT OR REPLACE INTO meta (key, value) VALUES (?, ?)", kAnnotationRules, nlohmann::json(rules).dump());
    impl_->Log(0, by, "Changed the rules for annotations", names);
    all.Commit();
}

} // namespace spark3d::services::pdm
