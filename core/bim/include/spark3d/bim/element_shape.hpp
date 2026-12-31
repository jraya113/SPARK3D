#pragma once

#include "spark3d/bim/bim_types.hpp"

#include <vector>

namespace spark3d::bim {

/// Gives the element this shape, with points in meters, and the bounds around it. A shape that is
/// inside out is turned. Nothing happens without triangles.
void SetShape(IfcElement& element, ElementMesh inMeters);

/// Turns the shape around within its bounds: left to right, or front to back.
void MirrorShape(IfcElement& element, bool frontToBack);

/// The triangles of the element in meters: its own shape, else a stair, a gable roof or its box.
[[nodiscard]] ElementMesh ShapeOf(const IfcElement& element);

/// True when the element is nothing but its bounds.
[[nodiscard]] bool IsPlainBox(const IfcElement& element);

/// A roof of older files and of the example house, whose property RoofStyle says that it has two slopes.
[[nodiscard]] bool IsGableRoof(const IfcElement& element);

/// Of what ShapeOf gives, in m3.
[[nodiscard]] double SolidVolume(const IfcElement& element);

/// A wall with holes through its whole thickness, where the openings are.
[[nodiscard]] ElementMesh BoxWithOpenings(const Aabb3& wall, const std::vector<Aabb3>& openings);

/// The part of the shape inside the box. Where it was cut, it is open.
[[nodiscard]] ElementMesh ClipShape(const ElementMesh& mesh, const Aabb3& box);

} // namespace spark3d::bim
