#include "workspace_numbers.hpp"

#include "content_hash.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/part_numbers.hpp"
#include "spark3d/services/pdm/workspace.hpp"
#include "workspace_files.hpp"

#include <QString>

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <system_error>

namespace spark3d::services::pdm {

namespace fs = std::filesystem;
using Numbers = std::map<std::string, std::string>; // By place in the file. Empty where one is missing

namespace {

struct Wanted {
    const FileToNumber* file = nullptr;
    Numbers now;
    Numbers patterns; // Empty where the vault gives no number
};

/// The patterns of the vault, and which one a file gets.
class Patterns {
public:
    explicit Patterns(VaultClient& client) : settings_(SettingsOf(client)) {
        if (std::ranges::any_of(settings_.numberRules, [](const NumberRule& rule) { return rule.folder != 0; })) {
            folders_ = client.Folders();
        }
    }
    [[nodiscard]] bool Any() const { return !settings_.numbers.pattern.empty() || !settings_.numberRules.empty(); }
    [[nodiscard]] const std::string& Usual() const { return settings_.numbers.pattern; }
    /// `path` is the place of the file in the vault.
    [[nodiscard]] const std::string& For(const std::string& path, const std::string& type) const {
        for (const auto& rule : settings_.numberRules) {
            if ((rule.type.empty() || rule.type == type) && IsIn(path, rule.folder)) {
                return rule.numbers.pattern;
            }
        }
        return settings_.numbers.pattern;
    }
    /// Whether the vault could have given this number.
    [[nodiscard]] bool Fits(const std::string& number) const {
        return FitsPattern(settings_.numbers.pattern, number) ||
               std::ranges::any_of(settings_.numberRules, [&number](const NumberRule& rule) { return FitsPattern(rule.numbers.pattern, number); });
    }

private:
    /// An older server does not know the question.
    static VaultSettings SettingsOf(VaultClient& client) {
        try {
            return client.Settings();
        } catch (const VaultError& problem) {
            if (problem.What() != VaultError::Kind::Refused) {
                throw;
            }
            return {};
        }
    }
    [[nodiscard]] bool IsIn(const std::string& path, Id folder) const {
        std::string place;
        for (Id now = folder; now != 0;) {
            const auto found = std::ranges::find(folders_, now, &FolderInfo::id);
            if (found == folders_.end()) {
                return false; // Deleted
            }
            place = found->name + "/" + place;
            now = found->parent;
        }
        return KeyOfPath(path).starts_with(KeyOfPath(place));
    }
    static std::string KeyOfPath(const std::string& path) { return QString::fromStdString(path).toLower().toStdString(); }

    VaultSettings settings_;
    std::vector<FolderInfo> folders_;
};

bool IsModel(const CommitItem& item) {
    const auto type = item.properties.find(kTypeProperty);
    return type != item.properties.end() && (type->second == kPartType || type->second == kAssemblyType);
}

Numbers NumbersOf(const FileToNumber& file) {
    auto numbers = package::PartNumbersIn(file.path);
    if (numbers.empty() && IsModel(*file.item)) { // From before there were packages
        const auto own = file.item->properties.find(kNumberProperty);
        numbers.emplace("", own == file.item->properties.end() ? std::string() : own->second);
    }
    return numbers;
}

/// Forgets the numbers of new files that another file has already, because the file is a copy of that one.
void ForgetCopied(VaultClient& client, const Patterns& patterns, std::vector<Wanted>& files) {
    std::vector<std::string> asked;
    for (const auto& [file, now, wanted] : files) {
        for (const auto& [inside, number] : now) {
            if (file->item->file == 0 && patterns.Fits(number)) {
                asked.push_back(number);
            }
        }
    }
    if (asked.empty()) {
        return;
    }
    const auto used = client.UsedNumbers(asked);
    std::set<std::string> taken(used.begin(), used.end());
    for (auto& [file, now, wanted] : files) {
        for (auto& [inside, number] : now) {
            if (file->item->file == 0 && patterns.Fits(number) && !taken.insert(number).second) {
                number.clear();
            }
        }
    }
}

/// The numbers that these files lack, for each file.
std::vector<Numbers> NewNumbers(VaultClient& client, const std::string& usual, const std::vector<Wanted>& files) {
    std::map<std::string, std::vector<std::string>> given; // By pattern, the last one first
    std::map<std::string, int> missing;
    std::vector<Numbers> added;
    for (const auto& [file, now, patterns] : files) {
        Numbers mine;
        for (const auto& [inside, number] : now) {
            const auto& pattern = patterns.at(inside);
            if (number.empty() && !pattern.empty()) {
                mine[inside] = inside.empty() ? file->known : std::string();
                missing[pattern] += mine[inside].empty() ? 1 : 0;
            }
        }
        added.push_back(std::move(mine));
    }
    for (const auto& [pattern, count] : missing) {
        if (count == 0) {
            continue;
        }
        auto numbers = client.TakeNumbers(count, pattern == usual ? std::string() : pattern);
        if (static_cast<int>(numbers.size()) != count) {
            throw VaultError("The answer of the server cannot be read. Spark Designer and the server may have different versions.");
        }
        std::ranges::reverse(numbers);
        given[pattern] = std::move(numbers);
    }
    for (std::size_t i = 0; i < files.size(); ++i) {
        for (auto& [inside, number] : added[i]) {
            if (number.empty()) {
                auto& rest = given.at(files[i].patterns.at(inside));
                number = std::move(rest.back());
                rest.pop_back();
            }
        }
    }
    return added;
}

/// Writes the numbers that are new. False when the file stays as it is.
bool Write(const FileToNumber& file, const Numbers& added) {
    if (!file.mayWrite) {
        return false;
    }
    files::SetWritable(file.path, true);
    if (!package::SetPartNumbers(file.path, added).empty()) {
        return false; // The vault still knows the number.
    }
    file.item->properties = ReadFacts(file.path).properties;
    file.item->content = files::HashOf(file.path);
    return true;
}

} // namespace

std::vector<fs::path> GiveNumbers(VaultClient& client, const std::vector<FileToNumber>& files) {
    std::vector<Wanted> wanted;
    for (const auto& file : files) {
        if (package::OwnFileAt(file.path) != package::OwnFile::None) {
            wanted.push_back({&file, {}, {}});
        }
    }
    if (wanted.empty()) {
        return {};
    }
    const Patterns patterns(client);
    if (!patterns.Any()) {
        return {};
    }
    for (auto& [file, now, chosen] : wanted) {
        now = NumbersOf(*file);
        for (const auto& [inside, number] : now) {
            const auto type = inside.empty() ? file->item->properties.find(kTypeProperty) : file->item->properties.end();
            chosen[inside] = patterns.For(file->item->path, type == file->item->properties.end() ? kPartType : type->second);
        }
    }
    ForgetCopied(client, patterns, wanted);
    const auto added = NewNumbers(client, patterns.Usual(), wanted);
    std::vector<fs::path> written;
    for (std::size_t i = 0; i < wanted.size(); ++i) {
        if (added[i].empty()) {
            continue;
        }
        const FileToNumber& file = *wanted[i].file;
        if (Write(file, added[i])) {
            written.push_back(file.path);
        } else if (const auto own = added[i].find(""); own != added[i].end()) {
            file.item->properties[kNumberProperty] = own->second;
        }
    }
    return written;
}

bool IsSameWithoutNumbers(const fs::path& outside, const fs::path& inside, const fs::path& temporary) {
    auto numbers = package::PartNumbersIn(inside);
    const auto now = package::PartNumbersIn(outside);
    std::erase_if(numbers, [&now](const auto& number) {
        const auto same = now.find(number.first);
        return number.second.empty() || same == now.end() || !same->second.empty();
    });
    std::error_code failed;
    if (numbers.empty() || !fs::copy_file(outside, temporary, fs::copy_options::overwrite_existing, failed)) {
        return false;
    }
    files::SetWritable(temporary, true);
    const bool isSame = package::SetPartNumbers(temporary, numbers).empty() && TryHashOf(temporary) == TryHashOf(inside);
    files::Remove(temporary);
    return isSame;
}

} // namespace spark3d::services::pdm
