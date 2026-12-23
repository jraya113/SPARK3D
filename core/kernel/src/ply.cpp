#include "spark3d/kernel/ply.hpp"

#include "occt_helpers.hpp"
#include "spark3d/kernel/space_curves.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepTools.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Face.hxx>
#include <BRep_Builder.hxx>
#include <gp_Ax1.hxx>

#include <cmath>
#include <numbers>
#include <queue>

namespace spark3d::kernel {

std::vector<std::vector<int>> ConnectedFaces(const Shape& surface) {
    const ShapeMap faces = SubShapes(UnwrapShape(surface), TopAbs_FACE);
    ShapeMap edges;
    std::vector<std::vector<int>> owners; // By edge
    std::vector<std::vector<int>> own;    // By face
    for (int i = 1; i <= faces.Extent(); ++i) {
        own.emplace_back();
        for (TopExp_Explorer edge(faces(i), TopAbs_EDGE); edge.More(); edge.Next()) {
            const int at = edges.Add(edge.Current()) - 1;
            owners.resize(static_cast<std::size_t>(edges.Extent()));
            owners[static_cast<std::size_t>(at)].push_back(i - 1);
            own.back().push_back(at);
        }
    }
    std::vector<char> seen(own.size(), 0);
    std::vector<std::vector<int>> groups;
    for (std::size_t first = 0; first < own.size(); ++first) {
        if (seen[first]) {
            continue;
        }
        groups.emplace_back();
        seen[first] = 1;
        for (std::queue<int> waiting({static_cast<int>(first)}); !waiting.empty(); waiting.pop()) {
            const int face = waiting.front();
            groups.back().push_back(face);
            for (const int edge : own[static_cast<std::size_t>(face)]) {
                for (const int next : owners[static_cast<std::size_t>(edge)]) {
                    if (!seen[static_cast<std::size_t>(next)]) {
                        seen[static_cast<std::size_t>(next)] = 1;
                        waiting.push(next);
                    }
                }
            }
        }
    }
    return groups;
}

namespace {

/// The edges that only one face has.
TopoDS_Shape Border(const TopoDS_Shape& flat) {
    ShapeMap edges;
    std::vector<int> uses;
    for (TopExp_Explorer face(flat, TopAbs_FACE); face.More(); face.Next()) {
        for (TopExp_Explorer edge(face.Current(), TopAbs_EDGE); edge.More(); edge.Next()) {
            const auto at = static_cast<std::size_t>(edges.Add(edge.Current()));
            uses.resize(std::max(uses.size(), at), 0);
            ++uses[at - 1];
        }
    }
    TopoDS_Compound border;
    BRep_Builder builder;
    builder.MakeCompound(border);
    for (int i = 1; i <= edges.Extent(); ++i) {
        if (uses[static_cast<std::size_t>(i) - 1] == 1) {
            builder.Add(border, edges(i));
        }
    }
    return border;
}

} // namespace

Result<PlyPattern> FlattenPly(const Shape& surface, const std::vector<int>& group, const Vec3& zero, double degrees) {
    using Out = Result<PlyPattern>;
    return Guarded("The layer could not be laid flat", [&]() -> Out {
        const ShapeMap faces = SubShapes(UnwrapShape(surface), TopAbs_FACE);
        if (group.empty() || group.front() < 0 || group.front() >= faces.Extent()) {
            return Out::Failure("A face is missing");
        }
        // UnwrapFaces puts the U direction in the middle of the first face along the X axis it is given.
        const TopoDS_Face face = TopoDS::Face(faces(group.front() + 1));
        double u[2] = {0.0, 0.0};
        double v[2] = {0.0, 0.0};
        BRepTools::UVBounds(face, u[0], u[1], v[0], v[1]);
        gp_Pnt at;
        gp_Vec alongU;
        gp_Vec alongV;
        BRepAdaptor_Surface(face, false).D1(0.5 * (u[0] + u[1]), 0.5 * (v[0] + v[1]), at, alongU, alongV);
        gp_Vec normal = alongU.Crossed(alongV);
        const gp_Vec wanted = ToVector(zero);
        if (normal.Magnitude() < 1.0e-12 || wanted.Magnitude() < 1.0e-12) {
            return Out::Failure("The direction of the fibers cannot be found on this face");
        }
        normal.Normalize();
        if (face.Orientation() == TopAbs_REVERSED) {
            normal.Reverse();
        }
        gp_Vec start = wanted.Normalized() - normal * wanted.Normalized().Dot(normal);
        constexpr double kLeast = 0.05; // About 3 degrees. Below that, small bends would turn the fibers a lot.
        if (start.Magnitude() < kLeast) {
            return Out::Failure("The direction of 0 degrees points straight out of the surface. Choose another axis");
        }
        const double turn = degrees * std::numbers::pi / 180.0;
        start.Rotate(gp_Ax1(at, gp_Dir(normal)), turn);
        const double angle = alongU.AngleWithRef(start, normal); // From U to the fibers

        PlyPattern pattern;
        const auto flat = UnwrapFaces(surface, group, {{0, 0, 0}, {0, 0, 1}, {std::cos(angle), -std::sin(angle), 0}});
        if (!flat) {
            return Out::Failure(flat.error);
        }
        pattern.flat = flat.value;
        pattern.at = {at.X(), at.Y(), at.Z()};
        start.Normalize();
        pattern.fiber = {start.X(), start.Y(), start.Z()};
        for (const auto& line : SampleEdges(WrapShape(Border(UnwrapShape(flat.value.shape))))) {
            pattern.outline.emplace_back();
            for (const auto& p : line) {
                pattern.outline.back().push_back({p.x, p.y});
            }
        }
        return Out::Success(std::move(pattern));
    });
}

} // namespace spark3d::kernel
