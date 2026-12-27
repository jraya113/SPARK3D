// Finds the right contents for what is damaged or missing in the vault.
#include "content_hash.hpp"
#include "spark3d/services/pdm/workspace.hpp"

#include <QCryptographicHash>
#include <QFile>

namespace spark3d::services::pdm {

namespace fs = std::filesystem;

std::optional<std::string> TryHashOf(const fs::path& path) {
    QFile file(QString::fromStdU16String(path.u16string()));
    QCryptographicHash sum(QCryptographicHash::Sha256);
    if (!file.open(QIODevice::ReadOnly) || !sum.addData(&file)) {
        return std::nullopt;
    }
    return sum.result().toHex().toStdString();
}

int Workspace::Repair(const std::vector<StorageProblem>& problems, const fs::path& backup) {
    std::map<std::string, fs::path> found;
    for (const auto& problem : problems) {
        std::vector<fs::path> places{root_ / fs::path(std::u8string(problem.path.begin(), problem.path.end()))};
        if (!backup.empty() && problem.content.size() > 2) {
            places.push_back(backup / "contents" / problem.content.substr(0, 2) / problem.content);
        }
        for (const auto& place : places) {
            if (TryHashOf(place) == problem.content) {
                found[problem.content] = place;
                break;
            }
        }
    }
    if (!found.empty()) {
        client_.Repair(found);
    }
    return static_cast<int>(found.size());
}

} // namespace spark3d::services::pdm
