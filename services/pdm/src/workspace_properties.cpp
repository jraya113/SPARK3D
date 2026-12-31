#include "spark3d/services/pdm/workspace.hpp"

#include "spark3d/package/file_names.hpp"
#include "spark3d/package/property_texts.hpp"
#include "workspace_files.hpp"
#include "workspace_hold.hpp"

#include <QTemporaryDir>

#include <algorithm>
#include <map>
#include <system_error>

/// Properties of many files at once. They are in the files themselves, so SPARK3D, the parts lists and the title blocks
/// all show the same.
namespace spark3d::services::pdm {

namespace fs = std::filesystem;
using namespace files;

namespace {

constexpr const char* kNoProperties = "has no properties";

} // namespace

std::string Workspace::WhyNoProperties(const FileInfo& file) const {
    const auto kind = KindOf(file);
    const auto type = file.properties.find(kTypeProperty);
    if (kind == package::OwnFile::None || (type != file.properties.end() && type->second == kPresentationType)) {
        return kNoProperties;
    }
    if (file.deleted) {
        return "is deleted";
    }
    if (!file.checkedOutBy.empty() && !IsMine(file)) {
        return file.checkedOutBy == client_.Me().name ? "is checked out on the computer " + file.checkedOutOn : "is checked out by " + file.checkedOutBy;
    }
    return file.state == State::InWork ? std::string() : "is " + NameOf(file.state);
}

std::vector<Workspace::PropertyFile> Workspace::PropertiesIn(const std::vector<Id>& files) {
    const QTemporaryDir folder;
    if (!folder.isValid()) {
        throw VaultError("There is no place for temporary files. " + folder.errorString().toStdString());
    }
    std::vector<PropertyFile> out;
    int number = 0;
    for (const auto& file : client_.Files(files)) {
        Report(file.name, ++number, static_cast<int>(files.size()));
        PropertyFile found{file, WhyNoProperties(file), {}};
        if (found.problem != kNoProperties) {
            const fs::path here = PathOf(file.path);
            const auto state = StateOf(file);
            const bool isHere = state == LocalState::Current || (state == LocalState::Changed && IsMine(file));
            const fs::path place = isHere ? here : CopyTo({file.id, file.path, file.version, file.content, file.size}, fs::path(folder.path().toStdU16String()));
            found.texts = package::PropertyTextsOf(place);
            if (!isHere) {
                Remove(place);
            }
        }
        out.push_back(std::move(found));
    }
    return out;
}

void Workspace::WriteProperties(const FileInfo& file, const Properties& texts, Fetched& result) {
    const fs::path place = PathOf(file.path);
    const std::string before = HashOf(place);
    SetWritable(place, true);
    if (const auto problem = package::SetPropertyTexts(place, texts); !problem.empty()) {
        throw VaultError(file.path + " cannot take these properties. " + problem + ".");
    }
    if (HashOf(place) != before && std::ranges::find(result.changed, place) == result.changed.end()) {
        result.changed.push_back(place);
    }
}

Workspace::Fetched Workspace::ChangeProperties(const std::map<Id, Properties>& changes, const std::string& comment) {
    const Hold hold(*this);
    std::vector<Id> all;
    for (const auto& change : changes) {
        all.push_back(change.first);
    }
    std::vector<Id> free;
    const auto files = client_.Files(all);
    for (const auto& file : files) {
        if (const auto problem = WhyNoProperties(file); !problem.empty()) {
            throw VaultError(file.path + " " + problem + ".");
        }
        if (protected_.contains(PathOf(file.path))) {
            throw VaultError(file.path + " is open with changes that are not saved. Save it first.");
        }
        if (!IsMine(file)) {
            if (StateOf(file) == LocalState::Unlocked) { // Would go into the vault unseen
                throw VaultError(file.path + " was changed on this computer without a check-out. Check it in, or get the latest version first.");
            }
            free.push_back(file.id);
        }
    }
    Fetched result = free.empty() ? Fetched() : CheckOut(free);
    try {
        for (const auto& file : files) {
            if (!IsMine(file)) {
                WriteProperties(file, changes.at(file.id), result);
            }
        }
        if (!free.empty()) {
            static_cast<void>(CheckIn(free, comment, false));
        }
    } catch (const VaultError&) {
        client_.Resume(); // Also after Cancel, nothing stays reserved.
        static_cast<void>(UndoCheckOut(free));
        throw;
    }
    for (const auto& file : files) {
        if (IsMine(file)) {
            WriteProperties(file, changes.at(file.id), result); // Goes into the vault with the user's other changes.
        }
    }
    return result;
}

} // namespace spark3d::services::pdm
