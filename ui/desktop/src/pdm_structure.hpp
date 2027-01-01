#pragma once

#include "pdm_dialogs.hpp"

#include <vector>

class QComboBox;
class QPushButton;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace spark3d::ui::desktop {

/// How many of a part there are. A question mark when nobody has counted them yet.
[[nodiscard]] QString QuantityText(std::int64_t quantity);
/// Which version of a part an assembly takes.
[[nodiscard]] QString FollowText(const services::pdm::Link& link);

/// What a standard part is called, by its key in the library.
[[nodiscard]] QString StandardPartName(const std::string& key);

/// All parts of an assembly at all levels, or everything that a file ends up in.
class PdmStructureDialog final : public PdmDialog {
public:
    enum class Kind { Parts, WhereUsed };
    /// With `mayStore`, the parts of files from older versions of SPARK3D are counted, and the vault keeps the result.
    PdmStructureDialog(PdmSession& session, const services::pdm::FileInfo& file, Kind kind, bool mayStore, QWidget* parent);

private:
    [[nodiscard]] QTreeWidget* AddList(const char* name, const QString& title, bool levels);
    void Load(services::pdm::Id file, bool mayStore);
    void Show(const services::pdm::Structure& structure);
    void ShowList();
    [[nodiscard]] QTreeWidgetItem* LineFor(int item, std::int64_t quantity) const;
    /// Adds what is one level below a line. An assembly that is used in many places would fill the memory otherwise.
    void Open(QTreeWidgetItem* line);
    void Export();
    void ShowWholeColumns(); // All but the name and the folder

    PdmSession& session_;
    Kind kind_;
    QString name_;
    services::pdm::Structure structure_;
    std::vector<std::vector<int>> below_; // The links to what a line opens to, by item
    QTabWidget* tabs_ = nullptr;
    QTreeWidget* levels_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QPushButton* export_ = nullptr;
    QLabel* state_ = nullptr;
};

/// Which version of each part an assembly in work takes.
class PdmPartVersionsDialog final : public PdmDialog {
public:
    struct Change {
        services::pdm::Id part = 0;
        services::pdm::Follow follow = services::pdm::Follow::Latest;
        int version = 0;
    };
    PdmPartVersionsDialog(const services::pdm::FileDetails& assembly, QWidget* parent);
    [[nodiscard]] std::vector<Change> Changes() const;

private:
    std::vector<services::pdm::Link> parts_;
    std::vector<QComboBox*> choices_; // One for each part
};

} // namespace spark3d::ui::desktop
