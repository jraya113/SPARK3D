#pragma once

#include "spark3d/document/length_unit.hpp"
#include "spark3d/machining/job.hpp"

#include <QWidget>

#include <functional>
#include <string>

class QLabel;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace spark3d::ui::desktop {

/// A row of the CAM panel
struct MachiningRow {
    enum class Kind { None, Setup, Machine, Tools, Operation, Cutting };
    Kind kind = Kind::None;
    bool isFlat = false;
    int setup = -1;     // In its list of the plan
    int operation = -1;

    friend bool operator==(const MachiningRow&, const MachiningRow&) = default;
};

/// The list of the setups of a document, with their machine, tools and operations. It changes nothing itself.
class MachiningPanel final : public QWidget {
    Q_OBJECT

public:
    explicit MachiningPanel(QWidget* parent);

    void Show(const machining::MachiningPlan& plan, document::LengthUnit unit, const std::function<QString(const std::string&)>& nameOf);
    /// What is selected, or else the last setup.
    [[nodiscard]] MachiningRow Current() const;
    void Select(const MachiningRow& row);

signals:
    void EditWanted(const MachiningRow& row);
    void DeleteWanted(const MachiningRow& row);
    void CopyWanted(const MachiningRow& row);
    void MoveWanted(const MachiningRow& row, int by);
    void ActiveChanged(const MachiningRow& row, bool isActive);

private:
    [[nodiscard]] static MachiningRow RowOf(const QTreeWidgetItem* item);
    QTreeWidgetItem* AddRow(QTreeWidgetItem* parent, const QString& text, const MachiningRow& row);
    void AddMill(const machining::MillSetup& setup, int index, document::LengthUnit unit, const std::function<QString(const std::string&)>& nameOf);
    void AddFlat(const machining::FlatSetup& setup, int index, document::LengthUnit unit);
    void UpdateButtons();

    QTreeWidget* tree_ = nullptr;
    QLabel* empty_ = nullptr;
    QToolButton* edit_ = nullptr;
    QToolButton* copy_ = nullptr;
    QToolButton* up_ = nullptr;
    QToolButton* down_ = nullptr;
    QToolButton* remove_ = nullptr;
};

} // namespace spark3d::ui::desktop
