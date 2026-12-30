#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <optional>
#include <string>
#include <vector>

/// Reinforcement, bolted joints, and the bends and branches of ducts and pipes. The part that they belong to keeps what was asked for as a property, and the bars, plates
/// and bolts are made again whenever that part changes. See UpdateShapes in part_form.hpp.
namespace spark3d::bim {

/// The bars in a beam, a column, a floor or a footing of concrete. All sizes in mm
struct Reinforcement {
    double bar = 16.0;  // Diameter of the bars along the part
    int bottom = 3;     // Beams: bars at the bottom. Columns: along each side across X
    int top = 2;        // Beams: at the top. Columns: along each side across Y. Floors: 1 for a second mat at the top
    double stirrup = 8.0;
    double spacing = 200.0; // Between stirrups, or between the bars of a mat
    double cover = 30.0;    // Of concrete around all bars

    bool operator==(const Reinforcement&) const = default;
};

/// Beams and columns with a rectangle as section, floors and footings
[[nodiscard]] bool TakesReinforcement(const IfcElement& part);
[[nodiscard]] std::optional<Reinforcement> ReinforcementOf(const IfcElement& part);
/// Puts bars into the parts, or takes them out with nothing. Fails when a part has no room for them, and then nothing has changed.
Result<bool> Reinforce(IfcDocument& building, const std::vector<std::string>& ids, const std::optional<Reinforcement>& wanted);

enum class JointPlace { Start, End, Foot };

/// A steel plate that is welded to the end of a beam or the foot of a column, with bolts of class 8.8
struct SteelJoint {
    double plate = 15.0; // Thickness in mm
    int bolt = 16;       // M16
    int rows = 2;        // One above the other for beams, along Y for columns
    int columns = 2;

    bool operator==(const SteelJoint&) const = default;
};
/// The usual bolts
[[nodiscard]] const std::vector<int>& BoltSizes();

/// Beams, which have a joint at each end, and columns, which have one at their foot
[[nodiscard]] bool TakesJoint(const IfcElement& part, JointPlace place);
[[nodiscard]] std::optional<SteelJoint> JointOf(const IfcElement& part, JointPlace place);
/// Adds the joint, or takes it away with nothing. A beam is cut or made longer so that its plate lies on the part that it runs
/// into, and a column stands on its plate. Fails when the bolts do not fit, and then nothing has changed.
Result<bool> SetJoint(IfcDocument& building, const std::string& id, JointPlace place, const std::optional<SteelJoint>& wanted);

/// What all bolts of a joint carry together after EN 1993-1-8, without the plate and the other part
struct BoltStrength {
    double shearKn = 0.0;
    double pullKn = 0.0;
};
[[nodiscard]] BoltStrength StrengthOf(const SteelJoint& joint);

/// True for a bar, a plate, a bolt or a bend that is made this way
[[nodiscard]] bool IsDetail(const IfcElement& part);

/// Makes the bars, plates and bolts that go with their parts now.
void UpdateDetails(IfcDocument& building);

} // namespace spark3d::bim
