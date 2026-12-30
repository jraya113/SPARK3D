#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <QWidget>

#include <set>
#include <string>

class QLabel;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace spark3d::ui::desktop {

/// The levels of a building with their parts, and what is known about the selected part. It changes nothing itself.
class BuildingPanel final : public QWidget {
    Q_OBJECT

public:
    explicit BuildingPanel(QWidget* parent);

    /// Null when the document has no building.
    void Show(const bim::IfcDocument* building, const std::set<std::string>& hiddenLevels);
    /// Selects a part or a level without a signal. Empty selects nothing.
    void Select(const std::string& id);
    [[nodiscard]] std::string Current() const;

signals:
    void Selected(const std::string& id);
    void EditWanted();
    void CopyWanted();
    void DeleteWanted();
    void LevelShown(const std::string& id, bool isShown);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void UpdateButtons();

    QTreeWidget* tree_ = nullptr;
    QLabel* empty_ = nullptr;
    QToolButton* edit_ = nullptr;
    QToolButton* copy_ = nullptr;
    QToolButton* remove_ = nullptr;
};

} // namespace spark3d::ui::desktop
