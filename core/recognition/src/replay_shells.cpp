#include "design_replay.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Hollow parts: which faces are open and how thick the walls are.
namespace spark3d::recognition::replay {

using cadir::At;
using cadir::Kind;
using cadir::Text;
namespace param = document::param;

namespace {

constexpr std::size_t kMostOpenings = 24; // How many faces a shell is tried with

} // namespace

void Replay::OfferWall(FeatureNode f, const FlangePlace& place, const Wall& wall, std::vector<Candidate>& out) const {
    f.targetEdgeIds = {place.edgeId};
    f.parameters[param::kPosition] = AsNumber(place.position);
    if (std::abs(place.edgeLength - wall.width) < kSamePlace) {
        f.parameters[param::kExtent] = AsNumber(sheetmetal::FlangeWidth::Full);
        out.push_back({f});
        return;
    }
    // A cut may have taken away one end of the wall, or both.
    f.parameters[param::kExtent] = AsNumber(sheetmetal::FlangeWidth::Offsets);
    std::vector<double> starts{place.start};
    if (std::abs(place.end - place.start - wall.width) > kSamePlace) {
        starts = {place.start, place.end - wall.width, 0.0, place.edgeLength - wall.width, 0.5 * (place.edgeLength - wall.width)};
    }
    for (const double start : starts) {
        const double rest = place.edgeLength - wall.width - start;
        if (start < -kSamePlace || rest < -kSamePlace) {
            continue;
        }
        f.parameters[param::kStartOffset] = Clean(std::max(0.0, start));
        f.parameters[param::kEndOffset] = Clean(std::max(0.0, rest));
        f.parameters[param::kReliefWidth] = Clean(0.5 * rule_->thickness);
        f.parameters[param::kReliefDepth] = Clean(0.5 * rule_->thickness);
        for (const auto relief : {sheetmetal::BendReliefType::None, sheetmetal::BendReliefType::Rectangular, sheetmetal::BendReliefType::Round}) {
            f.parameters[param::kRelief] = AsNumber(relief);
            out.push_back({f});
        }
    }
}

void Replay::Shell(const Json& what) {
    const Json& thickness = At(what, "thickness");
    const auto wall = design_.Number(At(thickness, {"value", "value"}));
    const std::string side = Kind(At(thickness, {"value", "side"}));
    const Json& others = At(what, "faces");
    if (Kind(thickness) != "one_side" || !wall || (!side.empty() && side != "inside") ||
        (others.is_array() && !others.empty())) {
        throw Problem{"walls of this kind are not supported yet"};
    }
    FeatureNode base = Step(FeatureType::Shell, "Shell");
    base.parameters[param::kThickness] = -Clean(*wall); // Below zero the walls grow inwards.
    // The file names the open faces in a way that only its own program can follow. The finished
    // part has nothing left where they were.
    std::vector<std::string> open;
    const ShapeMap faces = SubShapes(Body(), TopAbs_FACE);
    for (const auto& face : Session().ListFaces(bodyId_)) {
        const auto inside = PointWellInside(TopoDS::Face(faces.FindKey(face.currentIndex + 1)), *wall);
        if (inside && DistanceToSurface(*inside, original_) > kSamePlace) {
            open.push_back(face.id);
        }
    }
    if (open.empty() || open.size() > kMostOpenings) {
        throw Problem{"its open faces could not be found"};
    }
    std::vector<Candidate> candidates;
    FeatureNode all = base;
    all.targetFaceIds = open;
    candidates.push_back({all});
    if (open.size() > 1) {
        for (const auto& id : open) {
            FeatureNode one = base;
            one.targetFaceIds = {id};
            candidates.push_back({one});
        }
    }
    if (isPartlyRead_) {
        // One of the walls may have a thickness of its own.
        for (const auto& [id, other] : OtherWalls(open, *wall)) {
            FeatureNode f = base;
            f.targetFaceIds = open;
            f.targetFaceIds.push_back(id);
            f.parameters[param::kOtherWalls] = 1.0;
            f.parameters[param::kOtherThickness] = Clean(other);
            candidates.push_back({f});
        }
    }
    AddOneOf(candidates, true, "the walls could not be made");
}

std::vector<std::pair<std::string, double>> Replay::OtherWalls(const EdgeIds& open, double usual) const {
    constexpr double kThickest = 4.0; // Times the usual thickness
    std::vector<std::pair<std::string, double>> out;
    const ShapeMap faces = SubShapes(original_, TopAbs_FACE);
    for (const auto& face : Session().ListFaces(bodyId_)) {
        if (face.info.surfaceType != kernel::FaceSurfaceType::Plane || std::find(open.begin(), open.end(), face.id) != open.end()) {
            continue;
        }
        const gp_Dir outwards = DirectionOf(face.info.normal);
        for (int i = 1; i <= faces.Extent() && out.size() < kMostOpenings; ++i) {
            const BRepAdaptor_Surface surface(TopoDS::Face(faces.FindKey(i)));
            if (surface.GetType() != GeomAbs_Plane || !AreParallel(surface.Plane().Axis().Direction(), outwards)) {
                continue;
            }
            const double behind = Along(outwards, PointOf(face.info.centroid)) - Along(outwards, surface.Plane().Location());
            const bool known = std::any_of(out.begin(), out.end(), [&](const auto& other) {
                return other.first == face.id && std::abs(other.second - behind) < kSamePlace;
            });
            if (behind > kSamePlace && behind < kThickest * usual && std::abs(behind - usual) > kSamePlace && !known) {
                out.emplace_back(face.id, behind);
            }
        }
    }
    return out;
}

std::optional<gp_Pnt> Replay::PointWellInside(const TopoDS_Face& face, double margin) {
    const BRepAdaptor_Surface surface(face);
    if (surface.GetType() != GeomAbs_Plane) {
        return std::nullopt;
    }
    const ShapeMap edges = SubShapes(face, TopAbs_EDGE);
    std::vector<TopoDS_Shape> border;
    for (int i = 1; i <= edges.Extent(); ++i) {
        border.push_back(edges.FindKey(i));
    }
    const TopoDS_Shape rim = MakeGroup(border);
    std::optional<gp_Pnt> best;
    double furthest = margin;
    constexpr int kSteps = 8;
    for (int i = 1; i < kSteps; ++i) {
        for (int j = 1; j < kSteps; ++j) {
            const double u = surface.FirstUParameter() + (surface.LastUParameter() - surface.FirstUParameter()) * i / kSteps;
            const double v = surface.FirstVParameter() + (surface.LastVParameter() - surface.FirstVParameter()) * j / kSteps;
            const gp_Pnt p = surface.Value(u, v);
            if (DistanceToSurface(p, face) > 1.0e-6) {
                continue;
            }
            if (const double distance = DistanceToSurface(p, rim); distance > furthest) {
                furthest = distance;
                best = p;
            }
        }
    }
    return best;
}

std::vector<std::string> Replay::SeedsOf(const Json& seeds) const {
    std::vector<std::string> out;
    if (Kind(seeds) == "bodies") {
        return out;
    }
    for (const auto& pick : Design::PicksOf(At(seeds, "features"))) {
        const auto it = made_.find(Text(*pick.target));
        if (it == made_.end()) {
            throw Problem{"it repeats a step that is not in the part"};
        }
        out.push_back(it->second);
    }
    if (Kind(seeds) != "features" || out.empty()) {
        throw Problem{"the file does not say what it repeats"};
    }
    return out;
}

} // namespace spark3d::recognition::replay
