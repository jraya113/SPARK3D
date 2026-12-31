#include "building_vault.hpp"

#include "spark3d/bim/shared_building.hpp"

#include <QTemporaryDir>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <filesystem>
#include <thread>
#include <utility>

namespace spark3d::ui::desktop::building_vault {

namespace {

namespace fs = std::filesystem;
using services::pdm::FileInfo;
using services::pdm::LocalState;
using services::pdm::VaultError;

constexpr std::string_view kEnding = ".ifc";

class TemporaryFolder {
public:
    TemporaryFolder() {
        if (!folder_.isValid()) {
            throw VaultError("There is no room for temporary files on this computer.");
        }
    }
    [[nodiscard]] fs::path Path() const { return folder_.path().toStdU16String(); }

private:
    QTemporaryDir folder_;
};

void Write(const fs::path& path, const bim::IfcDocument& building) {
    const auto written = bim::WithoutTeam(building, false).ExportIfc4(path);
    if (!written) {
        throw VaultError(written.error);
    }
}

FileInfo InfoOf(PdmSession::Access& access, Id file) {
    const auto found = access.client->Files({file});
    if (found.empty() || found.front().deleted) {
        throw VaultError("The shared building is no longer in the vault.");
    }
    return found.front();
}

bim::IfcDocument Read(PdmSession::Access& access, Id file, int version) {
    const auto items = access.client->FetchList({file}, version);
    const auto item = std::find_if(items.begin(), items.end(), [&](const auto& each) { return each.file == file; });
    if (item == items.end()) {
        throw VaultError("The vault no longer has version " + std::to_string(version) + " of the shared building.");
    }
    const TemporaryFolder folder;
    auto read = bim::IfcDocument::ImportIfc4(access.files->CopyTo(*item, folder.Path()));
    if (!read) {
        throw VaultError(item->path + " could not be read: " + read.error);
    }
    return std::move(read.value);
}

/// Someone else has the file only for a moment while their changes are stored.
void WaitUntilFree(PdmSession::Access& access, Id file) {
    constexpr int kTries = 10;
    for (int i = 0; i < kTries && !access.stopped; ++i) {
        const auto by = InfoOf(access, file).checkedOutBy;
        if (by.empty() || by == access.client->Me().name) {
            return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(300));
    }
}

} // namespace

std::vector<FileInfo> List(PdmSession::Access& access) {
    auto files = access.client->Search(std::string(kEnding));
    std::erase_if(files, [](const auto& file) {
        std::string name = file.name;
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char letter) { return static_cast<char>(std::tolower(letter)); });
        return file.deleted || !name.ends_with(kEnding);
    });
    return files;
}

FileInfo Add(PdmSession::Access& access, const std::string& name, const bim::IfcDocument& building) {
    const std::string file = name + std::string(kEnding);
    if (const auto problem = services::pdm::NameProblem(file)) {
        throw VaultError(*problem);
    }
    const TemporaryFolder folder;
    const fs::path source = folder.Path() / fs::path(std::u8string(file.begin(), file.end()));
    Write(source, building);
    access.files->Add(access.files->PlanAdd({source}, {}), "Shared this building", false);
    const auto added = access.client->FilesAt({file});
    if (added.empty()) {
        throw VaultError("The vault did not take " + file + ".");
    }
    return added.front();
}

Newest Fetch(PdmSession::Access& access, Id file, int base) {
    Newest out;
    out.version = InfoOf(access, file).version;
    out.theirs = Read(access, file, out.version);
    out.base = base == 0 || base == out.version ? out.theirs : Read(access, file, base);
    return out;
}

int Store(PdmSession::Access& access, Id file, int newest, const bim::IfcDocument& building, const std::string& comment) {
    WaitUntilFree(access, file);
    if (access.files->StateOf(InfoOf(access, file)) == LocalState::Changed) {
        throw VaultError("The file of the shared building is checked out here and was changed. Check it in first.");
    }
    static_cast<void>(access.files->CheckOut({file}));
    try {
        const auto info = InfoOf(access, file);
        if (info.version != newest) {
            static_cast<void>(access.files->UndoCheckOut({file}));
            return 0;
        }
        Write(access.files->PathOf(info.path), building);
        static_cast<void>(access.files->CheckIn({file}, comment, false));
    } catch (const VaultError&) {
        access.client->Resume(); // Also after Cancel, so that the others can go on.
        try {
            static_cast<void>(access.files->UndoCheckOut({file}));
        } catch (const VaultError&) {
            // What went wrong first says more.
        }
        throw;
    }
    return InfoOf(access, file).version;
}

} // namespace spark3d::ui::desktop::building_vault
