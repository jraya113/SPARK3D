#pragma once

#include "arms.hpp"
#include "spark3d/connect/connect_faces.hpp"
#include "spark3d/meshedit/distance_field.hpp"
#include "terminals.hpp"

#include <TopoDS_Edge.hxx>

#include <cstddef>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Private to core/connect: the steps that join chosen faces with a solid.
namespace spark3d::connect::connecting {

using kernel::Result;
using kernel::Shape;

inline constexpr const char* kFailed = "This shape cannot be made between these faces. Try another one, or another amount of material";

inline gp_Pnt ToPoint(const Vec3& p) { return {p.x, p.y, p.z}; }
inline gp_Dir ToDirection(const Vec3& p) { return {p.x, p.y, p.z}; }
double VolumeOf(const TopoDS_Shape& shape);

struct Fused {
    TopoDS_Shape shape;
    std::vector<TopoDS_Edge> seams; // Where the parts meet
};

/// Rounds the corners where arms meet, if the geometry allows it.
TopoDS_Shape Rounded(const Fused& joined, double radius);

/// A body as triangles, to find out quickly what is inside of it or near it.
struct Solid {
    TopoDS_Shape shape;
    std::shared_ptr<const meshedit::DistanceField> field;
    std::vector<Vec3> points; // Some of the corners of the triangles
    double chord = 0.0;       // How far the triangles can be from the body
    std::size_t index = 0;    // In the list of bodies to avoid
};

Result<Solid> MakeSolid(const Shape& body);

/// Where arms meet: a ball, or a disc between flat arms.
struct Hub {
    Vec3 at{};
    double radius = 1.0;
    bool isDisc = false;
};

/// What the fallbacks change when the first try gives no sound solid.
struct Variant {
    double hub = 1.0;  // Makes the hubs larger
    double bend = 1.0; // Makes the bends tighter
    bool isRounded = true;
    double loose = 0.0; // See Join
};

struct Plan {
    std::vector<Terminal> terminals;
    std::vector<double> lifts;  // How far each arm runs straight from its face
    std::vector<double> sinks;  // How deep each foot starts within its body
    std::vector<std::size_t> bodyOf; // Of each terminal, in `bodies`
    std::vector<Solid> bodies;
    std::vector<Solid> obstacles;
    std::vector<Arm> arms;
    std::vector<Hub> hubs;
    double radius = 1.0;
    double rodRadius = 1.0;
    double girderRadius = 1.0; // Of a girder at a hub
    mutable std::vector<TopoDS_Shape> girders; // Kept, as they take longest to make and stay when feet change
    bool isTight = false;      // With bodies in the way
    std::optional<Vec3> flat;  // Across the plane in which the arms lie, as well as there is one
};

Result<Plan> MakePlan(const std::vector<FaceToConnect>& faces, const std::vector<Shape>& avoid, const ConnectSpec& spec, const Variant& variant);

/// The parts of the shape before they are joined and the bodies are cut away. Empty when it cannot be made,
/// with a reason if there is a special one.
std::vector<TopoDS_Shape> PartsOf(const Plan& plan, ConnectStyle style, std::string& error);

/// Points all over the surface of a shape, no farther apart than about a fiftieth of its size.
struct Samples {
    std::vector<Vec3> points;
    double chord = 0.0; // How far they can be from the shape
    std::shared_ptr<const meshedit::DistanceField> field; // Of the shape, to see what lies within it
    std::vector<const Terminal*> round; // The feet in round parts
};

Samples SamplesOf(const std::vector<TopoDS_Shape>& parts, const Plan& plan);

/// True when the shape comes nearer to a body than `distance`, or with 0 when it takes space from it.
/// A touch counts as none, up to the distance that the triangles can be wrong by.
bool Reaches(const Samples& samples, const Solid& body, double distance);

TopoDS_Shape LargestSolid(const TopoDS_Shape& shape);

} // namespace spark3d::connect::connecting
