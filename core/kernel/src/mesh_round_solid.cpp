#include "mesh_round.hpp"

#include "round_solid_parts.hpp"

#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <BRepLib.hxx>
#include <GProp_GProps.hxx>
#include <Geom_Circle.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

// Builds solids whose round parts are exact faces, from a mesh and the surfaces found in it.
namespace spark3d::kernel::round_solid {

RoundSolid RoundBuilder::Run() {
    FindRuns();
    PlaceCorners();
    for (auto& run : runs_) {
        bool made = false;
        try {
            made = MakeCurve(run);
        } catch (const Standard_Failure&) { // Places too close to each other for a curve
        }
        if (!made) {
            MarkBad(run);
        }
    }
    if (IsAnyBad()) {
        return {TopoDS_Shape(), bad_, {}};
    }
    FindLoops();
    std::vector<std::optional<Layout>> layouts(regions_.rounds.size());
    for (std::size_t i = 0; i < regions_.rounds.size(); ++i) {
        layouts[i] = Plan(i);
        if (!layouts[i]) {
            bad_[flatCount_ + i] = 1;
        }
    }
    if (IsAnyBad()) {
        return {TopoDS_Shape(), bad_, {}};
    }
    for (auto& run : runs_) {
        Cut(run);
    }
    std::vector<TopoDS_Face> faces;
    for (std::size_t i = 0; i < flatCount_; ++i) {
        faces.push_back(FlatFace(i));
    }
    for (std::size_t i = 0; i < regions_.rounds.size(); ++i) {
        try {
            faces.push_back(RoundFace(i, *layouts[i]));
        } catch (const Standard_Failure&) { // An outline too small to lay out. Its facets still work.
            bad_[flatCount_ + i] = 1;
        }
    }
    if (IsAnyBad()) {
        return {TopoDS_Shape(), bad_, {}};
    }
    const TopoDS_Shape solid = Assemble(faces);
    BRepLib::UpdateTolerances(solid);
    CheckAreas(faces);
    const BRepCheck_Analyzer check(solid, true);
    for (std::size_t i = 0; i < faces.size(); ++i) {
        if (!check.IsValid(faces[i])) {
            bad_[i] = 1;
        }
    }
    if (IsAnyBad() || !check.IsValid()) {
        return {TopoDS_Shape(), bad_, {}};
    }
    BRepLib::EncodeRegularity(solid);
    return {solid, {}, std::move(faces)};
}

bool RoundBuilder::IsPlain(const std::array<Index, 2>& regions) const {
    const bool sides = accuracy_.straightFacets && IsRound(regions[0]) != IsRound(regions[1]);
    return sides || std::any_of(regions.begin(), regions.end(), [this](Index r) { return IsRound(r) && regions_.rounds[r - flatCount_].plain; });
}

void RoundBuilder::MarkBad(const SharedRun& run) {
    // Between two flat faces, both are bad: without a line between them, neither has an outline.
    const bool flat = !IsRound(run.regions[0]) && !IsRound(run.regions[1]);
    for (const Index r : run.regions) {
        bad_[r] = flat || IsRound(r) || bad_[r] != 0 ? 1 : 0;
    }
}

std::optional<std::pair<Handle(Geom_Curve), double>> RoundBuilder::CircleThrough(const std::vector<gp_Pnt>& points, bool closed) const {
    const std::size_t n = points.size();
    if (n < 3) {
        return std::nullopt;
    }
    const gp_Pnt a = points.front();
    const gp_Pnt b = points[closed ? n / 3 : (n - 1) / 2];
    const gp_Pnt c = points[closed ? 2 * n / 3 : n - 1];
    gp_Vec normal = gp_Vec(a, b).Crossed(gp_Vec(b, c));
    if (!(normal.Magnitude() > 1.0e-9 * a.Distance(b) * b.Distance(c))) {
        return std::nullopt;
    }
    normal.Normalize();
    const gp_Vec u(a, b);
    const gp_Vec v(a, c);
    const gp_Vec w = u.Crossed(v);
    const gp_Vec to = (w.Crossed(u) * v.SquareMagnitude() + v.Crossed(w) * u.SquareMagnitude()) / (2.0 * w.SquareMagnitude());
    const gp_Pnt middle = a.Translated(to);
    const double radius = to.Magnitude();
    const bool fits = std::all_of(points.begin(), points.end(), [&](const gp_Pnt& p) {
        const gp_Vec from(middle, p);
        return std::abs(from.Magnitude() - radius) <= tolerance_ && std::abs(from.Dot(normal)) <= tolerance_;
    });
    if (!fits) {
        return std::nullopt;
    }
    const gp_Ax2 place(middle, gp_Dir(normal), gp_Dir(gp_Vec(middle, a)));
    const gp_Vec end(middle, points.back());
    const double last = std::atan2(end.Dot(gp_Vec(place.YDirection())), end.Dot(gp_Vec(place.XDirection())));
    return std::pair<Handle(Geom_Curve), double>{new Geom_Circle(place, radius), last <= 0.0 ? last + kTurn : last};
}

TopoDS_Shape RoundBuilder::Assemble(const std::vector<TopoDS_Face>& faces) const {
    std::vector<int> partOf(faces.size(), 0);
    for (std::size_t t = 0; t < regions_.regionOf.size(); ++t) {
        partOf[regions_.regionOf[t]] = mesh_.parts[t];
    }
    std::vector<TopoDS_Shell> shells(owners_.size());
    for (auto& shell : shells) {
        builder_.MakeShell(shell);
    }
    for (std::size_t i = 0; i < faces.size(); ++i) {
        builder_.Add(shells[static_cast<std::size_t>(partOf[i])], faces[i]);
    }
    std::vector<TopoDS_Solid> solids(owners_.size());
    for (std::size_t part = 0; part < owners_.size(); ++part) {
        shells[part].Closed(true);
        if (owners_[part] < 0) {
            builder_.MakeSolid(solids[part]);
            builder_.Add(solids[part], shells[part]);
        }
    }
    for (std::size_t part = 0; part < owners_.size(); ++part) {
        if (owners_[part] >= 0) {
            builder_.Add(solids[static_cast<std::size_t>(owners_[part])], shells[part]);
        }
    }
    std::erase_if(solids, [](const TopoDS_Solid& solid) { return solid.IsNull(); });
    if (solids.size() == 1) {
        return solids.front();
    }
    TopoDS_Compound all;
    builder_.MakeCompound(all);
    for (const auto& solid : solids) {
        builder_.Add(all, solid);
    }
    return all;
}

void RoundBuilder::CheckAreas(const std::vector<TopoDS_Face>& faces) {
    std::vector<double> areas(faces.size(), 0.0);
    for (Index t = 0; t < mesh_.corners.size(); ++t) {
        areas[regions_.regionOf[t]] += mesh_.AreaVector(t).Magnitude();
    }
    for (std::size_t i = flatCount_; i < faces.size(); ++i) {
        GProp_GProps properties;
        BRepGProp::SurfaceProperties(faces[i], properties);
        const double ratio = properties.Mass() / areas[i];
        if (!(ratio > accuracy_.leastArea && ratio < accuracy_.mostArea)) {
            bad_[i] = 1;
        }
    }
}

} // namespace spark3d::kernel::round_solid

namespace spark3d::kernel {

using namespace round_solid;

RoundSolid BuildRoundSolid(const ClosedMesh& mesh, const MixedRegions& regions, const std::vector<int>& owners,
                           const RoundAccuracy& accuracy) {
    return RoundBuilder(mesh, regions, owners, accuracy).Run();
}

} // namespace spark3d::kernel
