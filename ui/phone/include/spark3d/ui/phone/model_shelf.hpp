#pragma once

#include "spark3d/kernel/kernel_types.hpp"

#include <QDateTime>
#include <QString>
#include <QStringList>

#include <filesystem>
#include <vector>

namespace spark3d::ui::phone {

/// A file that can be a part of an assembly, wherever the phone keeps it.
struct FoundFile {
    QString address;    // For QFile
    QString name;       // With its ending
    QStringList folders; // Below the folder that was searched, from the outside in
};

/// The models that were opened last. Android lets the app read a picked file only once and only
/// through Qt, so the shelf keeps a copy that the core can read, with the parts of assemblies.
///
/// The functions may run on another thread, but only one at a time.
class ModelShelf {
public:
    struct Entry {
        QString id;
        QString file;   // The name with its ending
        QString source; // Where it was picked
        QDateTime opened;
        std::filesystem::path path; // Of the copy
    };

    explicit ModelShelf(QString folder);

    /// From the last opened one.
    [[nodiscard]] std::vector<Entry> Entries() const;
    /// Copies a file to the front of the shelf. A copy from the same place is replaced. The oldest
    /// models leave the shelf when it is full.
    [[nodiscard]] kernel::Result<Entry> Add(const QString& source);
    /// Moves a model to the front.
    void Touch(const Entry& entry);
    void Remove(const QString& id);

    /// Puts the files that the assembly misses where it looks for them, also those that its parts
    /// need. Returns how many were copied. Never writes outside the entry.
    int AddParts(const Entry& assembly, const std::vector<FoundFile>& candidates);

    /// The documents in a folder and in the folders below it.
    [[nodiscard]] static std::vector<FoundFile> DocumentsIn(const QString& folder);

    static constexpr int kMost = 12;

private:
    [[nodiscard]] QString FolderOf(const QString& id) const;

    QString folder_;
};

} // namespace spark3d::ui::phone
