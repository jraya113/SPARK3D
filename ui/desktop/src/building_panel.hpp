#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <QWidget>

#include <set>
#include <string>
#include <unordered_map>
#include <vector>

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
    /// Selects parts or a level without a signal.
    void Select(const std::vector<std::string>& ids);
    [[nodiscard]] std::vector<std::string> Current() const;

signals:
    void Selected(const std::vector<std::string>& ids);
    void EditWanted();
    void CopyWanted();
    void DeleteWanted();
    void LevelShown(const std::string& id, bool isShown);

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    /// The row of a part, and what it was made from
    struct Row {
        QTreeWidgetItem* item = nullptr;
        int row = 0; // Of its level
        std::string name;
    };
    /// Bars, plates, bolts and bends stand under the part that they belong to.
    struct Detail {
        std::string host;
        std::string id;
        std::string name;
        std::string level; // Of the host
        bool operator==(const Detail&) const = default;
    };
    [[nodiscard]] static std::vector<Detail> DetailsOf(const bim::IfcDocument& building);
    void DropDetails();
    void ShowDetails(std::vector<Detail> details);
    void ShowLevels(const bim::IfcDocument& building);
    [[nodiscard]] QTreeWidgetItem* ItemOf(const std::string& id) const;
    void UpdateButtons();

    std::vector<bim::IfcLevel> levels_;
    std::unordered_map<std::string, Row> parts_;
    std::vector<Detail> details_;

    QTreeWidget* tree_ = nullptr;
    QLabel* empty_ = nullptr;
    QToolButton* edit_ = nullptr;
    QToolButton* copy_ = nullptr;
    QToolButton* remove_ = nullptr;
};

} // namespace spark3d::ui::desktop
