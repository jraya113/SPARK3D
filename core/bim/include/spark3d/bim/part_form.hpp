#pragma once

#include "spark3d/bim/ifc_document.hpp"

#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

/// The lines, outlines and sizes that parts are made from. See PartForm.
namespace spark3d::bim {

[[nodiscard]] PartForm RunForm(const Vec3& start, const Vec3& end, double width, double height);
[[nodiscard]] PartForm AreaForm(std::vector<std::vector<Vec3>> outline, double height);

/// Gives the part this form, and the shape and the bounds that it has without its neighbors.
void SetForm(IfcElement& element, PartForm form);

/// The form of the part. For one without a form, it is read from its shape when that is simple: a box, a straight wall
/// at any angle, or a plate with any outline. Nothing for other shapes.
[[nodiscard]] std::optional<PartForm> FormOf(const IfcElement& element);

/// The same only for parts with a form and for plain boxes, such as those of the examples and of older files. Parts
/// with a shape of their own have none, so that nothing simpler takes its place.
[[nodiscard]] std::optional<PartForm> SimpleFormOf(const IfcElement& element);

/// Moves or stretches the form after the bounds were changed by hand.
void FitForm(IfcElement& element);

/// Turns the form around within its bounds, as MirrorShape does with the shape.
void MirrorForm(IfcElement& element, bool frontToBack);

/// Joins the walls that meet, cuts the openings into walls that are no plain boxes, and gives all parts with a form
/// their shapes. Call this after a change of the building. Parts that stay the same keep their shape object.
void UpdateShapes(IfcDocument& building);

/// Changes the form of a part. Doors and windows in a wall keep their distance from its start. Fails when they would no
/// longer fit, and then nothing has changed.
Result<bool> ChangeForm(IfcDocument& building, std::string_view id, PartForm form);

/// Where a door or a window is in its wall
struct OpeningPlace {
    double offset = 0.0; // From the start of the wall
    double sill = 0.0;   // Above the bottom of the wall
    double width = 0.0;
    double height = 0.0;
};
[[nodiscard]] std::optional<OpeningPlace> PlaceIn(const IfcElement& wall, const IfcElement& opening);
/// Puts a door or a window there. Fails with the reason when the wall has no room for it.
Result<bool> PutInto(const IfcElement& wall, IfcElement& opening, const OpeningPlace& place);

/// Empty when the outline can be used, or else what is wrong with it.
[[nodiscard]] std::string ProblemOf(const std::vector<std::vector<Vec3>>& outline);

struct FlatLine {
    Vec3 from{};
    Vec3 to{};
};
/// The closed outlines that lines make when they are put together at their ends, the largest one first.
[[nodiscard]] std::vector<std::vector<Vec3>> OutlinesFrom(const std::vector<FlatLine>& lines);

/// Why no part of this kind can be made from the form, or nothing. For forms from files.
[[nodiscard]] std::string ProblemOfForm(IfcElementType type, const PartForm& form);

/// The form as short texts for a file, and back. Nothing when the texts make no sense.
[[nodiscard]] std::map<std::string, std::string> TextOf(const PartForm& form);
[[nodiscard]] std::optional<PartForm> FormFrom(const std::map<std::string, std::string>& texts);

} // namespace spark3d::bim
