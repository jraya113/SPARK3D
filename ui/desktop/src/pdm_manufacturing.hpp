#pragma once

#include "pdm_list_dialog.hpp"
#include "spark3d/services/pdm/items.hpp"

#include <QSet>

#include <functional>
#include <optional>
#include <string>
#include <vector>

class QComboBox;
class QHBoxLayout;
class QLineEdit;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;

namespace spark3d::ui::desktop {

/// Asks for a part that goes into the list although the design does not have it, or only for a quantity.
class PdmListPartDialog final : public PdmDialog {
public:
    /// `known` are the items to choose from. With a `part`, only its quantity is asked for.
    PdmListPartDialog(const QString& assembly, const std::vector<services::pdm::Item>& known, const QString& part, double quantity, QWidget* parent);
    [[nodiscard]] std::string Number() const;
    [[nodiscard]] double Quantity() const;

private:
    [[nodiscard]] QString Problem() const override;

    QComboBox* number_ = nullptr; // Nothing when only the quantity is asked for
    QLineEdit* quantity_ = nullptr;
};

/// The parts of an assembly as the workshop makes and buys them, with suppliers and costs.
class PdmManufacturingDialog final : public PdmListDialog {
    Q_OBJECT

public:
    PdmManufacturingDialog(PdmSession& session, const services::pdm::FileInfo& assembly, bool mayEdit, QWidget* parent);

private:
    using List = services::pdm::ManufacturingList;
    struct Contents {
        List list;
        std::vector<services::pdm::ManufacturingItem> totals;
        std::vector<services::pdm::Item> known; // All items of the vault
    };
    /// The line that the user chose, and the assembly that it is in.
    struct Place {
        int item = 0;
        int parent = -1; // Nothing for the assembly itself
        services::pdm::ManufacturingLink::Kind kind = services::pdm::ManufacturingLink::Kind::AsDesigned;
        double quantity = 1.0;
    };
    [[nodiscard]] QTreeWidget* AddTree(const char* name, const QString& title);
    void AddButtons();
    void Read(std::function<void(PdmSession::Access&)> first, const QString& done);
    void Show(const Contents& contents);
    void ShowCosts();
    [[nodiscard]] QTreeWidgetItem* LineFor(const services::pdm::ManufacturingItem& item, double quantity, double total) const;
    [[nodiscard]] QTreeWidgetItem* LineFor(int link) const;
    void Open(QTreeWidgetItem* line);
    void OpenAgain(QTreeWidgetItem* line, const QSet<QString>& open);
    void FitTrees();

    [[nodiscard]] std::optional<Place> Selected() const; // Under Levels
    [[nodiscard]] const services::pdm::ManufacturingItem& At(int item) const { return contents_.list.items[static_cast<std::size_t>(item)]; }
    [[nodiscard]] std::vector<services::pdm::Item> ChosenItems() const;
    /// Whether the selected line is one that the list can treat in another way than the design.
    [[nodiscard]] bool CanChange() const;
    [[nodiscard]] int Target() const; // The assembly that gets another part, or -1
    void EditItems();
    void AddPart();
    void SetQuantity();
    /// Puts this in the place of what the list says about the part. Without a kind, it is as in the design again.
    void Change(int parent, const std::string& part, std::optional<services::pdm::ListChange::Kind> kind, double quantity);
    void Export();
    [[nodiscard]] QList<QStringList> LevelRows() const;

    services::pdm::FileInfo assembly_;
    bool mayEdit_;
    Contents contents_;
    std::vector<std::vector<int>> below_; // The links of each item
    QTabWidget* tabs_ = nullptr;
    QTreeWidget* levels_ = nullptr;
    QTreeWidget* totals_ = nullptr;
    QLabel* costs_ = nullptr;
};

} // namespace spark3d::ui::desktop
