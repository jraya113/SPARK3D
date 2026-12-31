#pragma once

#include "spark3d/services/pdm/vault_types.hpp"

#include <QCoreApplication>
#include <QString>

#include <optional>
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
    static constexpr Id kArchive = -3;
    static constexpr int kIdRole = Qt::UserRole + 1;

    /// `role` is that of the user in the whole vault.
    void Set(std::vector<services::pdm::FolderInfo> folders, services::pdm::Role role);
    void Clear() { folders_.clear(); }
    [[nodiscard]] bool Has(Id folder) const { return folder == 0 || Find(folder) != nullptr; }
    [[nodiscard]] QString Path(Id folder) const;
    /// What the user may do there. In an archived folder, everyone may only look.
    [[nodiscard]] services::pdm::Role RoleIn(Id folder) const;
    /// The highest one anywhere
    [[nodiscard]] services::pdm::Role HighestRole() const;
    /// The archived folder that this one is, or is in. 0 for none.
    [[nodiscard]] Id ArchivedWith(Id folder) const;
    [[nodiscard]] bool MayArchive(Id folder) const { return folder != 0 && SetRole(folder) >= services::pdm::Role::Approver; }
    /// All folders that are not archived with their paths, by name.
    [[nodiscard]] std::vector<std::pair<Id, QString>> Choices() const;
    /// The folder where a new file most likely belongs: that of the files that it `uses`, or else that of the other `open`
    /// files when all lie together, or else `last`. All are paths in the vault. Nothing when none of them tells.
    [[nodiscard]] std::optional<Id> PlaceForNew(const std::vector<QString>& uses, const std::vector<QString>& open, const std::optional<QString>& last) const;
    /// Writes the tree again. `more` are lines below the others, and `current` is the chosen line, or nothing for none.
    void Fill(QTreeWidget& tree, const QString& vault, const std::vector<std::pair<Id, QString>>& more, const Id* current) const;

private:
    [[nodiscard]] services::pdm::Role SetRole(Id folder) const; // Also of an archived one
    [[nodiscard]] const services::pdm::FolderInfo* Find(Id folder) const;

    std::vector<services::pdm::FolderInfo> folders_;
    services::pdm::Role role_ = services::pdm::Role::Viewer;
};

} // namespace spark3d::ui::desktop
