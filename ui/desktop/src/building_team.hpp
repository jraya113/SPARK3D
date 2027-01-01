#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/shared_building.hpp"

#include <QObject>
#include <QString>

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

class ParameterDialog;
class PdmPage;

/// Several people in one building, which is shared through Spark Vault. Each works in a copy. Synchronize brings the changes of
/// the others and gives them the own ones, and levels and work areas can be taken, so that nobody else changes them.
class BuildingTeam final : public QObject {
    Q_OBJECT

public:
    struct Host {
        QWidget* window = nullptr;
        std::function<const bim::IfcDocument*()> building; // Of the document, or null
        std::function<bool(bim::IfcDocument, const QString&)> store; // With what to tell the user
        std::function<bool(bim::IfcDocument, const QString&)> storeFromVault; // Also in areas that others have taken
        std::function<std::vector<std::string>()> selected;
        std::function<PdmPage&()> vault;
        std::function<void(const QString&)> refuse;
    };
    BuildingTeam(Host host, QObject* parent);

    void Show();

private:
    friend class AreaPanel; // The panel for the areas of the people who work together
    using Edit = std::function<bim::Result<bool>(bim::IfcDocument&)>;
    void ShowStart();
    void ShowAreas();
    bool Share(const QString& name);
    bool Join(std::int64_t file);
    struct Outcome {
        QString told;
        QString problem; // Or nothing
    };
    /// Joins the changes and stores what the others do not have yet. `edit` is done to the joined building.
    [[nodiscard]] Outcome Synchronize(const Edit& edit = {});
    /// Adds what the user decides to `takeTheirs`. False when the user stops.
    [[nodiscard]] bool Decide(const std::vector<bim::MergeConflict>& conflicts, std::set<std::string>& takeTheirs) const;
    [[nodiscard]] std::optional<bim::SharedPlace> Place() const;

    Host host_;
};

} // namespace spark3d::ui::desktop
