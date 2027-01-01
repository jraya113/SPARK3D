#include "design_replay.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <TopoDS.hxx>
#include <gp_Lin.hxx>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <locale>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

// Holes and patterns of a replayed part.
namespace spark3d::recognition::replay {

using cadir::At;
using cadir::Kind;
using cadir::Text;
namespace param = document::param;

std::optional<std::pair<double, double>> Replay::ThreadIn(const std::string& size, double drill) {
    const std::size_t cross = size.find_first_of("xX×");
    double major = 0.0;
    double pitch = 0.0;
    if (size.size() < 4 || size[0] != 'M' || cross == std::string::npos) {
        return std::nullopt;
    }
    const std::size_t second = size.find_first_of("0123456789.", cross);
    if (second == std::string::npos) {
        return std::nullopt;
    }
    const auto read = [&](std::size_t at, double& value) {
        // std::from_chars for double is missing on Android and iPad.
        std::istringstream number(size.substr(at, size.find_first_not_of("0123456789.", at) - at));
        number.imbue(std::locale::classic());
        return static_cast<bool>(number >> value);
    };
    if (!read(1, major) || !read(second, pitch) || pitch <= 0.0 ||
        std::abs(generators::TapDrill(major, pitch) - drill) > 1.0e-6) {
        return std::nullopt;
    }
    return std::pair(major, pitch);
}

std::vector<double> Replay::DepthsIn(const gp_Pnt& at, const gp_Dir& into, double diameter) const {
    double deepest = 0.0;
    const ShapeMap faces = SubShapes(original_, TopAbs_FACE);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const TopoDS_Face face = TopoDS::Face(faces.FindKey(i));
        const BRepAdaptor_Surface surface(face);
        if (surface.GetType() != GeomAbs_Cylinder || std::abs(2.0 * surface.Cylinder().Radius() - diameter) > kSamePlace ||
            !AreParallel(surface.Cylinder().Axis().Direction(), into) ||
            gp_Lin(surface.Cylinder().Axis()).Distance(at) > kSamePlace) {
            continue;
        }
        deepest = std::max(deepest, ExtentAlong(face, into).high - Along(into, at));
    }
    return deepest > kSamePlace ? std::vector{deepest} : std::vector<double>{};
}

double Replay::VolumeInDrill(const TopoDS_Shape& shape, const gp_Pnt& at, const gp_Dir& way, double diameter) {
    const Extent extent = ExtentAlong(shape, way);
    const gp_Pnt start = at.Translated(gp_Vec(way) * (extent.low - 1.0 - Along(way, at)));
    const TopoDS_Shape drill = BRepPrimAPI_MakeCylinder(gp_Ax2(start, way), 0.5 * diameter, extent.Length() + 2.0).Shape();
    const TopoDS_Shape shared = Common(shape, drill);
    return shared.IsNull() ? 0.0 : VolumeOf(shared);
}

void Replay::Hole(const Json& what) {
    const Json& shape = At(what, "shape");
    const auto diameter = design_.Number(At(shape, "diameter"));
    if (Kind(shape) != "bore" || !diameter || !HasBody()) {
        throw Problem{"holes of this shape are not supported yet"};
    }
    Refuse(shape, {{"taper", "a taper"}, {"near_chamfer", "a bevelled end"}, {"neck_chamfer", "a bevelled end"}, {"far_chamfer", "a bevelled end"}});

    // Where the holes are.
    std::vector<gp_Pnt> places;
    std::string sketchId;
    std::optional<gp_Dir> into;
    bool knowsWay = false;
    const Json& positions = At(what, "positions");
    if (Kind(positions) == "points") {
        const auto picks = Design::PicksOf(At(positions, {"value", "points"}));
        for (const auto& pick : picks) {
            if (pick.kind == "sketch_entity") {
                if (const auto p = design_.SketchPointOf(Text(*pick.target))) {
                    places.push_back(*p);
                }
            }
        }
        if (places.empty()) {
            sketchId = SketchOf(picks);
            const auto drawn = design_.SketchOf(sketchId);
            if (!drawn || drawn->marks.empty()) {
                throw Problem{"the places of its holes could not be read"};
            }
            places = drawn->marks;
            into = drawn->normal.Reversed();
        } else if (const auto drawn = design_.SketchOf(design_.SketchWith(Text(*picks.front().target)))) {
            into = drawn->normal.Reversed();
        }
    } else if (Kind(positions) == "placed" && At(positions, "value").is_array()) {
        for (const auto& place : At(positions, "value")) {
            const auto p = Design::PointIn(At(place, "resolved"));
            if (!p) {
                throw Problem{"the places of its holes could not be read"};
            }
            places.push_back(*p);
        }
    }
    if (const auto way = Design::DirectionIn(At(what, {"direction", "resolved"}))) {
        into = way;
        knowsWay = true;
    }
    if (places.empty() || !into) {
        throw Problem{"the places of its holes could not be read"};
    }
    const auto all = places;
    places = WithoutLoosePoints(places, *into, *diameter);
    if (places.empty()) {
        places = all; // The finished part shows none of the holes.
    }
    std::erase_if(places, [&](const gp_Pnt& at) {
        return VolumeInDrill(original_, at, *into, *diameter) > VolumeInDrill(Body(), at, *into, *diameter) - 1.0e-6;
    });
    if (places.empty()) {
        throw NoEffect{};
    }
    const auto sketch = Marks(sketchId, places, *into);

    FeatureNode base = Step(FeatureType::Hole, "Hole");
    base.referenceFeatureId = sketch.feature;
    const Json& head = At(shape, "head");
    const auto wide = design_.Number(At(head, {"value", "diameter"}));
    const auto deep = design_.Number(At(head, {"value", "depth"}));
    const auto cone = design_.Number(At(head, {"value", "angle"}));
    auto type = kernel::HoleType::Simple;
    if (Kind(head) == "countersink" && wide && cone) {
        type = kernel::HoleType::Countersink;
        base.parameters[param::kHeadAngleDeg] = Clean(*cone * kDegrees);
    } else if ((Kind(head) == "counterbore" || Kind(head) == "spotface") && wide && deep) {
        type = kernel::HoleType::Counterbore;
        base.parameters[param::kHeadDepth] = Clean(*deep);
    } else if (!head.is_null() && Kind(head) != "plain") {
        throw Problem{"holes with this kind of head are not supported yet"};
    }
    if (type != kernel::HoleType::Simple) {
        base.parameters[param::kHeadDiameter] = Clean(*wide);
    }
    base.parameters[param::kKind] = AsNumber(type);
    base.parameters[param::kDiameter] = Clean(*diameter);
    if (const auto thread = ThreadIn(design_.Words(At(what, {"thread", "standard", "size"})), Clean(*diameter))) {
        base.parameters[param::kDiameter] = thread->first;
        base.parameters[param::kPitch] = thread->second;
        base.parameters[param::kTapped] = 1.0;
    }

    const Json& extent = At(what, "extent");
    const auto depth = design_.Number(At(extent, "value"));
    const Json& bottom = At(shape, "bottom");
    const double tip = Kind(bottom) == "drill_point" ? design_.Number(At(bottom, {"value", "angle"})).value_or(0.0) : 0.0;
    std::vector<Candidate> candidates;
    bool compare = false;
    const bool isAhead = DirectionOf(sketch.plane.normal).Dot(*into) > 0.0;
    for (const bool ahead : {isAhead, !isAhead}) {
        if (ahead != isAhead && knowsWay) {
            break;
        }
        FeatureNode f = base;
        f.parameters[param::kFlipped] = ahead ? 1.0 : 0.0;
        const auto offer = [&](double length, bool pointed) {
            f.parameters[param::kDepth] = Clean(length);
            f.parameters[param::kPointAngleDeg] = pointed ? Clean(tip * kDegrees) : 0.0;
            candidates.push_back({f});
        };
        if (Kind(extent) == "amount" && depth && *depth > 0.0) {
            const bool toTip = Text(At(bottom, {"value", "depth_to"})) == "tip";
            offer(toTip && tip > 0.0 ? *depth - 0.5 * *diameter / std::tan(0.5 * tip) : *depth, tip > 0.0);
            continue;
        }
        f.parameters[param::kThroughAll] = 1.0;
        candidates.push_back({f});
        if (Kind(extent) != "through_all") {
            compare = true;
            f.parameters[param::kThroughAll] = 0.0;
            for (const double length : DepthsIn(places.front(), ahead == isAhead ? *into : into->Reversed(), *diameter)) {
                offer(length, false);
                if (tip > 0.0) {
                    offer(length, true);
                }
            }
        }
    }
    AddOneOf(candidates, compare || !knowsWay, "the holes could not be drilled");
}

double Replay::SetRow(FeatureNode& f, const gp_Dir& way, std::size_t which) const {
    const std::array mains{gp_Dir(1, 0, 0), gp_Dir(0, 1, 0), gp_Dir(0, 0, 1)};
    for (std::size_t i = 0; i < mains.size(); ++i) {
        if (AreParallel(mains[i], way)) {
            f.parameters[which == 0 ? param::kAxis : param::kAxis2] = static_cast<double>(i);
            return mains[i].Dot(way);
        }
    }
    for (const auto& edge : Session().ListEdges(bodyId_)) {
        const gp_Pnt start = PointOf(edge.info.start);
        const gp_Pnt end = PointOf(edge.info.end);
        if (edge.info.curveType == kernel::EdgeCurveType::Line && start.Distance(end) > kSamePlace &&
            AreParallel(gp_Dir(gp_Vec(start, end)), way)) {
            f.targetEdgeIds.resize(std::max(f.targetEdgeIds.size(), which + 1));
            f.targetEdgeIds[which] = edge.id;
            return gp_Dir(gp_Vec(start, end)).Dot(way);
        }
    }
    throw Problem{"its direction follows no edge of the part"};
}

void Replay::Pattern(const Json& what) {
    const Json& layout = At(what, "layout");
    const Json& value = At(layout, "value");
    const Json& left = At(what, {"instances", "value"});
    if (left.is_array() && !left.empty()) {
        throw Problem{"it leaves out some copies, which is not supported yet"};
    }
    const auto seeds = SeedsOf(At(what, "seeds"));
    const std::string kind = Kind(layout);
    if (kind == "mirror") {
        const auto plane = design_.PlaneOf(At(value, "plane"));
        if (!plane) {
            throw Problem{"the file does not say which plane it uses"};
        }
        FeatureNode f = Step(FeatureType::Mirror, "Mirror");
        f.referenceFeatureIds = seeds;
        SetPlane(f, *plane);
        AddOneOf({{f}}, false, "the copies could not be made");
        return;
    }
    if (kind == "circular") {
        Refuse(value, {{"radial", "rows of copies"}});
        const auto axis = design_.AxisOf(At(value, "axis"));
        const Json& run = At(value, "angular");
        const auto [count, step] = Spacing(At(run, "spacing"), "pitch", "span");
        if (!axis || !IsOneSided(run)) {
            throw Problem{"copies around this axis are not supported yet"};
        }
        FeatureNode f = Step(FeatureType::PatternCircular, "Circular Pattern");
        f.referenceFeatureIds = seeds;
        const double way = SetAxis(f, *axis);
        f.parameters[param::kCount] = count;
        const double total = step * kDegrees * count;
        f.parameters[param::kAngleDeg] =
            std::abs(total - 360.0) < 1.0e-6 ? 360.0 : Clean(way * step * kDegrees * (count - 1.0));
        AddOneOf({{f}}, false, "the copies could not be made");
        return;
    }
    if (kind != "linear") {
        throw Problem{"patterns of this kind are not supported yet"};
    }
    FeatureNode f = Step(FeatureType::PatternRectangular, "Rectangular Pattern");
    f.referenceFeatureIds = seeds;
    const Json* rows[] = {&At(value, "first"), &At(value, "second")};
    for (std::size_t i = 0; i < 2; ++i) {
        if (rows[i]->is_null()) {
            f.parameters[param::kCountY] = 1.0;
            continue;
        }
        const Json& run = At(*rows[i], "run");
        const auto way = Design::DirectionIn(At(*rows[i], {"direction", "resolved"}));
        if (!way || !IsOneSided(run)) {
            throw Problem{"rows of this kind are not supported yet"};
        }
        const auto [count, step] = Spacing(At(run, "spacing"), "pitch", "span");
        const double sign = SetRow(f, *way, i) > 0.0 ? 1.0 : -1.0;
        f.parameters[i == 0 ? param::kCountX : param::kCountY] = count;
        f.parameters[i == 0 ? param::kSpacingX : param::kSpacingY] = Clean(sign * step);
    }
    if (design_.IsTrue(At(value, "seed_only"))) {
        throw Problem{"rows of this kind are not supported yet"};
    }
    AddOneOf({{f}}, false, "the copies could not be made");
}

bool Replay::IsOneSided(const Json& run) {
    const std::string sides = Kind(At(run, "sides"));
    const Json& increments = At(run, "increments");
    return (sides.empty() || sides == "one") && (!increments.is_array() || increments.empty()) && At(run, "seed").is_null();
}

std::pair<double, double> Replay::Spacing(const Json& spacing, const char* pitch, const char* span) const {
    const Json& value = At(spacing, "value");
    const auto count = design_.Number(At(value, "count"));
    const auto step = design_.Number(At(value, pitch));
    const auto all = design_.Number(At(value, span));
    if (count && *count >= 2.0 && step) {
        return {*count, *step};
    }
    if (count && *count >= 2.0 && all && Kind(spacing) == "span") {
        return {*count, *all / (*count - 1.0)};
    }
    throw Problem{"rows of this kind are not supported yet"};
}

} // namespace spark3d::recognition::replay
