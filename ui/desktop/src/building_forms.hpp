#pragma once

#include "spark3d/bim/ifc_document.hpp"
#include "value_box.hpp"

#include <QString>

#include <functional>
#include <string>
#include <utility>
#include <vector>

class QWidget;

namespace spark3d::ui::desktop {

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
        std::vector<Sketch> sketches; // Whose lines walls and floors can follow
    };

    explicit BuildingForms(Host host) : host_(std::move(host)) {}

    [[nodiscard]] static QString Tr(const char* text);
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
    bool AskStair(bim::IfcDocument& building, const std::string& level, std::string& id);
    bool AskDuct(bim::IfcDocument& building, const std::string& level, std::string& id);
    bool AskEdit(bim::IfcDocument& building, const std::string& id);
    bool AskCopy(bim::IfcDocument& building, std::string& id);

private:
    using Make = std::function<bim::Result<std::string>(bim::IfcDocument&)>;
    /// Tries `make` on a copy of the building each time the user accepts.
    static bool Run(ParameterDialog& panel, bim::IfcDocument& building, std::string& id, const Make& make);
    void Prepare(ParameterDialog& panel) const;

    Host host_;
};

} // namespace spark3d::ui::desktop
