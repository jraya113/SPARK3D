#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "value_box.hpp"

#include <QString>

#include <functional>
#include <string>
#include <utility>
#include <vector>

class QWidget;

namespace spark3d::viewport {
class ViewportWidget;
}

namespace spark3d::ui::desktop {

class BuildingClicks;
class ParameterDialog;

/// The panels that ask for a part of a building. Each one changes `building` and returns true when the user accepts
/// it. A panel stays open with the reason when the building cannot take the part.
class BuildingForms {
public:
    /// The ends of a line in meters, seen from above
    struct Line {
        bim::Vec3 from;
        bim::Vec3 to;
    };
    struct Sketch {
        QString name;
        std::vector<Line> lines;                      // For walls
        std::vector<std::vector<bim::Vec3>> outline{}; // For floors: the outer edge, and after it the holes
    };
    struct Host {
        QWidget* window = nullptr;
        ValueBox::Evaluator evaluate;
        std::vector<Sketch> sketches{}; // Whose lines walls and floors can follow
        viewport::ViewportWidget* view = nullptr; // Where places can be clicked. May be null
        /// Draws a building that is only tried out, or with null the real one again
        std::function<void(const bim::IfcDocument*)> show{};
        std::function<void(const QString& reason)> refuse{};
        bool byTouch = false; // On a tablet
    };

    explicit BuildingForms(Host host) : host_(std::move(host)) {}

    [[nodiscard]] static QString Tr(const char* text);
    /// Cubic meters, with more decimals for parts that hold only a few liters
    [[nodiscard]] static QString VolumeText(double cubicMeters);
    [[nodiscard]] static QString TradeName(bim::IfcDiscipline trade);
    /// True for straight walls
    [[nodiscard]] static bool TakesOpenings(const bim::IfcElement& part);

    bool AskNew(bim::IfcDocument& building, bool replaces);
    /// An empty `levelId` adds a level.
    bool AskLevel(bim::IfcDocument& building, std::string& levelId);
    /// These set `id` to the new part. For openings it says at first which wall is selected.
    bool AskWall(bim::IfcDocument& building, const std::string& level, std::string& id);
    bool AskOpening(bim::IfcDocument& building, std::string& id);
    bool AskFloor(bim::IfcDocument& building, const std::string& level, std::string& id);
    bool AskColumn(bim::IfcDocument& building, const std::string& level, std::string& id);
    bool AskBeam(bim::IfcDocument& building, const std::string& level, std::string& id);
    bool AskDuct(bim::IfcDocument& building, const std::string& level, std::string& id);
    // These are in building_shape_forms.cpp.
    bool AskRoof(bim::IfcDocument& building, const std::string& level, std::string& id);
    bool AskStair(bim::IfcDocument& building, const std::string& level, std::string& id);
    bool AskRamp(bim::IfcDocument& building, const std::string& level, std::string& id);
    bool AskRailing(bim::IfcDocument& building, const std::string& level, std::string& id);
    bool AskGlassWall(bim::IfcDocument& building, const std::string& level, std::string& id);
    /// Asks for a file with a part first. In building_placed_part.cpp.
    bool AskPlacedPart(bim::IfcDocument& building, const std::string& level, std::string& id);
    /// Adds a type or changes one, with all its parts. An empty `typeId` starts with a new one. In building_type_forms.cpp.
    bool AskTypes(bim::IfcDocument& building, const std::string& typeId);
    /// Radiators, sockets and other devices. In building_service_forms.cpp.
    bool AskEquipment(bim::IfcDocument& building, const std::string& level, std::string& id);
    // These are in building_site_forms.cpp.
    /// Where the building stands on the earth
    bool AskLocation(bim::IfcDocument& building);
    bool AskTerrain(bim::IfcDocument& building, std::string& id);
    bool AskPropertyLine(bim::IfcDocument& building, std::string& id);
    // These are in building_structure_forms.cpp.
    bool AskReinforcement(bim::IfcDocument& building, const std::vector<std::string>& ids);
    bool AskJoint(bim::IfcDocument& building, const std::string& id);
    // These are in building_change_forms.cpp.
    bool AskEdit(bim::IfcDocument& building, const std::string& id);
    /// What several parts can have in common
    bool AskEditAll(bim::IfcDocument& building, const std::vector<std::string>& ids);
    bool AskMove(bim::IfcDocument& building, const std::vector<std::string>& ids);
    /// `ids` are the copies afterwards.
    bool AskCopy(bim::IfcDocument& building, std::vector<std::string>& ids);

private:
    friend class TypePanel; // The panel for the types of building parts
    friend class PartEditing; // The panel of a building part
    using Make = std::function<bim::Result<std::string>(bim::IfcDocument&)>;
    /// Tries `make` on a copy of the building after each change of the panel, and shows it. What the user clicks in the
    /// view goes to the level that `level` names.
    bool Run(ParameterDialog& panel, bim::IfcDocument& building, std::string& id, const Make& make, BuildingClicks* clicks = nullptr,
             const std::function<std::string()>& level = {}) const;
    void Prepare(ParameterDialog& panel) const;
    /// The points of a file that the user chooses, or none
    [[nodiscard]] std::vector<bim::Vec3> ReadSurvey() const;

    Host host_;
};

} // namespace spark3d::ui::desktop
