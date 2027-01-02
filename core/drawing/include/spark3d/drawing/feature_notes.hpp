#pragma once

#include "spark3d/drawing/view_geometry.hpp"

#include <optional>
#include <string>
#include <vector>

namespace spark3d::drawing {

/// What a note about a hole, a chamfer, a bend or a punch says at its place in the text of the note.
inline constexpr const char* kMeasuredText = "<NOTE>";

/// The name of the thread on a round face of this diameter, such as "M8x1.25" or "1/4-20 UNC". A hole
/// has the core diameter of its thread, or the one of its tap drill.
[[nodiscard]] std::string ThreadName(double faceDiameter, bool isHole, const ModelThread& thread);

/// The size of a hole in pieces: the hole, its counterbore, its countersink and its thread. `unit` is in mm.
[[nodiscard]] std::vector<std::string> HoleTexts(const Hole& hole, double unit, DimensionStandard standard);

/// The round holes of a body that are open towards the viewer of `frame`, each with its thread and how many are the same.
[[nodiscard]] std::vector<Hole> HolesOf(const kernel::Shape& body, const std::vector<ModelThread>& threads, const Frame& frame);

/// The size of the hole or thread at a circle, with one piece on each line, and how many of the same there
/// are. Nothing when there is none.
[[nodiscard]] std::optional<std::string> HoleNoteText(const ViewGeometry& geometry, const Anchor& circle, double unit, DimensionStandard standard);

/// How far the slanted edge reaches along the other one, and the angle between them, such as "2 X 45°".
/// Nothing when they are not two straight edges at an angle. It begins with how many equal ones the view shows.
[[nodiscard]] std::optional<std::string> ChamferNoteText(const ViewGeometry& geometry, const Anchor& slanted, const Anchor& other, double unit,
                                                         DimensionStandard standard, bool withCount = true);

/// How the sheet is bent, such as "UP 90° R2".
[[nodiscard]] std::string BendText(const FlatBend& bend, double unit, DimensionStandard standard);
/// The same for the bend whose line this is. Nothing for another edge.
[[nodiscard]] std::optional<std::string> BendNoteText(const ViewGeometry& geometry, const Anchor& line, double unit, DimensionStandard standard);
/// The size of the punch that made this edge of a flat pattern, and how often it was used, such as "3X Ø10".
[[nodiscard]] std::optional<std::string> PunchNoteText(const ViewGeometry& geometry, const Anchor& edge, double unit, DimensionStandard standard);

/// What the note says now. Nothing when its edge is gone.
[[nodiscard]] std::optional<std::string> TextOf(const Note& note, const ViewGeometry& geometry, double unit, DimensionStandard standard);
/// Where the arrow of the note points, for a text at `text`. All in the coordinates of the view.
[[nodiscard]] std::optional<Vec2> TipOf(const Note& note, const ViewGeometry& geometry, const Vec2& text);

} // namespace spark3d::drawing
