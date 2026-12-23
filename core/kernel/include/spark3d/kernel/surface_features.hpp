#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/kernel/solid_features.hpp"

#include <vector>

namespace spark3d::kernel {

// Bodies without thickness. `lines` stands for the wires of MakeLines. Faces and edges are named by
// their index in the body.

/// The curves of a sketch in space, joined where they meet end to end. They may be open.
[[nodiscard]] Result<Shape> MakeLines(const std::vector<ProfileCurve>& curves, const Plane3& plane);

[[nodiscard]] Result<Shape> ExtrudeLines(const Shape& lines, const Vec3& path);
[[nodiscard]] Result<Shape> RevolveLines(const Shape& lines, const Axis3& axis, double angleDegrees);
[[nodiscard]] Result<Shape> SweepLines(const Shape& lines, const Shape& path, SweepOrientation orientation);
/// Each section is one line or a point, all lines open or all closed.
[[nodiscard]] Result<Shape> LoftLines(
    const std::vector<Shape>& sections, bool ruled, const Shape& centerline = {});

/// Copies of faces that stay together, moved along their normals. A distance of 0 only copies them.
[[nodiscard]] Result<Shape> OffsetFaces(const Shape& body, const std::vector<int>& faces, double distance);

/// One solid from faces that hang together. `middle` puts half of the thickness on either side.
[[nodiscard]] Result<Shape> ThickenFaces(
    const Shape& body, const std::vector<int>& faces, double thickness, bool middle);

struct RuledSpec {
    double length = 10.0;
    /// Between the surface and the face beside the edge: 0 stands up along its normal, 90 goes on
    /// straight ahead, away from it. Not used with a direction.
    double angleDegrees = 0.0;
    bool alongDirection = false;
    Vec3 direction{0.0, 0.0, 1.0};
    bool otherFace = false; // Measure from the second face beside the edge
};
/// A strip that starts at each of the edges and runs straight from there.
[[nodiscard]] Result<Shape> RuledFromEdges(const Shape& body, const std::vector<int>& edges, const RuledSpec& spec);

/// Makes a surface larger at some of its open edges. It goes on straight ahead there.
[[nodiscard]] Result<Shape> ExtendAtEdges(const Shape& surface, const std::vector<int>& edges, double distance);

/// Fills a closed loop of edges. `tangent` lets the patch go on smoothly from the faces beside them.
[[nodiscard]] Result<Shape> PatchEdges(const Shape& body, const std::vector<int>& edges, bool tangent);

/// Cuts a surface where `tool` crosses it. A solid tool keeps what lies outside it, or with
/// `otherSide` inside. A surface keeps the side that its normal points to, or the other one.
[[nodiscard]] Result<Shape> TrimWith(const Shape& surface, const Shape& tool, bool otherSide);

/// The parts of a surface inside and outside of a solid. A side without anything has no shape.
struct Divided {
    Shape inside;
    Shape outside;
};
[[nodiscard]] Result<Divided> DivideSurface(const Shape& surface, const Shape& solid);

/// Moves a flat face of a solid until it meets `surface`, and gives it that shape.
[[nodiscard]] Result<Shape> ReplaceFaceWith(const Shape& solid, int face, const Shape& surface);

} // namespace spark3d::kernel
