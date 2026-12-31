#pragma once

#include "spark3d/services/pdm/vault_types.hpp"

#include <QCoreApplication>
#include <QString>

#include <string>
#include <utility>
#include <vector>

class QTreeWidget;

namespace spark3d::ui::desktop {

/// The folders of the vault, as the page last read them, and the tree that shows them.
class PdmFolders {
    Q_DECLARE_TR_FUNCTIONS(PdmPage)

public:
    using Id = services::pdm::Id;
    /// Lines of the tree that are no folders, and where a line keeps its number.
    static constexpr Id kCheckedOut = -1;
    static constexpr Id kDeleted = -2;
    static constexpr int kIdRole = Qt::UserRole + 1;

    void Set(std::vector<services::pdm::FolderInfo> folders) { folders_ = std::move(folders); }
    void Clear() { folders_.clear(); }
    [[nodiscard]] bool Has(Id folder) const { return folder == 0 || Find(folder) != nullptr; }
    [[nodiscard]] QString Path(Id folder) const;
    /// All folders with their paths, by name.
    [[nodiscard]] std::vector<std::pair<Id, QString>> Choices() const;
    /// Writes the tree again. `more` are lines below the others, and `current` is the chosen line, or nothing for none.
    void Fill(QTreeWidget& tree, const QString& vault, const std::vector<std::pair<Id, QString>>& more, const Id* current) const;

private:
    [[nodiscard]] const services::pdm::FolderInfo* Find(Id folder) const;

    std::vector<services::pdm::FolderInfo> folders_;
};

} // namespace spark3d::ui::desktop
