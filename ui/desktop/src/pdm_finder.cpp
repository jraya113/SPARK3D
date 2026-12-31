#include "pdm_finder.hpp"

#include "pdm_page.hpp"
#include "pdm_search.hpp"
#ifdef SPARK3D_HAS_SHAPE_FILES
#include "pdm_same_shape.hpp"
#endif

#include <QDateTime>

#include <algorithm>
#include <memory>

namespace spark3d::ui::desktop {

using namespace services::pdm;

bool PdmFinder::Ask(QWidget* parent) {
    const auto all = std::make_shared<std::vector<FileInfo>>();
    if (page_.Wait(tr("Reading the vault"), [all](PdmSession::Access& access) { *all = access.client->Search({}); })) {
        return false;
    }
    PdmSearchDialog dialog(page_.VaultId(), std::move(*all), last_, parent);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    Use(dialog.Search());
    return true;
}

bool PdmFinder::AskSameShape(std::optional<FileInfo> wanted, QWidget* parent) {
#ifdef SPARK3D_HAS_SHAPE_FILES
    PdmSameShapeDialog dialog(page_, std::move(wanted), parent);
    if (dialog.exec() != QDialog::Accepted) {
        return false;
    }
    title_ = tr("Same Shape");
    question_ = [files = dialog.Found()](VaultClient& client) {
        auto found = client.Files(files);
        std::erase_if(found, [](const FileInfo& file) { return file.deleted; });
        return found;
    };
    return true;
#else
    static_cast<void>(wanted);
    static_cast<void>(parent);
    return false;
#endif
}

void PdmFinder::Use(FileSearch search) {
    last_ = std::move(search);
    title_ = last_.name.empty() ? tr("Found Files") : QString();
    question_ = [search = last_](VaultClient& client) {
        auto found = client.Search(search.text);
        std::erase_if(found, [&, now = QDateTime::currentSecsSinceEpoch()](const FileInfo& file) { return !Matches(search, file, now); });
        return found;
    };
}

std::vector<std::pair<PdmFinder::Id, QString>> PdmFinder::Lines() const {
    std::vector<std::pair<Id, QString>> lines;
    if (!title_.isEmpty()) {
        lines.emplace_back(kFound, title_);
    }
    Id line = kFound;
    for (const auto& search : SavedSearches(page_.VaultId())) {
        lines.emplace_back(--line, QString::fromStdString(search.name));
    }
    return lines;
}

PdmFinder::Id PdmFinder::Line() const {
    if (!title_.isEmpty()) {
        return kFound;
    }
    const auto saved = SavedSearches(page_.VaultId());
    const auto place = std::ranges::find(saved, last_.name, &FileSearch::name);
    return place == saved.end() ? kFound : kFound - 1 - (place - saved.begin());
}

void PdmFinder::Choose(Id line) {
    const auto saved = SavedSearches(page_.VaultId());
    if (const auto place = static_cast<std::size_t>(kFound - 1 - line); line < kFound && place < saved.size()) {
        Use(saved[place]);
    }
}

void PdmFinder::Clear() {
    last_ = {};
    question_ = nullptr;
    title_.clear();
}

} // namespace spark3d::ui::desktop
