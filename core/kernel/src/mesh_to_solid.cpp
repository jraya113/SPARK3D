#include "mesh_shape_parts.hpp"
#include "occt_helpers.hpp"

#include <BRepCheck_Analyzer.hxx>
#include <BRep_Builder.hxx>
#include <Geom_Line.hxx>
#include <Geom_Plane.hxx>
#include <Precision.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

// Makes a solid with flat and round faces from triangles.
namespace spark3d::kernel::mesh_parts {

namespace {

/// The outlines of all regions, with the corners that are left out because the outline runs
/// straight through them.
class Outlines {
public:
    Outlines(const ClosedMesh& mesh, const std::vector<Index>& regionOf, bool straighten)
        : mesh_(mesh), regionOf_(regionOf), left_(mesh.points.size(), 0) {
        if (straighten) {
            LeaveOutStraightCorners();
        }
    }

    [[nodiscard]] bool OnOutline(Index half) const {
        return regionOf_[half / 3] != regionOf_[mesh_.twins[half] / 3];
    }

    /// The half-edge that follows on the outline of the same region.
    [[nodiscard]] Index Following(Index half) const {
        Index next = ClosedMesh::Next(half);
        while (!OnOutline(next)) {
            next = ClosedMesh::Next(mesh_.twins[next]);
        }
        return next;
    }

    [[nodiscard]] bool IsLeftOut(Index point) const { return left_[point] != 0; }

private:
    void LeaveOutStraightCorners() {
        std::vector<Index> degree(mesh_.points.size(), 0);
        std::vector<Index> outgoing(mesh_.points.size(), kNone);
        for (Index half = 0; half < mesh_.twins.size(); ++half) {
            if (OnOutline(half)) {
                ++degree[mesh_.From(half)];
                outgoing[mesh_.From(half)] = half;
            }
        }
        // Each side of the outline gives one outgoing half-edge, so two regions meet at degree 2.
        for (Index p = 0; p < mesh_.points.size(); ++p) {
            if (degree[p] == 2) {
                const Index before = mesh_.twins[Following(mesh_.twins[outgoing[p]])];
                left_[p] = IsBetween(p, mesh_.From(before), mesh_.To(outgoing[p])) ? 1 : 0;
            }
        }
        // Many small bends add up, so check each run of left out corners against its two ends.
        std::vector<Index> run;
        for (Index half = 0; half < mesh_.twins.size(); ++half) {
            if (!OnOutline(half) || IsLeftOut(mesh_.From(half)) || !IsLeftOut(mesh_.To(half))) {
                continue;
            }
            run.clear();
            Index at = half;
            while (IsLeftOut(mesh_.To(at))) {
                run.push_back(mesh_.To(at));
                at = Following(at);
            }
            const Index start = mesh_.From(half);
            const Index end = mesh_.To(at);
            if (start == end || !std::all_of(run.begin(), run.end(), [&](Index p) { return IsBetween(p, start, end); })) {
                for (const Index p : run) {
                    left_[p] = 0;
                }
            }
        }
    }

    [[nodiscard]] bool IsBetween(Index p, Index start, Index end) const {
        const gp_Vec whole(mesh_.points[start], mesh_.points[end]);
        const gp_Vec part(mesh_.points[start], mesh_.points[p]);
        const double length = whole.Magnitude();
        return length > mesh_.tolerance && part.Dot(whole) > 0.0 && part.Dot(whole) < length * length &&
               part.Crossed(whole).Magnitude() <= mesh_.Flatness() * length;
    }

    const ClosedMesh& mesh_;
    const std::vector<Index>& regionOf_;
    std::vector<char> left_;
};

/// Builds faces that share their edges and corners.
class SolidBuilder {
public:
    SolidBuilder(const ClosedMesh& mesh, const std::vector<FlatRegion>& regions, const std::vector<Index>& regionOf)
        : mesh_(mesh), regions_(regions), regionOf_(regionOf), tolerances_(mesh.points.size(), Precision::Confusion()) {
        // A corner has to reach every plane that it lies on.
        for (Index half = 0; half < mesh.twins.size(); ++half) {
            const FlatRegion& region = regions[regionOf[half / 3]];
            const Index p = mesh.From(half);
            const double away = std::abs(gp_Vec(region.origin, mesh.points[p]).Dot(region.normal));
            tolerances_[p] = std::max(tolerances_[p], 1.01 * away);
        }
    }

    /// Null when the outlines do not form proper faces.
    [[nodiscard]] TopoDS_Shape Build(const std::vector<int>& owners, bool straighten) {
        const Outlines outlines(mesh_, regionOf_, straighten);
        vertices_.assign(mesh_.points.size(), TopoDS_Vertex());
        edges_.clear();
        std::vector<TopoDS_Shell> shells(owners.size());
        for (auto& shell : shells) {
            builder_.MakeShell(shell);
        }
        auto& faces = faces_;
        faces.assign(regions_.size(), TopoDS_Face());
        for (std::size_t i = 0; i < regions_.size(); ++i) {
            const FlatRegion& region = regions_[i];
            builder_.MakeFace(faces[i], new Geom_Plane(region.origin, gp_Dir(region.normal)), Precision::Confusion());
        }
        std::vector<char> used(mesh_.twins.size(), 0);
        for (Index half = 0; half < mesh_.twins.size(); ++half) {
            if (used[half] == 0 && outlines.OnOutline(half) && !AddOutline(half, outlines, used, faces[regionOf_[half / 3]])) {
                return {};
            }
        }
        for (const auto& [ends, edge] : edges_) {
            if (edge.uses != 2) {
                return {};
            }
        }
        for (std::size_t i = 0; i < regions_.size(); ++i) {
            builder_.Add(shells[static_cast<std::size_t>(regions_[i].part)], faces[i]);
        }

        std::vector<TopoDS_Solid> solids(owners.size());
        for (std::size_t part = 0; part < owners.size(); ++part) {
            shells[part].Closed(true);
            if (owners[part] < 0) {
                builder_.MakeSolid(solids[part]);
                builder_.Add(solids[part], shells[part]);
            }
        }
        std::vector<TopoDS_Solid> found;
        for (std::size_t part = 0; part < owners.size(); ++part) {
            if (owners[part] >= 0) {
                builder_.Add(solids[static_cast<std::size_t>(owners[part])], shells[part]);
            }
        }
        for (const auto& solid : solids) {
            if (!solid.IsNull()) {
                found.push_back(solid);
            }
        }
        if (found.size() == 1) {
            return found.front();
        }
        TopoDS_Compound all;
        builder_.MakeCompound(all);
        for (const auto& solid : found) {
            builder_.Add(all, solid);
        }
        return all;
    }

    /// The face of each region, from the last call of Build.
    [[nodiscard]] const std::vector<TopoDS_Face>& Faces() const { return faces_; }

private:
    struct SharedEdge {
        TopoDS_Edge edge;
        int uses = 0;
    };

    /// Follows one outline and adds it to the face. An outline that touches itself becomes several
    /// wires that each pass a corner only once.
    bool AddOutline(Index first, const Outlines& outlines, std::vector<char>& used, TopoDS_Face& face) {
        std::vector<Index> loop;
        std::unordered_map<Index, std::size_t> places;
        Index half = first;
        do {
            used[half] = 1;
            const Index p = mesh_.From(half);
            if (!outlines.IsLeftOut(p)) {
                if (const auto seen = places.find(p); seen != places.end()) {
                    const std::vector<Index> inner(loop.begin() + static_cast<std::ptrdiff_t>(seen->second), loop.end());
                    if (!AddWire(inner, face)) {
                        return false;
                    }
                    for (std::size_t i = seen->second; i < loop.size(); ++i) {
                        places.erase(loop[i]);
                    }
                    loop.resize(loop.size() - inner.size());
                }
                places[p] = loop.size();
                loop.push_back(p);
            }
            half = outlines.Following(half);
        } while (half != first);
        return AddWire(loop, face);
    }

    bool AddWire(const std::vector<Index>& loop, TopoDS_Face& face) {
        if (loop.size() < 3) {
            return false;
        }
        TopoDS_Wire wire;
        builder_.MakeWire(wire);
        for (std::size_t i = 0; i < loop.size(); ++i) {
            const Index from = loop[i];
            const Index to = loop[(i + 1) % loop.size()];
            SharedEdge& shared = edges_[SideKey(from, to)];
            if (shared.uses == 0) {
                shared.edge = MakeEdge(from, to);
                builder_.Add(wire, shared.edge);
            } else {
                builder_.Add(wire, shared.edge.Reversed());
            }
            ++shared.uses;
        }
        wire.Closed(true);
        builder_.Add(face, wire);
        return true;
    }

    TopoDS_Edge MakeEdge(Index from, Index to) {
        const gp_Vec along(mesh_.points[from], mesh_.points[to]);
        TopoDS_Edge edge;
        builder_.MakeEdge(edge, new Geom_Line(mesh_.points[from], gp_Dir(along)),
                          std::max(tolerances_[from], tolerances_[to]));
        builder_.Add(edge, Vertex(from).Oriented(TopAbs_FORWARD));
        builder_.Add(edge, Vertex(to).Oriented(TopAbs_REVERSED));
        builder_.Range(edge, 0.0, along.Magnitude());
        return edge;
    }

    const TopoDS_Vertex& Vertex(Index p) {
        if (vertices_[p].IsNull()) {
            builder_.MakeVertex(vertices_[p], mesh_.points[p], tolerances_[p]);
        }
        return vertices_[p];
    }

    const ClosedMesh& mesh_;
    const std::vector<FlatRegion>& regions_;
    const std::vector<Index>& regionOf_;
    std::vector<double> tolerances_;
    std::vector<TopoDS_Vertex> vertices_;
    std::vector<TopoDS_Face> faces_;
    std::unordered_map<std::uint64_t, SharedEdge> edges_;
    BRep_Builder builder_;
};

/// The solid with exact round faces where the mesh has some. Null when there are none, or when none
/// of them can be used.
TopoDS_Shape RoundedSolid(const ClosedMesh& mesh, std::vector<FlatRegion> flats, std::vector<Index> flatOf,
                          const std::vector<int>& owners, std::size_t maxFaces) {
    auto rounds = FindRoundRegions(mesh, flats, flatOf);
    constexpr int kRounds = 12;
    for (int round = 0; round < kRounds && !rounds.empty(); ++round) {
        std::vector<Index> origin;
        const auto regions = Mix(flats, flatOf, rounds, origin);
        const std::size_t flatCount = regions.flats.size();
        if (flatCount + rounds.size() > maxFaces) {
            return {};
        }
        auto built = BuildRoundSolid(mesh, regions, owners, {RoundTolerance(mesh)});
        if (!built.shape.IsNull()) {
            return built.shape;
        }
        // Round faces that do not work go back to their facets. So do those beside a flat face that
        // does not work, and only then the flat face itself.
        std::vector<char> drop(built.bad.begin() + static_cast<std::ptrdiff_t>(flatCount), built.bad.end());
        const auto any = [](const std::vector<char>& list) { return std::any_of(list.begin(), list.end(), [](char c) { return c != 0; }); };
        if (!any(built.bad)) {
            return {};
        }
        if (!any(drop)) {
            for (Index half = 0; half < mesh.twins.size(); ++half) {
                const Index here = regions.regionOf[half / 3];
                const Index there = regions.regionOf[mesh.twins[half] / 3];
                if (here < flatCount && there >= flatCount && built.bad[here] != 0) {
                    drop[there - flatCount] = 1;
                }
            }
        }
        if (any(drop)) {
            std::size_t kept = 0;
            for (std::size_t i = 0; i < rounds.size(); ++i) {
                if (drop[i] == 0) {
                    std::swap(rounds[kept++], rounds[i]);
                }
            }
            rounds.resize(kept);
            continue;
        }
        std::vector<char> bad(flats.size(), 0);
        for (std::size_t i = 0; i < flatCount; ++i) {
            bad[origin[i]] = built.bad[i];
        }
        if (!TakeApart(mesh, bad, flats, flatOf)) {
            return {};
        }
    }
    return {};
}

/// The solid of a mesh whose sizes are only right up to `tolerance`
Result<Shape> SolidWithTolerance(const Triangles& in, double tolerance, std::size_t maxFaces, ClosedGaps* closed) {
    using Out = Result<Shape>;
    ClosedMesh mesh;
    if (auto reason = JoinIntoClosedMesh(in, tolerance, closed, mesh); !reason.empty()) {
        return Out::Failure(std::move(reason));
    }
    const auto owners = FindCavities(mesh);

    std::vector<Index> regionOf;
    auto regions = FindFlatRegions(mesh, regionOf);
    if (const TopoDS_Shape rounded = RoundedSolid(mesh, regions, regionOf, owners, maxFaces); !rounded.IsNull()) {
        return Out::Success(WrapShape(rounded));
    }
    // On a slightly bent surface, the outline of a flat region can come too close to itself. Such a
    // region goes back to its triangles, which can make its neighbours fail in turn.
    constexpr int kRounds = 4;
    for (int round = 0; round < kRounds; ++round) {
        if (regions.size() > maxFaces) {
            return Out::Failure("The solid would have " + std::to_string(regions.size()) + " faces, and the limit is " +
                                std::to_string(maxFaces));
        }
        SolidBuilder builder(mesh, regions, regionOf);
        std::vector<char> bad(regions.size(), 0);
        for (const bool straighten : {true, false}) {
            const TopoDS_Shape solid = builder.Build(owners, straighten);
            if (solid.IsNull()) {
                continue;
            }
            const BRepCheck_Analyzer check(solid, true);
            if (check.IsValid()) {
                return Out::Success(WrapShape(solid));
            }
            const auto& faces = builder.Faces();
            for (std::size_t i = 0; i < faces.size(); ++i) {
                bad[i] = bad[i] != 0 || !check.IsValid(faces[i]) ? 1 : 0;
            }
        }
        if (!TakeApart(mesh, bad, regions, regionOf)) {
            break;
        }
    }
    return Out::Failure("The surface of the mesh touches or crosses itself");
}

bool HasGaps(const Triangles& in, double tolerance) {
    ClosedMesh mesh;
    mesh.corners = JoinTriangles(in, tolerance, mesh.points);
    DropRepeatedTriangles(mesh.corners);
    return FindTwins(mesh).open > 0;
}

} // namespace

MixedRegions Mix(const std::vector<FlatRegion>& flats, const std::vector<Index>& flatOf, const std::vector<RoundRegion>& rounds,
                 std::vector<Index>& origin) {
    MixedRegions out;
    std::vector<Index> places(flats.size(), kNone);
    for (std::size_t i = 0; i < rounds.size(); ++i) {
        for (const Index facet : rounds[i].facets) {
            places[facet] = static_cast<Index>(i);
        }
    }
    origin.clear();
    const std::vector<Index> roundOf = places;
    for (Index f = 0; f < flats.size(); ++f) {
        if (roundOf[f] == kNone) {
            places[f] = static_cast<Index>(out.flats.size());
            out.flats.push_back(flats[f]);
            origin.push_back(f);
        }
    }
    out.rounds = rounds;
    out.regionOf.reserve(flatOf.size());
    for (const Index f : flatOf) {
        out.regionOf.push_back(places[f] + (roundOf[f] == kNone ? 0 : static_cast<Index>(out.flats.size())));
    }
    return out;
}

} // namespace spark3d::kernel::mesh_parts

namespace spark3d::kernel {

using namespace mesh_parts;

bool HasValidCorners(const Triangles& mesh) {
    return !mesh.corners.empty() && mesh.points.size() < kNone / 4 && mesh.corners.size() < kNone / 4 &&
           std::all_of(mesh.corners.begin(), mesh.corners.end(), [&mesh](const auto& t) {
               return std::all_of(t.begin(), t.end(), [&mesh](Index i) { return i < mesh.points.size(); });
           });
}

Result<Shape> SolidFromMesh(const Triangles& in, std::size_t maxFaces, ClosedGaps* closed) {
    using Out = Result<Shape>;
    if (closed) {
        *closed = {};
    }
    if (!HasValidCorners(in)) {
        return Out::Failure("The mesh has no triangles, or a triangle without a corner");
    }
    return Guarded("The mesh could not be turned into a solid", [&]() {
        // Programs that cut meshes leave tiny triangles behind, which fold over once they are
        // rounded. Joining corners that lie a little further apart takes those out. It also joins
        // seams that do not quite meet, so new triangles for a gap are the last thing to try.
        const double rounding = RoundingOf(in.points);
        auto result = Out::Failure({});
        for (const bool closeGaps : {false, true}) {
            auto first = Out::Failure({});
            for (const double wider : {1.0, 8.0, 64.0}) {
                ClosedGaps gaps;
                auto next = SolidWithTolerance(in, wider * rounding, maxFaces, closeGaps ? &gaps : nullptr);
                if (next) {
                    if (closed) {
                        *closed = gaps;
                    }
                    return next;
                }
                if (wider == 1.0) {
                    first = std::move(next);
                }
            }
            result = std::move(first);
            if (!closed || !HasGaps(in, rounding)) {
                break;
            }
        }
        return result;
    });
}

} // namespace spark3d::kernel
