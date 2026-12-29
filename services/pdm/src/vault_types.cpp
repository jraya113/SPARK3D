#include "spark3d/services/pdm/vault_types.hpp"

#include "spark3d/services/pdm/change_orders.hpp"

#include "spark3d/services/pdm/vault.hpp"

#include <QString>

#include <algorithm>
#include <array>
#include <string_view>

namespace spark3d::services::pdm {

package::OwnFile KindOf(const FileInfo& file) {
    using package::OwnFile;
    const auto byName = package::OwnFileOf(file.name);
    if (byName == OwnFile::None) {
        return byName;
    }
    if (const auto type = file.properties.find(kTypeProperty); type != file.properties.end()) {
        return type->second == kAssemblyType       ? OwnFile::Assembly
               : type->second == kDrawingType      ? OwnFile::Drawing
               : type->second == kPresentationType ? OwnFile::Presentation
                                                   : OwnFile::Part;
    }
    // The vault knows whether an old model uses others.
    return !package::IsModel(byName) ? byName : byName == OwnFile::Assembly || file.usesModels ? OwnFile::Assembly : OwnFile::Part;
}

std::string NameOf(Role role) {
    switch (role) {
    case Role::Viewer: return "Viewer";
    case Role::Editor: return "Editor";
    case Role::Approver: return "Approver";
    case Role::Administrator: return "Administrator";
    }
    return {};
}

std::string NameOf(State state) {
    switch (state) {
    case State::InWork: return "In Work";
    case State::InReview: return "In Review";
    case State::Released: return "Released";
    case State::Obsolete: return "Obsolete";
    }
    return {};
}

std::string NameOf(OrderState state) {
    switch (state) {
    case OrderState::Draft: return "Draft";
    case OrderState::InReview: return "In Review";
    case OrderState::Approved: return "Approved";
    case OrderState::Released: return "Released";
    case OrderState::Obsolete: return "Obsolete";
    case OrderState::Cancelled: return "Cancelled";
    }
    return {};
}

std::optional<std::string> NameProblem(const std::string& name) {
    if (name.empty()) {
        return "Enter a name.";
    }
    if (name.size() > 200) {
        return "The name is too long.";
    }
    const bool badCharacter = std::any_of(name.begin(), name.end(), [](char c) {
        return static_cast<unsigned char>(c) < 0x20 || c == 0x7f || std::string_view("/\\:*?\"<>|").find(c) != std::string_view::npos;
    });
    if (badCharacter || !QString::fromStdString(name).isValidUtf16() || QString::fromStdString(name).toStdString() != name) {
        return "The name " + name + " has characters that file names cannot have, such as / \\ : * ? \" < > |.";
    }
    if (name.back() == '.' || name.back() == ' ' || name.front() == ' ') {
        return "The name " + name + " must not start with a space, or end with a space or a dot.";
    }
    // Windows keeps these for devices, whatever extension follows.
    const QString stem = QString::fromStdString(name).section(QLatin1Char('.'), 0, 0).trimmed().toUpper();
    static const std::array<const char*, 4> kDevices{"CON", "PRN", "AUX", "NUL"};
    const bool numbered = stem.size() == 4 && (stem.startsWith(QLatin1String("COM")) || stem.startsWith(QLatin1String("LPT"))) && stem[3].isDigit();
    if (numbered || std::any_of(kDevices.begin(), kDevices.end(), [&](const char* device) { return stem == QLatin1String(device); })) {
        return "Windows does not allow the name " + name + ".";
    }
    return std::nullopt;
}

std::vector<std::string> PathParts(const std::string& path) {
    std::vector<std::string> parts;
    std::size_t start = 0;
    while (start <= path.size()) {
        const std::size_t end = std::min(path.find('/', start), path.size());
        parts.push_back(path.substr(start, end - start));
        if (const auto problem = NameProblem(parts.back())) {
            throw VaultError(*problem);
        }
        start = end + 1;
    }
    if (parts.size() > 30) {
        throw VaultError("There are too many folders inside each other.");
    }
    return parts;
}

// Here, because the devices that only connect to a server do not have the rest of the vault.
bool Vault::MayMove(State from, State to, Role role) {
    if (from == State::InWork && to == State::InReview) {
        return role >= Role::Editor;
    }
    if (from == State::InReview && to == State::InWork) {
        return role >= Role::Editor;
    }
    const bool approves = (from == State::InWork || from == State::InReview) && to == State::Released;
    const bool retires = (from == State::Released && to == State::Obsolete) || (from == State::Obsolete && to == State::Released);
    return (approves || retires) && role >= Role::Approver;
}

std::string NextRevision(const std::string& revision) {
    static constexpr std::string_view kLetters = "ABCDEFGHJKLMNPRTUVWY";
    std::string next = revision;
    for (std::size_t i = next.size(); i-- > 0;) {
        const auto at = kLetters.find(next[i]);
        if (at != std::string_view::npos && at + 1 < kLetters.size()) {
            next[i] = kLetters[at + 1];
            return next;
        }
        next[i] = kLetters.front();
    }
    return std::string(1, kLetters.front()) + next;
}

} // namespace spark3d::services::pdm
