#pragma once

#include "building_picture.hpp"
#include "linked_buildings.hpp"
#include "spark3d/bim/coordination.hpp"
#include "spark3d/bim/design_options.hpp"
#include "spark3d/bim/model_diff.hpp"
#include "spark3d/bim/phases.hpp"
#include "value_box.hpp"

#include <QObject>
#include <QString>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class QTreeWidget;

namespace spark3d::ui::desktop {

class ParameterDialog;

/// Bringing the work of several people together: collisions by rules, linked buildings, design options, phases, and
/// comparing versions. Rules, accepted collisions and links are in the document. Which options and phase are shown belongs to the window.
class BuildingCoordination final : public QObject {
    Q_OBJECT

public:
    struct Host {
        QWidget* window = nullptr;
        std::function<const bim::IfcDocument*()> building; // Of the document
        std::function<bool(bim::IfcDocument, const QString&)> store; // With what to tell the user
        std::function<std::string()> record;                         // bim::kCoordinationRecord
        std::function<bool(std::string, const QString&)> setRecord;
        std::function<std::vector<std::string>()> selected;
        std::function<void(std::vector<std::string>)> select;
        std::function<void()> redraw;
        /// Draws another building until the next redraw.
        std::function<void(const bim::IfcDocument&, std::map<std::string, bim::PartColor>)> showCompared;
        std::function<bool(const QString& title, const QString& text, std::vector<std::string> parts)> addIssue;
        std::function<QString()> document; // Its file, or nothing
        std::function<std::filesystem::path()> dwgProgram;
        std::function<ValueBox::Evaluator()> evaluator;
        std::function<void(const QString&)> refuse;
    };
    BuildingCoordination(Host host, QObject* parent);

    /// What the 3D view shows of `whole`: the chosen options and the phase, together with the linked buildings
    [[nodiscard]] bim::IfcDocument Shown(const bim::IfcDocument& whole);
    /// True when the rules, the accepted collisions or the links are others than Shown used last, such as after Undo
    [[nodiscard]] bool IsNew() const { return shown_ != host_.record(); }
    /// What lists, checks and files count: the chosen options only
    [[nodiscard]] bim::IfcDocument Counted(const bim::IfcDocument& whole) const;
    /// The parts of what is shown that collide and were not accepted
    [[nodiscard]] std::vector<std::pair<std::string, std::string>> OpenCollisions(const bim::IfcDocument& shown) const;
    [[nodiscard]] bim::PhaseView Phase() const { return phase_; }
    void SetPhase(bim::PhaseView phase) { phase_ = phase; }
    /// The name of the file that a part of a linked building comes from
    [[nodiscard]] QString FileOf(const std::string& part) const;

    void ShowCollisions();
    void ShowLinks();
    void ShowOptions();
    void Compare();

private:
    // Collisions, in building_collision_panels.cpp
    /// True when the user wants to change the rules.
    [[nodiscard]] bool ListCollisions();
    void EditRules();

    [[nodiscard]] bim::Coordination Known() const;
    bool Keep(const bim::Coordination& all, const QString& message);
    /// Adds the parts of the links that are shown.
    void AddLinks(bim::IfcDocument& building);
    [[nodiscard]] QString AskFile(const QString& title) const;
    void ShowDifferences(const bim::IfcDocument& old, const QString& file);

    Host host_;
    LinkedBuildings links_;
    std::string shown_; // The record that Shown used last
    std::optional<std::vector<bim::LinkedBuilding>> tried_; // While the panel of the links is open
    bim::ChosenOptions chosen_;
    bim::PhaseView phase_ = bim::PhaseView::Everything;
};

} // namespace spark3d::ui::desktop
