#include "workspace_numbers.hpp"

#include "content_hash.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/part_numbers.hpp"
#include "spark3d/services/pdm/workspace.hpp"
#include "workspace_files.hpp"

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
};

/// The pattern of the vault, or nothing. An older server does not know the question.
std::string PatternOf(VaultClient& client) {
    try {
        return client.Settings().numbers.pattern;
    } catch (const VaultError& problem) {
        if (problem.What() != VaultError::Kind::Refused) {
            throw;
        }
        return {};
    }
}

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
void ForgetCopied(VaultClient& client, const std::string& pattern, std::vector<Wanted>& files) {
    std::vector<std::string> asked;
    for (const auto& [file, now] : files) {
        for (const auto& [inside, number] : now) {
            if (file->item->file == 0 && FitsPattern(pattern, number)) {
                asked.push_back(number);
            }
        }
    }
    if (asked.empty()) {
        return;
    }
    const auto used = client.UsedNumbers(asked);
    std::set<std::string> taken(used.begin(), used.end());
    for (auto& [file, now] : files) {
        for (auto& [inside, number] : now) {
            if (file->item->file == 0 && FitsPattern(pattern, number) && !taken.insert(number).second) {
                number.clear();
            }
        }
    }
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
            wanted.push_back({&file, {}});
        }
    }
    const std::string pattern = wanted.empty() ? std::string() : PatternOf(client);
    if (pattern.empty()) {
        return {};
    }
    for (auto& [file, now] : wanted) {
        now = NumbersOf(*file);
    }
    ForgetCopied(client, pattern, wanted);
    int missing = 0;
    std::vector<Numbers> added;
    for (const auto& [file, now] : wanted) {
        Numbers mine;
        for (const auto& [inside, number] : now) {
            if (number.empty()) {
                mine[inside] = inside.empty() ? file->known : std::string();
                missing += mine[inside].empty() ? 1 : 0;
            }
        }
        added.push_back(std::move(mine));
    }
    auto numbers = missing == 0 ? std::vector<std::string>() : client.TakeNumbers(missing);
    if (static_cast<int>(numbers.size()) != missing) {
        throw VaultError("The answer of the server cannot be read. SPARK3D and the server may have different versions.");
    }
    std::vector<fs::path> written;
    auto next = numbers.begin();
    for (std::size_t i = 0; i < wanted.size(); ++i) {
        for (auto& [inside, number] : added[i]) {
            if (number.empty()) {
                number = std::move(*next++);
            }
        }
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
