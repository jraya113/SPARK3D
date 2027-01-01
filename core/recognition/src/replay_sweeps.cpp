#include "design_replay.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <TopoDS.hxx>
#include <gp_Lin.hxx>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

// Extrusions and revolutions of a replayed part.
namespace spark3d::recognition::replay {

using cadir::At;
using cadir::Kind;
using cadir::Text;
namespace param = document::param;

kernel::BooleanOp Replay::OperationOf(const Json& output) const {
    const Json& boolean = At(output, "boolean");
    const std::string kind = Kind(boolean);
    if (!At(output, "body").is_null() && Kind(At(output, "body")) != "solid") {
        throw Problem{"it makes a surface"};
    }
    if (kind == "new_body") {
        if (HasBody()) {
            throw Problem{"it makes a second body"};
        }
        return kernel::BooleanOp::Fuse;
    }
    const std::string op = Kind(At(boolean, {"value", "op"})).empty() ? Kind(At(boolean, "op"))
                                                                      : Kind(At(boolean, {"value", "op"}));
    if (op == "cut") {
        return kernel::BooleanOp::Cut;
    }
    if (op == "join") {
        return kernel::BooleanOp::Fuse;
    }
    if (op == "intersect") {
        return kernel::BooleanOp::Common;
    }
    throw Problem{"the file does not say whether it adds or removes material"};
}

void Replay::Extrude(const Json& what) {
    Refuse(what, {{"draft", "a draft angle"}, {"fit", "a thin wall"}, {"outside", "a cut around its outline"},
                  {"sheet_cut", "a sheet metal cut"}});
    const auto picks = Design::PicksOf(At(what, "profile"));
    const std::string sketchId = SketchOf(picks);
    const auto op = OperationOf(At(what, "output"));
    const auto sketch = Sketch(sketchId);
    FeatureNode base = Step(FeatureType::ExtrudeSketch, op == kernel::BooleanOp::Cut ? "Pocket" : "Extrusion");
    base.referenceFeatureId = sketch.feature;
    base.booleanOp = op;
    base.areas = AreasOf(picks, sketch);

    using document::ExtrudeExtent;
    using document::ExtrudeSide;
    const Json& direction = At(what, "direction");
    const bool knowsSide = !direction.is_null();
    bool forward = !sketch.IsTurned();
    if (Kind(direction) == "along") {
        const auto along = Design::DirectionIn(At(direction, {"direction", "resolved"}));
        if (!along || !AreParallel(*along, sketch.normal)) {
            throw Problem{"it goes at an angle to its sketch, which is not supported yet"};
        }
        forward = along->Dot(DirectionOf(sketch.plane.normal)) > 0.0;
    } else if (design_.IsTrue(At(direction, "reversed"))) {
        forward = !forward;
    }
    const auto side = [&](bool ahead) { return AsNumber(ahead ? ExtrudeSide::AlongNormal : ExtrudeSide::AgainstNormal); };

    bool offset = false;
    const Json& origin = At(what, "origin");
    if (Kind(origin) == "offset") {
        const auto distance = design_.Number(At(origin, "value"));
        if (!distance) {
            throw Problem{"the file does not say where it starts"};
        }
        offset = true;
        base.parameters[param::kStart] = AsNumber(document::ExtrudeStart::Offset);
        base.parameters[param::kOffset] = Clean(sketch.IsTurned() ? -*distance : *distance);
    } else if (!origin.is_null() && Kind(origin) != "profile_plane") {
        throw Problem{"it does not start at its sketch, which is not supported yet"};
    }

    std::vector<Candidate> candidates;
    bool compare = false;
    const auto offer = [&](double which, ExtrudeExtent extent, double distance, double second = 0.0) {
        FeatureNode f = base;
        f.parameters[param::kSide] = which;
        f.parameters[param::kExtent] = AsNumber(extent);
        if (distance > 0.0) {
            f.parameters[param::kDistance] = Clean(distance);
        }
        if (second > 0.0) {
            f.parameters[param::kDistance2] = Clean(second);
        }
        candidates.push_back({f});
        if (offset) {
            f.parameters[param::kOffset] = -f.parameters[param::kOffset];
            candidates.push_back({f});
            compare = true;
        }
    };

    const auto offerAll = [&] {
        for (const bool ahead : {forward, !forward}) {
            if (ahead == forward || !knowsSide) {
                offer(side(ahead), ExtrudeExtent::ThroughAll, 0.0);
                offer(side(ahead), ExtrudeExtent::ToNext, 0.0);
                for (const double length : LengthsIn(sketch, ahead)) {
                    offer(side(ahead), ExtrudeExtent::Distance, length);
                }
            }
        }
        if (!knowsSide) {
            offer(AsNumber(ExtrudeSide::BothSides), ExtrudeExtent::ThroughAll, 0.0);
        }
    };

    const Json& span = At(what, "span");
    const Json& start = At(span, "start");
    const Json& end = At(span, "end");
    const auto amount = design_.Number(At(end, "value"));
    const auto back = design_.Number(At(start, "value"));
    const std::string from = Kind(start);
    const std::string to = Kind(end);
    if (Kind(span) == "symmetric" && design_.Number(At(span, "amount"))) {
        const double length = *design_.Number(At(span, "amount")) * (Text(At(span, "measure")) == "half" ? 2.0 : 1.0);
        offer(AsNumber(ExtrudeSide::BothSides), ExtrudeExtent::Distance, length);
    } else if (Kind(span) == "symmetric" && Kind(At(span, "limit")) == "through_all") {
        offer(AsNumber(ExtrudeSide::BothSides), ExtrudeExtent::ThroughAll, 0.0);
    } else if (to == "amount" && amount && from == "amount" && back && *amount > 0.0 && *back != 0.0) {
        const bool ahead = forward;
        offer(AsNumber(ExtrudeSide::TwoDistances), ExtrudeExtent::Distance, ahead ? *amount : std::abs(*back),
              ahead ? std::abs(*back) : *amount);
    } else if (to == "amount" && amount && *amount != 0.0 && from == "at_origin") {
        offer(side(forward == (*amount > 0.0)), ExtrudeExtent::Distance, std::abs(*amount));
        if (!knowsSide) {
            compare = true;
            offer(side(!forward), ExtrudeExtent::Distance, std::abs(*amount));
        }
    } else if (from == "through_all" && to == "through_all") {
        offer(AsNumber(ExtrudeSide::BothSides), ExtrudeExtent::ThroughAll, 0.0);
    } else if (to == "through_all" && from == "at_origin" && knowsSide) {
        offer(side(forward), ExtrudeExtent::ThroughAll, 0.0);
    } else if (to == "next" && from == "at_origin" && knowsSide) {
        offer(side(forward), ExtrudeExtent::ToNext, 0.0);
    }
    if (candidates.empty()) {
        // The file has no length that can be used, but the finished part shows where it ends.
        compare = true;
        offerAll();
    }
    if (isPartlyRead_) {
        // It may be a draft angle, which slanted faces of the finished part show.
        const auto straight = candidates;
        for (const double angle : SlantsIn(sketch)) {
            for (const auto& candidate : straight) {
                for (const double turn : {angle, -angle}) {
                    candidates.push_back(candidate);
                    candidates.back().back().parameters[param::kTaperDeg] = Clean(turn);
                }
            }
        }
        compare = compare || candidates.size() > 1;
    }
    try {
        AddOneOf(candidates, compare, "the extrusion failed");
    } catch (const Problem&) {
        // Other programs go on where SPARK3D wants an exact end, so another way to say it is found.
        candidates.clear();
        offerAll();
        AddOneOf(candidates, true, "the extrusion failed");
    }
}

std::vector<double> Replay::SlantsIn(const PlacedSketch& sketch) const {
    constexpr double kSteepest = 45.0;
    std::vector<double> out;
    const ShapeMap faces = SubShapes(original_, TopAbs_FACE);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const BRepAdaptor_Surface surface(TopoDS::Face(faces.FindKey(i)));
        if (surface.GetType() != GeomAbs_Plane) {
            continue;
        }
        const double sine = std::abs(surface.Plane().Axis().Direction().Dot(DirectionOf(sketch.plane.normal)));
        const double lean = std::asin(std::min(1.0, sine)) * kDegrees;
        if (lean > 0.01 && lean < kSteepest &&
            std::none_of(out.begin(), out.end(), [&](double other) { return std::abs(other - lean) < 1.0e-3; })) {
            out.push_back(lean);
        }
    }
    return out;
}

std::vector<double> Replay::LengthsIn(const PlacedSketch& sketch, bool ahead) const {
    const gp_Dir way = ahead ? DirectionOf(sketch.plane.normal) : DirectionOf(sketch.plane.normal).Reversed();
    std::vector<double> out;
    const ShapeMap faces = SubShapes(original_, TopAbs_FACE);
    for (int i = 1; i <= faces.Extent(); ++i) {
        const BRepAdaptor_Surface surface(TopoDS::Face(faces.FindKey(i)));
        if (surface.GetType() != GeomAbs_Plane || !AreParallel(surface.Plane().Axis().Direction(), way)) {
            continue;
        }
        const double length = Along(way, surface.Plane().Location()) - Along(way, PointOf(sketch.plane.origin));
        if (length > kSamePlace &&
            std::none_of(out.begin(), out.end(), [&](double other) { return std::abs(other - length) < kSamePlace; })) {
            out.push_back(length);
        }
    }
    return out;
}

void Replay::Revolve(const Json& what) {
    Refuse(what, {{"fit", "a thin wall"}});
    const auto picks = Design::PicksOf(At(what, "profile"));
    const std::string sketchId = SketchOf(picks);
    const auto op = OperationOf(At(what, "output"));
    const auto axis = design_.AxisOf(At(what, "axis"));
    if (!axis) {
        throw Problem{"the file does not say which axis it turns around"};
    }
    const Json& span = At(what, "span");
    const auto angle = design_.Number(At(span, {"end", "value"}));
    if (Kind(span) != "between" || Kind(At(span, "start")) != "at_origin" || !angle) {
        throw Problem{"its angle is not supported yet"};
    }
    const double degrees = std::abs(*angle) * kDegrees;
    const bool full = degrees > 360.0 - 1.0e-6;
    const auto sketch = Sketch(sketchId);

    // The axis is a line of the sketch.
    const auto drawn = design_.SketchOf(sketchId);
    const gp_Lin line(*axis);
    std::vector<int> lines;
    for (const auto& curve : drawn->curves) {
        if (BRepAdaptor_Curve(curve.edge).GetType() == GeomAbs_Line && line.Distance(PointOn(curve.edge, 0.0)) < kSamePlace &&
            line.Distance(PointOn(curve.edge, 1.0)) < kSamePlace) {
            lines.push_back(sketch.curves.at(curve.id));
        }
    }
    if (lines.empty()) {
        throw Problem{"its axis is not in its sketch, which is not supported yet"};
    }
    FeatureNode base = Step(FeatureType::RevolveSketch, op == kernel::BooleanOp::Cut ? "Turned Pocket" : "Revolution");
    base.referenceFeatureId = sketch.feature;
    base.booleanOp = op;
    base.areas = AreasOf(picks, sketch);
    std::vector<Candidate> candidates;
    for (const int id : lines) {
        FeatureNode f = base;
        f.parameters = {{param::kAngleDeg, full ? 360.0 : Clean(degrees)}, {param::kAxisLine, static_cast<double>(id)}};
        candidates.push_back({f});
    }
    if (full) {
        candidates.resize(1);
    }
    AddOneOf(candidates, !full, "the revolution failed");
}

} // namespace spark3d::recognition::replay
