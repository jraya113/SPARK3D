#pragma once

#include "spark3d/simulation/study.hpp"

#include <QObject>
#include <QPoint>
#include <QString>

#include <functional>
#include <optional>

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

private:
    using Study = simulation::Study;

    /// Nothing for items that cannot be suppressed.
    [[nodiscard]] std::optional<bool> IsSuppressed(int studyId, int itemId) const;

    Simulation& simulation_;
};

} // namespace spark3d::ui::desktop
