#include "design_replay.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <TopoDS.hxx>
#include <gp_Lin.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Flanges of a replayed sheet metal part.
namespace spark3d::recognition::replay {

using cadir::At;
using cadir::Kind;
using cadir::Text;
namespace param = document::param;

namespace {

constexpr double kLongestStrip = 15.0; // That a sheet gets on the way to a bend, times its thickness

} // namespace

void Replay::SheetMetal(const Json& what) {
    const Json& kind = At(what, "kind");
    if (Kind(kind) == "apply_rule") {
        rule_ = design_.SheetRuleOf(Text(At(kind, {"value", "rule"})));
        if (!rule_) {
            throw Problem{"the file does not say how thick the sheet is"};
        }
        return;
    }
    if (Kind(kind) == "wall" && rule_ && Kind(At(kind, {"value", "profile", "picks"})) == "named") {
        lastSketch_ = SketchOf(Design::PicksOf(At(kind, {"value", "profile"})));
        BaseFlange(std::nullopt);
        return;
    }
    const std::string native = Text(At(kind, "value"));
    const auto size = [&](const char* name) { return design_.Number(At(what, {"native_options", name, "value"})); };
    if (native == "sldprt:base_flange" && rule_) {
        BaseFlange(size("sldprt:D2"));
    } else if (native == "sldprt:edge_flange" && rule_) {
        EdgeFlange(size("sldprt:D7"), size("sldprt:D4"));
    } else {
        throw Problem{"sheet metal steps of this kind are not supported yet"};
    }
}

void Replay::SetRule(FeatureNode& f) const {
    f.parameters[param::kThickness] = Clean(rule_->thickness);
    f.parameters[param::kBendRadius] = Clean(rule_->radius);
    if (rule_->kFactor) {
        f.parameters[param::kKFactor] = *rule_->kFactor;
    }
}

void Replay::BaseFlange(std::optional<double> width) {
    if (HasBody()) {
        throw Problem{"flat pieces that are added later are not supported yet"};
    }
    if (lastSketch_.empty()) {
        throw Problem{"the file does not say which sketch it uses"};
    }
    const auto sketch = Sketch(lastSketch_);
    const auto drawn = Session().GetFeature(sketch.feature);
    std::vector<Candidate> candidates;
    if (document::ProfileFaces(*drawn->sketch, sketch.plane, {})) {
        FeatureNode f = Step(FeatureType::SheetMetalFace, "Face");
        f.referenceFeatureId = sketch.feature;
        SetRule(f);
        for (const double flipped : {0.0, 1.0}) {
            f.parameters[param::kFlipped] = flipped;
            candidates.push_back({f});
        }
        AddOneOf(candidates, true, "the sheet could not be made");
        return;
    }
    FeatureNode f = Step(FeatureType::SheetMetalContour, "Contour Flange");
    f.referenceFeatureId = sketch.feature;
    SetRule(f);
    f.parameters[param::kSymmetric] = 1.0;

    // The widest sheet that is possible shows how far the finished part really goes.
    const auto ahead = SheetEnds(sketch, true);
    const auto behind = SheetEnds(sketch, false);
    double farthest = width.value_or(0.0);
    for (const auto* ends : {&ahead, &behind}) {
        farthest = ends->empty() ? farthest : std::max(farthest, *std::max_element(ends->begin(), ends->end()));
    }
    if (farthest <= 0.0) {
        throw Problem{"its width could not be found"};
    }
    f.parameters[param::kWidth] = Clean(2.0 * farthest);
    double most = 0.0;
    double side = 0.0;
    Extent reach;
    const gp_Dir normal = DirectionOf(sketch.plane.normal);
    for (const auto which : {sheetmetal::SheetSide::Left, sheetmetal::SheetSide::Right}) {
        f.parameters[param::kSide] = AsNumber(which);
        if (!Add({f}, std::nullopt)) {
            continue;
        }
        const TopoDS_Shape shared = Common(Body(), original_);
        TakeBack(1);
        const double volume = shared.IsNull() ? 0.0 : VolumeOf(shared);
        if (volume > most) {
            most = volume;
            side = AsNumber(which);
            const double zero = Along(normal, PointOf(sketch.plane.origin));
            const Extent extent = ExtentAlong(shared, normal);
            reach = {extent.low - zero, extent.high - zero};
        }
    }
    if (most <= 0.0) {
        throw Problem{"the sheet could not be made"};
    }
    f.parameters[param::kSide] = side;
    f.parameters[param::kWidth] = Clean(2.0 * farthest);
    std::vector<double> flat;
    if (!width && Add({f}, std::nullopt)) {
        flat = FlatEnds(sketch);
        TakeBack(1);
    }
    for (const double high : EndsNear(ahead, reach.high, flat)) {
        for (const double low : EndsNear(behind, -reach.low, flat)) {
            const bool symmetric = std::abs(high - low) < kSamePlace;
            if (!symmetric && high > 0.0 && low > 0.0) {
                continue;
            }
            f.parameters[param::kSymmetric] = symmetric ? 1.0 : 0.0;
            f.parameters[param::kFlipped] = high > 0.0 ? 0.0 : 1.0;
            f.parameters[param::kWidth] = Clean(width.value_or(high + low));
            if (high + low > 0.0) {
                candidates.push_back({f});
            }
        }
    }
    if (candidates.empty()) {
        throw Problem{"its width could not be found"};
    }
    otherSheets_ = candidates.size() - 1 > sheet_;
    AddOneOf({candidates[std::min(sheet_, candidates.size() - 1)]}, false, "the sheet could not be made");
}

std::vector<double> Replay::EndsNear(std::vector<double> ends, double reach, const std::vector<double>& flat) const {
    if (reach < kSamePlace) {
        return {0.0};
    }
    const double around = rule_->radius + rule_->thickness + kSamePlace;
    const auto isFlat = [&](double end) {
        return end < reach - kSamePlace && end > reach - kLongestStrip * rule_->thickness &&
               std::any_of(flat.begin(), flat.end(), [&](double other) { return std::abs(end - other) < kSamePlace; });
    };
    std::erase_if(ends, [&](double end) { return std::abs(end - reach) > around && !isFlat(end); });
    std::sort(ends.begin(), ends.end(), [&](double a, double b) {
        if (isFlat(a) != isFlat(b)) {
            return isFlat(a);
        }
        const bool aBefore = a < reach - kSamePlace;
        const bool bBefore = b < reach - kSamePlace;
        return aBefore != bBefore ? bBefore : std::abs(a - reach) < std::abs(b - reach);
    });
    return ends;
}

std::vector<double> Replay::FlatEnds(const PlacedSketch& sketch) const {
    std::vector<double> out;
    const gp_Dir normal = DirectionOf(sketch.plane.normal);
    const TopoDS_Shape body = Body();
    const ShapeMap faces = SubShapes(original_, TopAbs_FACE);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face face = TopoDS::Face(faces.FindKey(i));
        const BRepAdaptor_Surface surface(face);
        if (surface.GetType() != GeomAbs_Plane || !AreParallel(surface.Plane().Axis().Direction(), normal)) {
            continue;
        }
        const double length = Along(normal, surface.Plane().Location()) - Along(normal, PointOf(sketch.plane.origin));
        const auto outwards = NormalAt(face, surface.Plane().Location());
        if (!outwards || length * outwards->Dot(normal) <= 0.0) {
            continue;
        }
        const TopoDS_Shape shared = SectionWith(body, face);
        if (!shared.IsNull() && AreaOf(shared) > 0.99 * AreaOf(face)) {
            out.push_back(std::abs(length));
        }
    }
    return out;
}

std::vector<double> Replay::SheetEnds(const PlacedSketch& sketch, bool ahead) const {
    std::vector<double> out = LengthsIn(sketch, ahead);
    const gp_Dir way = ahead ? DirectionOf(sketch.plane.normal) : DirectionOf(sketch.plane.normal).Reversed();
    for (const auto& bend : BendsIn(original_, rule_->radius)) {
        const double length = Along(way, bend.axis.Location()) - Along(way, PointOf(sketch.plane.origin));
        if (ArePerpendicular(bend.axis.Direction(), way) && length > kSamePlace &&
            std::none_of(out.begin(), out.end(), [&](double other) { return std::abs(other - length) < kSamePlace; })) {
            out.push_back(length);
        }
    }
    return out;
}

Replay::Wall Replay::WallOf(const std::string& id) const {
    const auto drawn = design_.SketchOf(id);
    std::vector<TopoDS_Shape> lines;
    const cadir::Curve* foot = nullptr;
    if (drawn && drawn->whole) {
        for (const auto& curve : drawn->curves) {
            if (!curve.construction) {
                lines.push_back(curve.edge);
                if (BRepAdaptor_Curve(curve.edge).GetType() != GeomAbs_Line) {
                    throw Problem{"walls with round outlines are not supported yet"};
                }
            }
        }
        for (const auto& curve : drawn->curves) { // The foot of the wall lies on the axis of the sketch.
            const gp_Pnt a = PointOn(curve.edge, 0.0);
            const gp_Pnt b = PointOn(curve.edge, 1.0);
            const gp_Lin axis(drawn->origin, drawn->x);
            if (!curve.construction && axis.Distance(a) < kSamePlace && axis.Distance(b) < kSamePlace) {
                foot = &curve;
            }
        }
    }
    if (lines.size() != 4 || foot == nullptr) {
        throw Problem{"walls that are not rectangular are not supported yet"};
    }
    const TopoDS_Shape outline = MakeGroup(lines);
    const gp_Dir up = drawn->normal.Crossed(drawn->x);
    const Wall wall{ExtentAlong(outline, drawn->x).Length(), ExtentAlong(outline, up).Length()};
    if (std::abs(PointOn(foot->edge, 0.0).Distance(PointOn(foot->edge, 1.0)) - wall.width) > kSamePlace) {
        throw Problem{"walls that are not rectangular are not supported yet"};
    }
    return wall;
}

void Replay::EdgeFlange(std::optional<double> height, std::optional<double> angle) {
    if (!HasBody()) {
        throw Problem{"there is no sheet to add it to"};
    }
    if (nextSketches_.empty()) {
        throw Problem{"the file does not show its walls"};
    }
    const double turn = angle.value_or(0.5 * std::numbers::pi);
    std::vector<Wall> walls;
    for (const auto& id : nextSketches_) {
        walls.push_back(WallOf(id));
    }
    // The widest ones have the fewest edges that they fit on.
    std::sort(walls.begin(), walls.end(), [](const Wall& a, const Wall& b) { return a.width > b.width; });
    FeatureNode f = Step(FeatureType::SheetMetalFlange, "Flange");
    f.parameters[param::kBendRadius] = Clean(rule_->radius);
    f.parameters[param::kAngleDeg] = Clean(turn * kDegrees);
    const auto bends = BendsIn(original_, rule_->radius);
    const std::string name = f.name;
    const auto places = [&](const Wall& wall) {
        auto found = FlangePlacesOn(Body(), Session().ListEdges(bodyId_), bends, rule_->thickness, rule_->radius, turn);
        std::erase_if(found, [&](const FlangePlace& p) {
            return p.extension > 0.0 || wall.width > p.edgeLength + kSamePlace || p.end - p.start > wall.width + 0.01;
        });
        std::stable_sort(found.begin(), found.end(), [&](const auto& a, const auto& b) {
            return wall.width - a.end + a.start < wall.width - b.end + b.start - kSamePlace;
        });
        return found;
    };
    const auto lengthOf = [&](const Wall& wall) { return Clean(height ? *height : wall.height + rule_->thickness); };

    // Walls along whole edges are made in one go, because they share the corners between them.
    std::vector<std::string> whole;
    std::vector<std::size_t> which;
    sheetmetal::BendPosition position{};
    for (std::size_t i = 0; i < walls.size(); ++i) {
        for (const auto& p : places(walls[i])) {
            if (std::abs(p.edgeLength - walls[i].width) < kSamePlace && (whole.empty() || p.position == position) &&
                std::abs(lengthOf(walls[i]) - lengthOf(walls[which.empty() ? i : which.front()])) < kSamePlace &&
                std::find(whole.begin(), whole.end(), p.edgeId) == whole.end()) {
                position = p.position;
                whole.push_back(p.edgeId);
                which.push_back(i);
                break;
            }
        }
    }
    bool isFirst = true;
    if (whole.size() > 1) {
        f.targetEdgeIds = whole;
        f.parameters[param::kLength] = lengthOf(walls[which.front()]);
        f.parameters[param::kPosition] = AsNumber(position);
        f.parameters[param::kExtent] = AsNumber(sheetmetal::FlangeWidth::Full);
        if (Add({f}, std::nullopt)) {
            for (auto i = which.rbegin(); i != which.rend(); ++i) {
                walls.erase(walls.begin() + static_cast<std::ptrdiff_t>(*i));
            }
            isFirst = false;
        }
        f.targetEdgeIds.clear();
    }
    int number = 1;
    for (const Wall& wall : walls) {
        if (!isFirst) {
            f = Again(f, name + " (" + std::to_string(++number) + ")");
        }
        isFirst = false;
        f.parameters[param::kLength] = lengthOf(wall);
        auto found = places(wall);
        if (found.empty() && Extend(wall, bends, turn, name)) {
            found = places(wall);
        }
        if (found.empty()) {
            throw Problem{"the edge of a wall could not be found"};
        }
        std::vector<Candidate> candidates;
        for (const auto& place : found) {
            if (found.front().end - found.front().start > place.end - place.start + kSamePlace) {
                break;
            }
            OfferWall(f, place, wall, candidates);
        }
        AddOneOf(candidates, true, "a wall could not be made");
    }
}

bool Replay::Extend(const Wall& wall, const std::vector<SheetBend>& bends, double turn, const std::string& name) {
    const auto places = FlangePlacesOn(Body(), Session().ListEdges(bodyId_), bends, rule_->thickness, rule_->radius, turn);
    const FlangePlace* best = nullptr;
    for (const auto& p : places) {
        const bool fits = p.extension > 0.0 && wall.width < p.edgeLength + kSamePlace && p.end - p.start < wall.width + 0.01;
        if (fits && (!best || p.end - p.start > best->end - best->start + kSamePlace)) {
            best = &p;
        }
    }
    if (!best) {
        return false;
    }
    const gp_Vec along(best->way);
    const gp_Vec outwards(best->out);
    const gp_Vec down = gp_Vec(best->up).Reversed();
    const auto strip = [&](double from, double until) {
        const gp_Pnt first = best->corner.Translated(along * from);
        const std::array corners{first, first.Translated(along * (until - from)),
                                 first.Translated(along * (until - from) + outwards * best->extension),
                                 first.Translated(outwards * best->extension)};
        std::vector<TopoDS_Edge> out;
        for (std::size_t i = 0; i < corners.size(); ++i) {
            out.push_back(BRepBuilderAPI_MakeEdge(corners[i], corners[(i + 1) % corners.size()]).Edge());
        }
        return out;
    };
    // What the finished part has between the edge and the bend.
    double from = best->start;
    double until = best->end;
    BRepBuilderAPI_MakeWire wire;
    for (const auto& edge : strip(0.0, best->edgeLength)) {
        wire.Add(edge);
    }
    const TopoDS_Shape block = Extruded(BRepBuilderAPI_MakeFace(wire.Wire(), true).Face(), gp_Dir(down), rule_->thickness);
    const TopoDS_Shape left = Common(original_, block);
    const double zero = Along(best->way, best->corner);
    for (const auto& piece : left.IsNull() ? std::vector<TopoDS_Shape>() : SolidsIn(left)) {
        const Extent extent = ExtentAlong(piece, best->way);
        if (extent.high - zero > best->start && extent.low - zero < best->end) {
            from = std::min(from, extent.low - zero);
            until = std::max(until, extent.high - zero);
        }
    }
    if (until - from < wall.width - kSamePlace) {
        return false;
    }
    const auto edges = strip(from, until);
    Plane3 plane;
    FeatureNode node = SketchAt(best->corner, best->up, plane);
    ProfileSketch drawing(plane);
    for (const auto& edge : edges) {
        drawing.Draw(edge);
    }
    PlacedSketch placed;
    placed.plane = plane;
    placed.normal = best->up;
    const auto sketch = Keep({}, std::move(node), drawing, std::move(placed));
    FeatureNode f = Step(FeatureType::ExtrudeSketch, "Extrusion");
    f.name = "Sheet for " + name;
    f.referenceFeatureId = sketch.feature;
    f.booleanOp = kernel::BooleanOp::Fuse;
    f.parameters[param::kSide] =
        AsNumber(sketch.IsTurned() ? document::ExtrudeSide::AlongNormal : document::ExtrudeSide::AgainstNormal);
    f.parameters[param::kExtent] = AsNumber(document::ExtrudeExtent::Distance);
    f.parameters[param::kDistance] = Clean(rule_->thickness);
    return Add({f}, std::nullopt);
}

} // namespace spark3d::recognition::replay
