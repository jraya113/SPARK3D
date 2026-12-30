#pragma once

#include "spark3d/simulation/study.hpp"

#include <QObject>
#include <QPoint>
#include <QString>

#include <functional>
#include <map>
#include <optional>
#include <utility>

class QTabBar;
class QTreeWidgetItem;

namespace spark3d::ui::desktop {

class Simulation;

/// The rows of the studies in the model browser, and what clicks on them do.
class SimulationBrowser final : public QObject {
public:
    /// Belongs to the simulation and must not live longer.
    explicit SimulationBrowser(Simulation& simulation);

    using AddRow = std::function<QTreeWidgetItem*(QTreeWidgetItem* parent, const QString& text, const QString& icon)>;
    void AddTo(QTreeWidgetItem* root, const AddRow& add);
    /// Runs what a double-click on a row does. False for rows of others.
    bool Open(const QTreeWidgetItem* item);
    bool ShowMenu(const QTreeWidgetItem* item, const QPoint& at);
    bool Delete(const QTreeWidgetItem* item);

    /// The browser has a page for the studies alone. It opens with the Simulate tab.
    void OnTab(bool open);
    /// Also shows the tabs of the pages while there is something to choose.
    [[nodiscard]] bool IsPageOpen();

private:
    using Study = simulation::Study;

    /// Nothing for items that cannot be suppressed.
    [[nodiscard]] std::optional<bool> IsSuppressed(int studyId, int itemId) const;
    [[nodiscard]] bool IsProbe(int studyId, int itemId) const;
    [[nodiscard]] bool HasFaces(int studyId, int itemId) const;

    enum class Group { Materials, Mesh, Supports, Loads, Contacts, Probes };
    /// The title and the icon of a group.
    [[nodiscard]] static std::pair<QString, QString> LookOf(Group group, simulation::StudyKind kind);
    void AddResults(QTreeWidgetItem& below, const Study& study, const AddRow& add) const;
    /// Opens the rows that were open before.
    void OpenGroups(QTreeWidgetItem& root);
    /// Null until the browser exists.
    QTabBar* Pages();

    Simulation& simulation_;
    QTabBar* pages_ = nullptr;
    bool tabOpen_ = false;
    std::map<QString, bool> open_; // By key, what the user opened or closed
};

} // namespace spark3d::ui::desktop
