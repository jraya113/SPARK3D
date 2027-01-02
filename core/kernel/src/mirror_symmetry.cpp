#include "spark3d/kernel/mirror_symmetry.hpp"

#include "spark3d/kernel/mass_properties.hpp"
#include "occt_helpers.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepGProp.hxx>
#include <BRep_Tool.hxx>
#include <GCPnts_AbscissaPoint.hxx>
#include <GProp_GProps.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <tuple>
#include <utility>
#include <vector>

// Faces and edges are described by points. A plane divides the shape into mirror images when it brings each of these
// points onto another one of the same kind.
namespace spark3d::kernel {

namespace {

constexpr int kMostFaces = 5000;       // Beyond that, the search takes longer than it is worth.
constexpr double kSameSize = 1.0e-4;   // Relative, for areas and lengths
constexpr double kSameSpot = 1.0e-3;   // In mm
constexpr std::size_t kMostTries = 500; // Planes for each of the two points that the search starts from

enum class Kind { Face,
                  CircleMiddle,
                  CircleAxis,
                  EdgeMiddle,
                  EdgeEnd };

struct Mark {
    int kind = 0;       // The kind, and of a face also its type of surface
    double size = 0.0;  // Area, length or radius
    gp_Vec at;          // From the center of the shape
};
using Marks = std::vector<Mark>;

void AddFaces(const TopoDS_Shape& shape, const gp_Pnt& center, Marks& marks) {
    for (const auto& face : SubShapes(shape, TopAbs_FACE)) {
        const GProp_GProps props = SurfaceProperties(face);
        const auto type = BRepAdaptor_Surface(TopoDS::Face(face)).GetType();
        marks.push_back({static_cast<int>(Kind::Face) + 100 * static_cast<int>(type), props.Mass(), gp_Vec(center, props.CentreOfMass())});
    }
}

/// The lines along which round faces are closed. They can lie anywhere.
ShapeMap Seams(const TopoDS_Shape& shape) {
    ShapeMap seams;
    for (const auto& face : SubShapes(shape, TopAbs_FACE)) {
        for (const auto& edge : SubShapes(face, TopAbs_EDGE)) {
            if (BRep_Tool::IsClosed(TopoDS::Edge(edge), TopoDS::Face(face))) {
                seams.Add(edge);
            }
        }
    }
    return seams;
}

void AddEdges(const TopoDS_Shape& shape, const gp_Pnt& center, Marks& marks) {
    const auto add = [&](Kind kind, double size, const gp_Pnt& at) { marks.push_back({static_cast<int>(kind), size, gp_Vec(center, at)}); };
    const ShapeMap seams = Seams(shape);
    for (const auto& shaped : SubShapes(shape, TopAbs_EDGE)) {
        const auto& edge = TopoDS::Edge(shaped);
        if (seams.Contains(edge) || BRep_Tool::Degenerated(edge)) {
            continue;
        }
        const BRepAdaptor_Curve curve(edge);
        if (curve.GetType() == GeomAbs_Circle && curve.IsClosed()) { // It can begin anywhere.
            const gp_Circ circle = curve.Circle();
            const gp_Vec axis = gp_Vec(circle.Axis().Direction()) * circle.Radius();
            add(Kind::CircleMiddle, circle.Radius(), circle.Location());
            add(Kind::CircleAxis, circle.Radius(), circle.Location().Translated(axis));
            add(Kind::CircleAxis, circle.Radius(), circle.Location().Translated(-axis));
            continue;
        }
        const double length = GCPnts_AbscissaPoint::Length(curve);
        const auto pointAt = [&](double share) {
            return curve.Value(GCPnts_AbscissaPoint(curve, share * length, curve.FirstParameter()).Parameter());
        };
        add(Kind::EdgeMiddle, length, pointAt(0.5));
        add(Kind::EdgeEnd, length, pointAt(0.1));
        add(Kind::EdgeEnd, length, pointAt(0.9));
    }
}

/// Marks of the same kind and size beside each other
std::vector<Marks> Groups(Marks marks) {
    std::sort(marks.begin(), marks.end(), [](const Mark& a, const Mark& b) { return std::tie(a.kind, a.size) < std::tie(b.kind, b.size); });
    std::vector<Marks> groups;
    for (const auto& mark : marks) {
        const bool goesOn = !groups.empty() && groups.back().back().kind == mark.kind &&
                            mark.size - groups.back().back().size <= kSameSize * std::max(1.0, mark.size);
        if (!goesOn) {
            groups.emplace_back();
        }
        groups.back().push_back(mark);
    }
    for (auto& group : groups) {
        std::sort(group.begin(), group.end(), [](const Mark& a, const Mark& b) { return a.at.X() < b.at.X(); });
    }
    return groups;
}

bool IsThere(const Marks& group, const gp_Vec& at, double tolerance) {
    auto next = std::lower_bound(group.begin(), group.end(), at.X() - tolerance, [](const Mark& mark, double x) { return mark.at.X() < x; });
    for (; next != group.end() && next->at.X() <= at.X() + tolerance; ++next) {
        if ((next->at - at).Magnitude() <= tolerance) {
            return true;
        }
    }
    return false;
}

bool Divides(const gp_Vec& normal, const std::vector<Marks>& groups, double tolerance) {
    return std::all_of(groups.begin(), groups.end(), [&](const Marks& group) {
        return std::all_of(group.begin(), group.end(),
                           [&](const Mark& mark) { return IsThere(group, mark.at - normal * (2.0 * mark.at.Dot(normal)), tolerance); });
    });
}

/// The planes that bring this mark onto another one of its group
std::vector<gp_Vec> PlanesBetween(const Mark& mark, const Marks& group, double tolerance) {
    std::vector<gp_Vec> normals;
    for (const auto& other : group) {
        const gp_Vec way = mark.at - other.at;
        const bool isAsFar = std::abs(mark.at.Magnitude() - other.at.Magnitude()) <= tolerance;
        if (isAsFar && way.Magnitude() > 2.0 * tolerance && normals.size() < kMostTries) {
            normals.push_back(way.Normalized());
        }
    }
    return normals;
}

/// A mark of the smallest group that `fits`, with its group
template <typename Fits>
std::optional<std::pair<Mark, const Marks*>> Rarest(const std::vector<Marks>& groups, const Fits& fits) {
    std::optional<std::pair<Mark, const Marks*>> best;
    for (const auto& group : groups) {
        const auto found = std::find_if(group.begin(), group.end(), fits);
        if (found != group.end() && (!best || group.size() < best->second->size())) {
            best.emplace(*found, &group);
        }
    }
    return best;
}

bool IsDivided(const std::vector<Marks>& groups, double tolerance) {
    const auto first = Rarest(groups, [&](const Mark& mark) { return mark.at.Magnitude() > 10.0 * tolerance; });
    if (!first) {
        return true; // Such as a ball
    }
    const gp_Vec along = first->first.at.Normalized();
    // A plane either brings the first mark onto another one, or goes through it. Then the same holds for a second mark beside its line.
    auto normals = PlanesBetween(first->first, *first->second, tolerance);
    const auto second = Rarest(groups, [&](const Mark& mark) { return mark.at.Crossed(along).Magnitude() > 10.0 * tolerance; });
    if (!second) {
        return true; // Everything is round about one line.
    }
    const auto more = PlanesBetween(second->first, *second->second, tolerance);
    normals.insert(normals.end(), more.begin(), more.end());
    normals.push_back(along.Crossed(second->first.at).Normalized());
    return std::any_of(normals.begin(), normals.end(), [&](const gp_Vec& normal) { return Divides(normal, groups, tolerance); });
}

} // namespace

bool HasMirrorPlane(const Shape& shape) {
    if (shape.IsNull()) {
        return false;
    }
    const auto answer = Guarded("The two halves cannot be compared", [&]() {
        const TopoDS_Shape& occt = UnwrapShape(shape);
        const int faces = SubShapes(occt, TopAbs_FACE).Extent();
        if (faces == 0 || faces > kMostFaces) {
            return Result<bool>::Success(false);
        }
        const gp_Pnt center = SurfaceProperties(occt).CentreOfMass();
        Marks marks;
        AddFaces(occt, center, marks);
        AddEdges(occt, center, marks);
        double reach = 0.0;
        for (const auto& mark : marks) {
            reach = std::max(reach, mark.at.Magnitude());
        }
        return Result<bool>::Success(IsDivided(Groups(std::move(marks)), std::max(kSameSpot, 1.0e-5 * reach)));
    });
    return answer && answer.value;
}

} // namespace spark3d::kernel
