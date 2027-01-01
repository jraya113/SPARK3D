#include "spark3d/document/document_file.hpp"

#include "animation_json.hpp"
#include "base64.hpp"
#include "body_record.hpp"
#include "file_bytes.hpp"
#include "linked_copies.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/document/point_clouds.hpp"
#include "spark3d/document/layup.hpp"
#include "spark3d/generators/harness_plan.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"
#include "spark3d/package/documents.hpp"
#include "spark3d/package/file_names.hpp"
#include "spark3d/package/json_numbers.hpp"
#include "spark3d/package/json_texts.hpp"
#include "spark3d/package/package.hpp"
#include "schema_migrations.hpp"
#include "stored_bodies.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>

namespace spark3d::document {

namespace {

using nlohmann::json;

constexpr const char* kFormatName = "SPARK3D document";

template <typename Enum>
struct NamedValue {
    Enum value;
    const char* name;
};

// These names are in saved files. Add new ones, but never change or reuse an existing one.
constexpr std::array kFeatureTypes{
    NamedValue{FeatureType::Box, "Box"},
    NamedValue{FeatureType::Cylinder, "Cylinder"},
    NamedValue{FeatureType::Sphere, "Sphere"},
    NamedValue{FeatureType::Cone, "Cone"},
    NamedValue{FeatureType::Torus, "Torus"},
    NamedValue{FeatureType::ExtrudeRect, "ExtrudeRect"},
    NamedValue{FeatureType::ExtrudeCircle, "ExtrudeCircle"},
    NamedValue{FeatureType::ExtrudePolygon, "ExtrudePolygon"},
    NamedValue{FeatureType::RevolveRect, "RevolveRect"},
    NamedValue{FeatureType::LoftCircles, "LoftCircles"},
    NamedValue{FeatureType::Boolean, "Boolean"},
    NamedValue{FeatureType::Fillet, "Fillet"},
    NamedValue{FeatureType::Chamfer, "Chamfer"},
    NamedValue{FeatureType::PushPullFace, "PushPullFace"},
    NamedValue{FeatureType::Shell, "Shell"},
    NamedValue{FeatureType::DeleteFaces, "DeleteFaces"},
    NamedValue{FeatureType::OffsetFace, "OffsetFace"},
    NamedValue{FeatureType::MoveFace, "MoveFace"},
    NamedValue{FeatureType::RotateFace, "RotateFace"},
    NamedValue{FeatureType::Hole, "Hole"},
    NamedValue{FeatureType::Thread, "Thread"},
    NamedValue{FeatureType::Rib, "Rib"},
    NamedValue{FeatureType::Draft, "Draft"},
    NamedValue{FeatureType::Sweep, "Sweep"},
    NamedValue{FeatureType::PatternRectangular, "PatternRectangular"},
    NamedValue{FeatureType::PatternCircular, "PatternCircular"},
    NamedValue{FeatureType::Mirror, "Mirror"},
    NamedValue{FeatureType::WorkPlane, "WorkPlane"},
    NamedValue{FeatureType::WorkAxis, "WorkAxis"},
    NamedValue{FeatureType::WorkPoint, "WorkPoint"},
    NamedValue{FeatureType::Fastener, "Fastener"},
    NamedValue{FeatureType::Mate, "Mate"},
    NamedValue{FeatureType::Joint, "Joint"},
    NamedValue{FeatureType::SheetMetalFace, "SheetMetalFace"},
    NamedValue{FeatureType::SheetMetalFlange, "SheetMetalFlange"},
    NamedValue{FeatureType::SheetMetalHem, "SheetMetalHem"},
    NamedValue{FeatureType::BoundaryPatch, "BoundaryPatch"},
    NamedValue{FeatureType::LoftSurface, "LoftSurface"},
    NamedValue{FeatureType::ExtendSurface, "ExtendSurface"},
    NamedValue{FeatureType::TrimSurface, "TrimSurface"},
    NamedValue{FeatureType::StitchSurfaces, "StitchSurfaces"},
    NamedValue{FeatureType::ThickenFace, "ThickenFace"},
    NamedValue{FeatureType::ImportedBody, "ImportedBody"},
    NamedValue{FeatureType::Sketch, "Sketch"},
    NamedValue{FeatureType::ExtrudeSketch, "ExtrudeSketch"},
    NamedValue{FeatureType::RevolveSketch, "RevolveSketch"},
    NamedValue{FeatureType::SweepSketch, "SweepSketch"},
    NamedValue{FeatureType::LoftSketch, "LoftSketch"},
    NamedValue{FeatureType::RibSketch, "RibSketch"},
    NamedValue{FeatureType::CombineBodies, "CombineBodies"},
    NamedValue{FeatureType::SplitBody, "SplitBody"},
    NamedValue{FeatureType::MoveBody, "MoveBody"},
    NamedValue{FeatureType::ScaleBody, "ScaleBody"},
    NamedValue{FeatureType::PatternSketch, "PatternSketch"},
    NamedValue{FeatureType::PatternPath, "PatternPath"},
    NamedValue{FeatureType::Coil, "Coil"},
    NamedValue{FeatureType::Emboss, "Emboss"},
    NamedValue{FeatureType::Component, "Component"},
    NamedValue{FeatureType::GearPair, "GearPair"},
    NamedValue{FeatureType::Shaft, "Shaft"},
    NamedValue{FeatureType::Spring, "Spring"},
    NamedValue{FeatureType::Bearing, "Bearing"},
    NamedValue{FeatureType::BoltedJoint, "BoltedJoint"},
    NamedValue{FeatureType::Frame, "Frame"},
    NamedValue{FeatureType::TrimMember, "TrimMember"},
    NamedValue{FeatureType::EndCap, "EndCap"},
    NamedValue{FeatureType::Gusset, "Gusset"},
    NamedValue{FeatureType::Pipe, "Pipe"},
    NamedValue{FeatureType::Harness, "Harness"},
    NamedValue{FeatureType::MoldSplit, "MoldSplit"},
    NamedValue{FeatureType::MoldCooling, "MoldCooling"},
    NamedValue{FeatureType::EjectorPins, "EjectorPins"},
    NamedValue{FeatureType::MoldBase, "MoldBase"},
    NamedValue{FeatureType::Constraint, "Constraint"},
    NamedValue{FeatureType::SheetMetalContour, "SheetMetalContour"},
    NamedValue{FeatureType::SheetMetalFold, "SheetMetalFold"},
    NamedValue{FeatureType::SheetMetalRip, "SheetMetalRip"},
    NamedValue{FeatureType::SheetMetalCorner, "SheetMetalCorner"},
    NamedValue{FeatureType::SheetMetalConvert, "SheetMetalConvert"},
    NamedValue{FeatureType::SheetMetalUnfold, "SheetMetalUnfold"},
    NamedValue{FeatureType::SheetMetalRefold, "SheetMetalRefold"},
    NamedValue{FeatureType::SheetMetalPunch, "SheetMetalPunch"},
    NamedValue{FeatureType::SheetMetalRoll, "SheetMetalRoll"},
    NamedValue{FeatureType::SheetMetalLoft, "SheetMetalLoft"},
    NamedValue{FeatureType::Freeform, "Freeform"},
    NamedValue{FeatureType::OffsetSurface, "OffsetSurface"},
    NamedValue{FeatureType::RuledSurface, "RuledSurface"},
    NamedValue{FeatureType::ExtendEdges, "ExtendEdges"},
    NamedValue{FeatureType::ReplaceFace, "ReplaceFace"},
    NamedValue{FeatureType::RocketNose, "RocketNose"},
    NamedValue{FeatureType::RocketTube, "RocketTube"},
    NamedValue{FeatureType::RocketTransition, "RocketTransition"},
    NamedValue{FeatureType::RocketFins, "RocketFins"},
    NamedValue{FeatureType::RocketMotorMount, "RocketMotorMount"},
    NamedValue{FeatureType::RocketLug, "RocketLug"},
    NamedValue{FeatureType::RocketLoad, "RocketLoad"},
    NamedValue{FeatureType::Derive, "Derive"},
    NamedValue{FeatureType::DerivedParameters, "DerivedParameters"},
    NamedValue{FeatureType::JointOrigin, "JointOrigin"},
    NamedValue{FeatureType::SplitFace, "SplitFace"},
    NamedValue{FeatureType::AlignBody, "AlignBody"},
    NamedValue{FeatureType::SheetMetalJoin, "SheetMetalJoin"},
    NamedValue{FeatureType::SheetMetalCut, "SheetMetalCut"},
    NamedValue{FeatureType::Boss, "Boss"},
    NamedValue{FeatureType::SnapFit, "SnapFit"},
    NamedValue{FeatureType::Lip, "Lip"},
    NamedValue{FeatureType::Rest, "Rest"},
    NamedValue{FeatureType::SheetMetalSide, "SheetMetalSide"},
    NamedValue{FeatureType::SheetMetalMark, "SheetMetalMark"},
    NamedValue{FeatureType::Slot, "Slot"},
    NamedValue{FeatureType::Grill, "Grill"},
    NamedValue{FeatureType::RuleFillet, "RuleFillet"},
    NamedValue{FeatureType::Sculpt, "Sculpt"},
    NamedValue{FeatureType::CopyObject, "CopyObject"},
    NamedValue{FeatureType::BendPart, "BendPart"},
    NamedValue{FeatureType::Unwrap, "Unwrap"},
    NamedValue{FeatureType::Mark, "Mark"},
    NamedValue{FeatureType::Finish, "Finish"},
    NamedValue{FeatureType::Sketch3D, "Sketch3D"},
    NamedValue{FeatureType::BlendSurface, "BlendSurface"},
    NamedValue{FeatureType::MatchSurface, "MatchSurface"},
    NamedValue{FeatureType::HealSurfaces, "HealSurfaces"},
    NamedValue{FeatureType::PatternFollow, "PatternFollow"},
    NamedValue{FeatureType::ControlPoints, "ControlPoints"},
    NamedValue{FeatureType::Untrim, "Untrim"},
    NamedValue{FeatureType::Unstitch, "Unstitch"},
    NamedValue{FeatureType::ReverseNormal, "ReverseNormal"},
    NamedValue{FeatureType::MoldedPart, "MoldedPart"},
    NamedValue{FeatureType::MoldedElement, "MoldedElement"},
    NamedValue{FeatureType::GlueJoint, "GlueJoint"},
    NamedValue{FeatureType::CompositeLayup, "CompositeLayup"},
    NamedValue{FeatureType::Decal, "Decal"},
    NamedValue{FeatureType::BeltDrive, "BeltDrive"},
    NamedValue{FeatureType::Cam, "Cam"},
    NamedValue{FeatureType::SplineCut, "SplineCut"},
    NamedValue{FeatureType::ORing, "ORing"},
    NamedValue{FeatureType::CutParts, "CutParts"},
    NamedValue{FeatureType::EditFaces, "EditFaces"},
    NamedValue{FeatureType::MeshEdit, "MeshEdit"},
    NamedValue{FeatureType::Lattice, "Lattice"},
    NamedValue{FeatureType::FacePattern, "FacePattern"},
    NamedValue{FeatureType::ConnectFaces, "ConnectFaces"},
    NamedValue{FeatureType::FittedSurface, "FittedSurface"},
    NamedValue{FeatureType::ScanSolid, "ScanSolid"},
    NamedValue{FeatureType::FreeSurface, "FreeSurface"},
    NamedValue{FeatureType::Teardrop, "Teardrop"},
    NamedValue{FeatureType::Knurl, "Knurl"},
    NamedValue{FeatureType::Lightening, "Lightening"},
    NamedValue{FeatureType::BoltPocket, "BoltPocket"},
    NamedValue{FeatureType::TwistLock, "TwistLock"},
    NamedValue{FeatureType::EdgeJoint, "EdgeJoint"},
    NamedValue{FeatureType::BodyJoint, "BodyJoint"},
    NamedValue{FeatureType::PrintHinge, "PrintHinge"},
    NamedValue{FeatureType::SplitForBed, "SplitForBed"},
    NamedValue{FeatureType::FitCoupon, "FitCoupon"},
    NamedValue{FeatureType::Weld, "Weld"},
    NamedValue{FeatureType::Track, "Track"},
};

constexpr std::array kBooleanOps{
    NamedValue{kernel::BooleanOp::Fuse, "Fuse"},
    NamedValue{kernel::BooleanOp::Cut, "Cut"},
    NamedValue{kernel::BooleanOp::Common, "Common"},
};

constexpr std::array kEquationKinds{
    NamedValue{CurveEquation::Kind::Parametric, "Parametric"},
    NamedValue{CurveEquation::Kind::Polar, "Polar"},
    NamedValue{CurveEquation::Kind::Explicit, "Explicit"},
};

constexpr std::array kCurveKinds{
    NamedValue{kernel::SketchCurveKind::Line, "Line"},
    NamedValue{kernel::SketchCurveKind::Circle, "Circle"},
    NamedValue{kernel::SketchCurveKind::Arc, "Arc"},
    NamedValue{kernel::SketchCurveKind::Spline, "Spline"},
    NamedValue{kernel::SketchCurveKind::Ellipse, "Ellipse"},
    NamedValue{kernel::SketchCurveKind::ControlSpline, "ControlSpline"},
};

constexpr std::array kConstraintKinds{
    NamedValue{SketchConstraintKind::Coincident, "Coincident"},
    NamedValue{SketchConstraintKind::PointOnCurve, "PointOnCurve"},
    NamedValue{SketchConstraintKind::Horizontal, "Horizontal"},
    NamedValue{SketchConstraintKind::Vertical, "Vertical"},
    NamedValue{SketchConstraintKind::Parallel, "Parallel"},
    NamedValue{SketchConstraintKind::Perpendicular, "Perpendicular"},
    NamedValue{SketchConstraintKind::Tangent, "Tangent"},
    NamedValue{SketchConstraintKind::Concentric, "Concentric"},
    NamedValue{SketchConstraintKind::Equal, "Equal"},
    NamedValue{SketchConstraintKind::Symmetric, "Symmetric"},
    NamedValue{SketchConstraintKind::Distance, "Distance"},
    NamedValue{SketchConstraintKind::PointLineDistance, "PointLineDistance"},
    NamedValue{SketchConstraintKind::Angle, "Angle"},
    NamedValue{SketchConstraintKind::Diameter, "Diameter"},
    NamedValue{SketchConstraintKind::Midpoint, "Midpoint"},
    NamedValue{SketchConstraintKind::Fixed, "Fixed"},
    NamedValue{SketchConstraintKind::HorizontalDistance, "HorizontalDistance"},
    NamedValue{SketchConstraintKind::VerticalDistance, "VerticalDistance"},
    NamedValue{SketchConstraintKind::Radius, "Radius"},
    NamedValue{SketchConstraintKind::LineDiameter, "LineDiameter"},
};

template <typename Table, typename Enum>
const char* NameOf(const Table& table, Enum value) {
    for (const auto& entry : table) {
        if (entry.value == value) {
            return entry.name;
        }
    }
    throw std::runtime_error("the document has a feature that cannot be saved");
}

template <typename Table>
auto ValueOf(const Table& table, const std::string& name) {
    for (const auto& entry : table) {
        if (name == entry.name) {
            return entry.value;
        }
    }
    throw std::runtime_error("unknown kind \"" + name + "\"");
}

double Finite(double value) {
    if (!std::isfinite(value)) {
        throw std::runtime_error("the document has a value that is not a number");
    }
    return value;
}

json ToJson(const kernel::Vec3& v) {
    return json::array({Finite(v.x), Finite(v.y), Finite(v.z)});
}

kernel::Vec3 Vec3From(const json& j) {
    return {j.at(0).get<double>(), j.at(1).get<double>(), j.at(2).get<double>()};
}

constexpr std::array kSpaceCurveKinds{
    NamedValue{SpaceCurveKind::Line, "Line"},
    NamedValue{SpaceCurveKind::Spline, "Spline"},
};
constexpr std::array kSpaceRules{
    NamedValue{SpaceRule::AlongX, "AlongX"},
    NamedValue{SpaceRule::AlongY, "AlongY"},
    NamedValue{SpaceRule::AlongZ, "AlongZ"},
    NamedValue{SpaceRule::Parallel, "Parallel"},
    NamedValue{SpaceRule::Perpendicular, "Perpendicular"},
    NamedValue{SpaceRule::EqualLength, "EqualLength"},
    NamedValue{SpaceRule::Length, "Length"},
    NamedValue{SpaceRule::Angle, "Angle"},
    NamedValue{SpaceRule::Tangent, "Tangent"},
};

json ToJson(const SpaceSketch& sketch) {
    json j{{"nextId", sketch.nextId}, {"points", json::array()}, {"curves", json::array()}, {"constraints", json::array()}};
    for (const auto& p : sketch.points) {
        json point{{"id", p.id}, {"at", ToJson(p.at)}};
        if (p.fixed) {
            point["fixed"] = true;
        }
        if (p.bend > 0.0) {
            point["bend"] = Finite(p.bend);
        }
        if (p.anchor) {
            point["anchor"] = {{"body", p.anchor->bodyId}, {"edge", p.anchor->edgeId}, {"at", Finite(p.anchor->at)}};
        }
        j["points"].push_back(std::move(point));
    }
    for (const auto& c : sketch.curves) {
        j["curves"].push_back({{"id", c.id}, {"kind", NameOf(kSpaceCurveKinds, c.kind)}, {"points", c.points}});
        if (c.construction) {
            j["curves"].back()["construction"] = true;
        }
    }
    for (const auto& c : sketch.constraints) {
        json rule{{"id", c.id}, {"rule", NameOf(kSpaceRules, c.rule)}, {"a", c.a}};
        if (NeedsTwoCurves(c.rule)) {
            rule["b"] = c.b;
        }
        if (HasSize(c.rule)) {
            rule["value"] = Finite(c.value);
        }
        if (!c.formula.empty()) {
            rule["formula"] = c.formula;
        }
        j["constraints"].push_back(std::move(rule));
    }
    return j;
}

SpaceSketch SpaceSketchFrom(const json& j) {
    SpaceSketch sketch;
    int highest = 0;
    for (const auto& p : j.at("points")) {
        SpacePoint point{package::WholeNumber(p.at("id")), Vec3From(p.at("at")), p.value("fixed", false)};
        point.bend = p.value("bend", 0.0);
        if (const auto anchor = p.find("anchor"); anchor != p.end()) {
            point.anchor = EdgeAnchor{anchor->at("body").get<std::string>(), anchor->at("edge").get<std::string>(),
                                      anchor->at("at").get<double>()};
        }
        highest = std::max(highest, point.id);
        sketch.points.push_back(std::move(point));
    }
    for (const auto& c : j.at("curves")) {
        sketch.curves.push_back({package::WholeNumber(c.at("id")), ValueOf(kSpaceCurveKinds, c.at("kind").get<std::string>()),
                                 package::WholeNumbers(c.at("points")), c.value("construction", false)});
        highest = std::max(highest, sketch.curves.back().id);
    }
    for (const auto& c : j.value("constraints", json::array())) {
        sketch.constraints.push_back({package::WholeNumber(c.at("id")), ValueOf(kSpaceRules, c.at("rule").get<std::string>()),
                                      package::WholeNumber(c.at("a")), package::WholeNumber(c, "b", 0), c.value("value", 0.0),
                                      c.value("formula", std::string())});
        highest = std::max(highest, sketch.constraints.back().id);
    }
    sketch.nextId = std::max(highest + 1, package::WholeNumber(j, "nextId", 1));
    return sketch;
}

json ToJson(const SketchData& sketch) {
    json j;
    j["nextId"] = sketch.nextId;
    j["points"] = json::array();
    for (const auto& p : sketch.points) {
        j["points"].push_back(
            {{"id", p.id}, {"at", json::array({Finite(p.at.u), Finite(p.at.v)})}, {"fixed", p.fixed}});
    }
    j["curves"] = json::array();
    for (const auto& c : sketch.curves) {
        j["curves"].push_back({{"id", c.id},
                               {"kind", NameOf(kCurveKinds, c.kind)},
                               {"points", c.points},
                               {"radius", Finite(c.radius)},
                               {"construction", c.construction},
                               {"fixed", c.fixed},
                               {"sourceBody", c.sourceBodyId},
                               {"sourceEdge", c.sourceEdgeId}});
        if (c.centerline) {
            j["curves"].back()["centerline"] = true;
        }
        if (!c.equation.Empty()) {
            j["curves"].back()["equation"] = {{"kind", NameOf(kEquationKinds, c.equation.kind)},
                                              {"first", c.equation.first},
                                              {"second", c.equation.second},
                                              {"from", c.equation.from},
                                              {"to", c.equation.to}};
        }
    }
    j["constraints"] = json::array();
    for (const auto& c : sketch.constraints) {
        j["constraints"].push_back({{"id", c.id},
                                    {"kind", NameOf(kConstraintKinds, c.kind)},
                                    {"points", c.points},
                                    {"curves", c.curves},
                                    {"value", Finite(c.value)},
                                    {"flipped", c.flipped}});
        if (!c.formula.empty()) {
            j["constraints"].back()["formula"] = c.formula;
        }
        if (c.driven) {
            j["constraints"].back()["driven"] = true;
        }
        if (c.placed) {
            j["constraints"].back()["place"] = json::array({Finite(c.place.u), Finite(c.place.v)});
        }
    }
    for (const auto& image : sketch.images) {
        j["images"].push_back({{"id", image.id},
                               {"line", image.line},
                               {"name", image.name},
                               {"aspect", Finite(image.aspect)},
                               {"opacity", Finite(image.opacity)},
                               {"data", EncodeBase64(*image.data)}});
    }
    for (const auto& t : sketch.texts) {
        json outlines = json::array();
        for (const auto& c : t.outlines) {
            json points = json::array();
            for (const auto& p : c.points) {
                points.push_back(json::array({Finite(p.u), Finite(p.v)}));
            }
            outlines.push_back({{"kind", NameOf(kCurveKinds, c.kind)}, {"points", points}});
        }
        j["texts"].push_back({{"id", t.id},
                              {"anchor", t.anchor},
                              {"text", t.text},
                              {"font", t.font},
                              {"height", Finite(t.height)},
                              {"angle", Finite(t.angleDegrees)},
                              {"outlines", outlines}});
    }
    return j;
}

json ToJson(const freeform::Cage& cage) {
    json points = json::array();
    for (const auto& p : cage.points) {
        points.push_back(json::array({Finite(p.x), Finite(p.y), Finite(p.z)}));
    }
    json out{{"points", points}, {"faces", cage.faces}, {"creases", cage.creases}};
    if (!cage.frozen.empty()) {
        out["frozen"] = cage.frozen;
    }
    if (cage.symmetry) {
        const auto& [o, n, x] = *cage.symmetry;
        out["symmetry"] = {Finite(o.x), Finite(o.y), Finite(o.z), Finite(n.x), Finite(n.y), Finite(n.z)};
    }
    return out;
}

freeform::Cage CageFrom(const json& j) {
    freeform::Cage cage;
    for (const auto& p : j.at("points")) {
        cage.points.push_back({p.at(0).get<double>(), p.at(1).get<double>(), p.at(2).get<double>()});
    }
    for (const auto& face : j.at("faces")) {
        cage.faces.push_back(package::WholeNumbers(face));
    }
    for (const auto& c : j.value("creases", json::array())) {
        cage.creases.push_back(freeform::EdgeOf(package::WholeNumber(c.at(0)), package::WholeNumber(c.at(1))));
    }
    std::sort(cage.creases.begin(), cage.creases.end());
    cage.frozen = package::WholeNumbers(j.value("frozen", json::array()));
    std::sort(cage.frozen.begin(), cage.frozen.end());
    if (const auto plane = j.find("symmetry"); plane != j.end()) {
        const auto at = [&](std::size_t i) { return plane->at(i).get<double>(); };
        cage.symmetry = kernel::Plane3{{at(0), at(1), at(2)}, {at(3), at(4), at(5)}, {}};
    }
    return cage;
}

constexpr std::array kConnectorNames{"none", "oneRow", "twoRows", "round"};
static_assert(kConnectorNames.size() == static_cast<std::size_t>(generators::kConnectorKinds));

json ToJson(const generators::HarnessPlan& plan) {
    const auto nameOf = [&](int index) {
        return index >= 0 && index < static_cast<int>(plan.connectors.size()) ? plan.connectors[static_cast<std::size_t>(index)].name
                                                                              : std::string();
    };
    json j{{"connectors", json::array()}, {"wires", json::array()}};
    for (const auto& c : plan.connectors) {
        j["connectors"].push_back({{"name", c.name}, {"end", c.end}, {"kind", kConnectorNames.at(static_cast<std::size_t>(c.kind))}, {"pins", c.pins}});
        if (!c.part.empty()) {
            j["connectors"].back()["part"] = c.part;
        }
    }
    for (const auto& w : plan.wires) {
        j["wires"].push_back({{"name", w.name}, {"from", nameOf(w.from)}, {"fromPin", w.fromPin}, {"to", nameOf(w.to)}, {"toPin", w.toPin}, {"area", w.area}});
        if (!w.color.empty()) {
            j["wires"].back()["color"] = w.color;
        }
        if (!w.signal.empty()) {
            j["wires"].back()["signal"] = w.signal;
        }
    }
    return j;
}

generators::HarnessPlan HarnessFrom(const json& j) {
    generators::HarnessPlan plan;
    std::set<int> withPins;
    for (const auto& c : j.at("connectors")) {
        generators::PlanConnector connector;
        const auto index = static_cast<int>(plan.connectors.size());
        connector.name = c.at("name").get<std::string>();
        connector.end = package::WholeNumber(c, "end", index);
        const auto kind = std::find(kConnectorNames.begin(), kConnectorNames.end(), c.value("kind", std::string("oneRow")));
        if (kind == kConnectorNames.end()) {
            throw std::runtime_error("unknown kind of connector");
        }
        connector.kind = static_cast<generators::ConnectorKind>(kind - kConnectorNames.begin());
        connector.part = c.value("part", std::string());
        if (const auto pins = c.find("pins"); pins != c.end()) {
            connector.pins = pins->is_string() ? generators::PinsFrom(pins->get<std::string>()) : pins->get<std::vector<std::string>>();
            withPins.insert(index);
        }
        plan.connectors.push_back(std::move(connector));
    }
    for (const auto& w : j.at("wires")) {
        generators::PlanWire wire;
        wire.name = w.value("name", "W" + std::to_string(plan.wires.size() + 1));
        const auto read = [&](const char* key, const char* pinKey, int& index, std::string& pin) {
            const auto name = w.at(key).get<std::string>();
            const auto it = std::find_if(plan.connectors.begin(), plan.connectors.end(), [&](const auto& c) { return c.name == name; });
            if (it == plan.connectors.end()) {
                throw std::runtime_error("there is no connector " + name);
            }
            index = static_cast<int>(it - plan.connectors.begin());
            pin = w.at(pinKey).get<std::string>();
            if (!withPins.contains(index) && std::find(it->pins.begin(), it->pins.end(), pin) == it->pins.end()) {
                it->pins.push_back(pin);
            }
        };
        read("from", "fromPin", wire.from, wire.fromPin);
        read("to", "toPin", wire.to, wire.toPin);
        wire.area = w.value("area", wire.area);
        wire.color = w.value("color", std::string());
        wire.signal = w.value("signal", std::string());
        plan.wires.push_back(std::move(wire));
    }
    return plan;
}

json ToJson(const Layup& layup) {
    json j = json::array();
    for (const auto& ply : layup.plies) {
        j.push_back({{"material", ply.material}, {"thickness", ply.thickness}, {"angle", ply.angle}});
        if (ply.boundary >= 0) {
            j.back()["boundary"] = ply.boundary;
        }
    }
    return j;
}

Layup LayupFrom(const json& j) {
    Layup layup;
    if (!j.is_array() || j.size() > kMostPlies) {
        throw std::runtime_error("the layers are not a list, or too many");
    }
    for (const auto& p : j) {
        LayupPly ply;
        ply.material = p.value("material", std::string());
        ply.thickness = p.at("thickness").get<double>();
        ply.angle = p.value("angle", 0.0);
        ply.boundary = std::max(-1, package::WholeNumber(p, "boundary", -1));
        layup.plies.push_back(std::move(ply));
    }
    return layup;
}

SketchData SketchFrom(const json& j) {
    SketchData sketch;
    sketch.nextId = package::WholeNumber(j.at("nextId"));
    for (const auto& p : j.at("points")) {
        sketch.points.push_back({package::WholeNumber(p.at("id")),
                                 {p.at("at").at(0).get<double>(), p.at("at").at(1).get<double>()},
                                 p.at("fixed").get<bool>()});
    }
    for (const auto& c : j.at("curves")) {
        sketch.curves.push_back({package::WholeNumber(c.at("id")), ValueOf(kCurveKinds, c.at("kind").get<std::string>()),
                                 package::WholeNumbers(c.at("points")), c.at("radius").get<double>(),
                                 c.at("construction").get<bool>(), c.at("fixed").get<bool>(),
                                 c.at("sourceBody").get<std::string>(), c.at("sourceEdge").get<std::string>(),
                                 c.value("centerline", false)});
        if (const auto e = c.find("equation"); e != c.end()) {
            sketch.curves.back().equation = {ValueOf(kEquationKinds, e->at("kind").get<std::string>()),
                                             e->at("first").get<std::string>(), e->at("second").get<std::string>(),
                                             e->at("from").get<std::string>(), e->at("to").get<std::string>()};
        }
    }
    for (const auto& c : j.at("constraints")) {
        sketch.constraints.push_back({package::WholeNumber(c.at("id")),
                                      ValueOf(kConstraintKinds, c.at("kind").get<std::string>()),
                                      package::WholeNumbers(c.at("points")),
                                      package::WholeNumbers(c.at("curves")), c.at("value").get<double>(),
                                      c.at("flipped").get<bool>(), c.value("formula", std::string()),
                                      c.value("driven", false)});
        if (c.contains("place")) {
            sketch.constraints.back().placed = true;
            sketch.constraints.back().place = {c.at("place").at(0).get<double>(), c.at("place").at(1).get<double>()};
        }
    }
    for (const auto& i : j.value("images", json::array())) {
        auto data = DecodeBase64(i.at("data").get_ref<const std::string&>());
        if (!data) {
            throw std::runtime_error("a picture cannot be read");
        }
        sketch.images.push_back({package::WholeNumber(i.at("id")), package::WholeNumber(i.at("line")), i.at("name").get<std::string>(),
                                 std::make_shared<const std::string>(std::move(*data)), i.at("aspect").get<double>(),
                                 i.at("opacity").get<double>()});
    }
    for (const auto& t : j.value("texts", json::array())) {
        SketchText text{package::WholeNumber(t.at("id")), package::WholeNumber(t.at("anchor")), t.at("text").get<std::string>(),
                        t.at("font").get<std::string>(), t.at("height").get<double>(),
                        t.at("angle").get<double>(), {}};
        for (const auto& c : t.at("outlines")) {
            kernel::ProfileCurve curve;
            curve.kind = ValueOf(kCurveKinds, c.at("kind").get<std::string>());
            for (const auto& p : c.at("points")) {
                curve.points.push_back({p.at(0).get<double>(), p.at(1).get<double>()});
            }
            text.outlines.push_back(std::move(curve));
        }
        sketch.texts.push_back(std::move(text));
    }
    return sketch;
}

/// An extrusion or cut in both directions
bool GoesBothWays(const FeatureNode& f) {
    const auto side = f.parameters.find(param::kSide);
    return (f.type == FeatureType::ExtrudeSketch || f.type == FeatureType::CutParts) && side != f.parameters.end() &&
           side->second >= static_cast<double>(ExtrudeSide::BothSides);
}

json ToJson(const FeatureNode& f) {
    json j;
    j["id"] = f.id;
    j["name"] = f.name;
    j["type"] = NameOf(kFeatureTypes, f.type);
    j["outputBody"] = f.outputBodyId;
    j["targetBody"] = f.targetBodyId;
    j["targetFace"] = f.targetFaceId;
    j["targetFaces"] = f.targetFaceIds;
    j["targetEdges"] = f.targetEdgeIds;
    j["toolBody"] = f.toolBodyId;
    j["toolBodies"] = f.toolBodyIds;
    j["toolFace"] = f.toolFaceId;
    if (!f.toolEdgeIds.empty()) {
        j["toolEdges"] = f.toolEdgeIds;
    }
    j["reference"] = f.referenceFeatureId;
    if (!f.referenceFeatureIds.empty()) {
        j["references"] = f.referenceFeatureIds;
    }
    for (const auto& area : f.areas) {
        j["areas"].push_back({{"inside", {Finite(area.inside.u), Finite(area.inside.v)}}, {"border", area.border}});
    }
    j["boolean"] = NameOf(kBooleanOps, f.booleanOp);
    j["origin"] = ToJson(f.origin);
    j["direction"] = ToJson(f.direction);
    j["plane"] = {{"origin", ToJson(f.plane.origin)},
                  {"normal", ToJson(f.plane.normal)},
                  {"xDir", ToJson(f.plane.xDir)}};
    j["polygon"] = json::array();
    for (const auto& p : f.polygon) {
        j["polygon"].push_back(json::array({Finite(p.u), Finite(p.v)}));
    }
    j["parameters"] = json::object();
    for (const auto& [name, value] : f.parameters) {
        j["parameters"][name] = Finite(value);
    }
    if (f.placedFromArea) {
        j["placedFromArea"] = true;
    }
    if (GoesBothWays(f) && !f.inTwoHalves) {
        j["onePiece"] = true;
    }
    j["suppressed"] = f.suppressed;
    if (!f.skippedCopies.empty()) {
        j["skippedCopies"] = f.skippedCopies;
    }
    for (const auto& row : f.law) {
        j["law"].push_back({{"at", row.at}, {"scale", row.scale}, {"twistDeg", row.twistDegrees}});
    }
    if (!f.matchedPlaces.empty()) {
        j["matchedPlaces"] = f.matchedPlaces;
    }
    for (const auto& move : f.pointMoves) {
        j["pointMoves"].push_back({{"row", move.row}, {"column", move.column}, {"by", ToJson(move.offset)}});
    }
    for (const auto& place : f.places) {
        j["places"].push_back(ToJson(place));
    }
    if (f.heights) {
        j["heights"] = {{"width", f.heights->width}, {"height", f.heights->height}, {"levels", EncodeBase64(f.heights->levels)}};
    }
    if (!f.formulas.empty()) {
        j["formulas"] = f.formulas;
    }
    if (!f.suppressedWith.empty()) {
        j["suppressedWith"] = f.suppressedWith;
    }
    if (f.notLoaded) {
        j["notLoaded"] = true;
    }
    if (f.rolledBack) {
        j["rolledBack"] = true;
    }
    if (!f.error.empty()) {
        j["error"] = f.error; // Tells a later load that this feature was already failing.
    }
    if (f.importedBrep) {
        j["brep"] = *f.importedBrep;
    }
    if (!f.componentFile.empty()) {
        j["component"] = f.componentFile;
    }
    if (!f.componentContent.empty()) {
        j["componentContent"] = f.componentContent;
    }
    if (!f.componentConfiguration.empty()) {
        j["configuration"] = f.componentConfiguration;
    }
    if (!f.sourceId.empty()) {
        j["source"] = f.sourceId;
    }
    if (!f.derivedParameters.empty()) {
        j["derivedParameters"] = f.derivedParameters;
    }
    for (const auto& frame : f.frames) {
        j["frames"].push_back({ToJson(frame.origin), ToJson(frame.normal), ToJson(frame.xDir)});
    }
    if (!f.text.empty()) {
        j["text"] = f.text;
    }
    if (f.picture) {
        j["picture"] = {{"name", f.picture->name}, {"aspect", Finite(f.picture->aspect)}, {"data", EncodeBase64(f.picture->data)}};
    }
    if (f.cage) {
        j["cage"] = ToJson(*f.cage);
    }
    if (f.sketch) {
        j["sketch"] = ToJson(*f.sketch);
    }
    if (f.space) {
        j["space"] = ToJson(*f.space);
    }
    if (!f.curves.IsNull()) {
        // A file opens without a rebuild, and then the 3D view needs them.
        auto curves = kernel::KernelAdapter::SerializeBrep(f.curves);
        if (!curves) {
            throw std::runtime_error(curves.error);
        }
        j["curves"] = std::move(curves.value);
    }
    if (f.harness) {
        j["harness"] = ToJson(*f.harness);
    }
    if (f.layup) {
        j["plies"] = ToJson(*f.layup);
    }
    return j;
}

FeatureNode FeatureFrom(const json& j) {
    FeatureNode f;
    f.id = j.at("id").get<std::string>();
    f.name = j.at("name").get<std::string>();
    f.type = ValueOf(kFeatureTypes, j.at("type").get<std::string>());
    f.outputBodyId = j.at("outputBody").get<std::string>();
    f.targetBodyId = j.at("targetBody").get<std::string>();
    f.targetFaceId = j.at("targetFace").get<std::string>();
    f.targetFaceIds = j.at("targetFaces").get<std::vector<std::string>>();
    f.targetEdgeIds = j.at("targetEdges").get<std::vector<std::string>>();
    f.toolBodyId = j.at("toolBody").get<std::string>();
    f.toolBodyIds = j.at("toolBodies").get<std::vector<std::string>>();
    f.toolFaceId = j.at("toolFace").get<std::string>();
    f.toolEdgeIds = j.value("toolEdges", std::vector<std::string>());
    f.referenceFeatureId = j.at("reference").get<std::string>();
    f.referenceFeatureIds = j.value("references", std::vector<std::string>());
    for (const auto& area : j.value("areas", json::array())) {
        const auto& inside = area.at("inside");
        f.areas.push_back({{inside.at(0).get<double>(), inside.at(1).get<double>()}, package::WholeNumbers(area.at("border"))});
    }
    f.booleanOp = ValueOf(kBooleanOps, j.at("boolean").get<std::string>());
    f.origin = Vec3From(j.at("origin"));
    f.direction = Vec3From(j.at("direction"));
    const json& plane = j.at("plane");
    f.plane = {Vec3From(plane.at("origin")), Vec3From(plane.at("normal")), Vec3From(plane.at("xDir"))};
    for (const auto& p : j.at("polygon")) {
        f.polygon.push_back({p.at(0).get<double>(), p.at(1).get<double>()});
    }
    f.parameters = j.at("parameters").get<std::map<std::string, double>>();
    f.placedFromArea = j.value("placedFromArea", false);
    f.inTwoHalves = GoesBothWays(f) && !j.value("onePiece", false);
    f.suppressed = j.at("suppressed").get<bool>();
    f.skippedCopies = j.value("skippedCopies", std::vector<int>());
    f.matchedPlaces = j.value("matchedPlaces", std::vector<kernel::MatchedPlaces>());
    if (const auto law = j.find("law"); law != j.end()) {
        for (const auto& row : *law) {
            f.law.push_back({row.at("at").get<double>(), row.at("scale").get<double>(), row.at("twistDeg").get<double>()});
        }
    }
    if (const auto moves = j.find("pointMoves"); moves != j.end()) {
        for (const auto& move : *moves) {
            f.pointMoves.push_back({package::WholeNumber(move.at("row")), package::WholeNumber(move.at("column")), Vec3From(move.at("by"))});
        }
    }
    if (const auto places = j.find("places"); places != j.end()) {
        for (const auto& place : *places) {
            f.places.push_back(Vec3From(place));
        }
    }
    if (const auto heights = j.find("heights"); heights != j.end()) {
        auto levels = DecodeBase64(heights->at("levels").get_ref<const std::string&>());
        meshedit::HeightMap map{package::WholeNumber(heights->at("width")), package::WholeNumber(heights->at("height")), levels ? std::move(*levels) : std::string()};
        if (!map.IsValid()) {
            throw std::runtime_error("The picture of a texture is damaged");
        }
        f.heights = std::make_shared<const meshedit::HeightMap>(std::move(map));
    }
    f.formulas = j.value("formulas", std::map<std::string, std::string>());
    f.suppressedWith = j.value("suppressedWith", std::string());
    f.notLoaded = f.suppressed && f.type == FeatureType::Component && j.value("notLoaded", false);
    f.rolledBack = j.value("rolledBack", false);
    f.error = j.value("error", std::string());
    if (const auto brep = j.find("brep"); brep != j.end()) {
        f.importedBrep = std::make_shared<const std::string>(brep->get<std::string>());
    }
    f.componentFile = j.value("component", std::string());
    f.componentContent = j.value("componentContent", std::string());
    f.componentConfiguration = j.value("configuration", std::string());
    f.sourceId = j.value("source", std::string());
    f.text = j.value("text", std::string());
    if (const auto picture = j.find("picture"); picture != j.end()) {
        auto data = DecodeBase64(picture->at("data").get_ref<const std::string&>());
        if (!data) {
            throw std::runtime_error("a picture cannot be read");
        }
        f.picture = std::make_shared<const PictureFile>(PictureFile{picture->at("name").get<std::string>(), std::move(*data), picture->at("aspect").get<double>()});
    }
    f.derivedParameters = j.value("derivedParameters", std::map<std::string, std::string>());
    if (const auto frames = j.find("frames"); frames != j.end()) {
        for (const auto& frame : *frames) {
            f.frames.push_back({Vec3From(frame.at(0)), Vec3From(frame.at(1)), Vec3From(frame.at(2))});
        }
    }
    if (const auto plies = j.find("plies"); plies != j.end()) {
        f.layup = std::make_shared<const Layup>(LayupFrom(*plies));
    }
    if (const auto harness = j.find("harness"); harness != j.end()) {
        f.harness = std::make_shared<const generators::HarnessPlan>(HarnessFrom(*harness));
    }
    if (const auto cage = j.find("cage"); cage != j.end()) {
        f.cage = std::make_shared<const freeform::Cage>(CageFrom(*cage));
    }
    if (const auto sketch = j.find("sketch"); sketch != j.end()) {
        f.sketch = std::make_shared<const SketchData>(SketchFrom(*sketch));
    }
    if (const auto space = j.find("space"); space != j.end()) {
        f.space = std::make_shared<const SpaceSketch>(SpaceSketchFrom(*space));
    }
    if (const auto curves = j.find("curves"); curves != j.end()) {
        auto shape = kernel::KernelAdapter::DeserializeBrep(curves->get<std::string>());
        if (!shape) {
            throw std::runtime_error(shape.error);
        }
        f.curves = std::move(shape.value);
    }
    return f;
}

/// Stands for the features as they are in a file. A plain FNV-1a hash: it notices an edit by another
/// program, and is no protection against someone who changes both.
std::string HistoryOf(const json& document) {
    std::uint64_t hash = 0xcbf29ce484222325U;
    for (const char c : document.at("features").dump()) {
        hash = (hash ^ static_cast<unsigned char>(c)) * 0x100000001b3U;
    }
    std::array<char, 17> text{};
    std::snprintf(text.data(), text.size(), "%016llx", static_cast<unsigned long long>(hash));
    return text.data();
}

kernel::Result<json> DocumentToJson(const DocumentState& state) {
    using Out = kernel::Result<json>;
    try {
        json j;
        j["format"] = kFormatName;
        j["version"] = kDocumentFileVersion;
        j["nextFeature"] = state.nextFeatureNum;
        j["nextBody"] = state.nextBodyNum;
        j["features"] = json::array();
        for (const auto& f : state.features) {
            j["features"].push_back(ToJson(f));
        }
        j["parameters"] = state.parameterExpressions;
        j["boundaryGroups"] = json::array();
        for (const auto& g : state.boundaryGroups) {
            j["boundaryGroups"].push_back({{"name", g.groupName}, {"body", g.bodyId}, {"faces", g.faceIds}});
        }
        j["bodyVolumes"] = json::object();
        for (const auto& [body, volume] : state.bodyVolumes) {
            j["bodyVolumes"][body] = Finite(volume);
        }
        if (!state.configurations.rows.empty()) {
            json rows = json::array();
            for (const auto& row : state.configurations.rows) {
                rows.push_back({{"name", row.name}, {"parameters", row.parameters}, {"suppressed", row.suppressed}});
                if (!row.properties.empty()) {
                    rows.back()["properties"] = row.properties;
                }
                if (!row.versions.empty()) {
                    rows.back()["versions"] = row.versions;
                }
            }
            j["configurations"] = {{"parameters", state.configurations.parameters},
                                   {"features", state.configurations.features},
                                   {"active", state.configurations.active},
                                   {"rows", rows}};
            if (!state.configurations.components.empty()) {
                j["configurations"]["components"] = state.configurations.components;
            }
            if (!state.configurations.properties.empty()) {
                j["configurations"]["properties"] = state.configurations.properties;
            }
        }
        for (const auto& rule : state.rules) {
            j["rules"].push_back({{"name", rule.name}, {"text", rule.text}, {"enabled", rule.enabled}});
        }
        if (!state.records.empty()) {
            j["records"] = package::ValuesFor<json>(state.records);
        }
        if (!state.animation.actions.empty()) {
            j["animation"] = AnimationToJson(state.animation);
        }
        j["properties"] = package::ValuesFor<json>(state.properties);
        return Out::Success(std::move(j));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("Cannot save: ") + ex.what());
    }
}

kernel::Result<std::string> TextOf(const json& document) {
    try {
        return kernel::Result<std::string>::Success(document.dump(1));
    } catch (const std::exception& ex) { // Text that is not UTF-8
        return kernel::Result<std::string>::Failure(std::string("Cannot save: ") + ex.what());
    }
}

kernel::Result<DocumentState> DocumentFromJson(json j) {
    using Out = kernel::Result<DocumentState>;
    if (!j.is_object() || j.value("format", json()) != kFormatName) {
        return Out::Failure("This file is not a SPARK3D document");
    }
    try {
        if (auto problem = Migrate(j, DocumentMigrations(), kDocumentFileVersion, "document"); !problem.empty()) {
            return Out::Failure(std::move(problem));
        }
        DocumentState state;
        state.nextFeatureNum = package::WholeNumber(j.at("nextFeature"));
        state.nextBodyNum = package::WholeNumber(j.at("nextBody"));
        for (const auto& f : j.at("features")) {
            state.features.push_back(FeatureFrom(f));
        }
        state.parameterExpressions = j.at("parameters").get<std::map<std::string, std::string>>();
        for (const auto& g : j.at("boundaryGroups")) {
            state.boundaryGroups.push_back({g.at("name").get<std::string>(), g.at("body").get<std::string>(),
                                            g.at("faces").get<std::vector<std::string>>()});
        }
        state.bodyVolumes = j.at("bodyVolumes").get<std::map<std::string, double>>();
        if (const auto table = j.find("configurations"); table != j.end()) {
            auto& to = state.configurations;
            to.parameters = table->at("parameters").get<std::vector<std::string>>();
            to.features = table->at("features").get<std::vector<std::string>>();
            to.active = table->at("active").get<std::string>();
            to.properties = table->value("properties", std::vector<std::string>());
            to.components = table->value("components", std::vector<std::string>());
            for (const auto& row : table->at("rows")) {
                auto& read = to.rows.emplace_back();
                read.name = row.at("name").get<std::string>();
                const auto formulas = row.at("parameters").get<std::map<std::string, std::string>>();
                const auto suppressed = row.at("suppressed").get<std::map<std::string, bool>>();
                for (const auto& name : to.parameters) {
                    read.parameters[name] = formulas.at(name);
                }
                for (const auto& id : to.features) {
                    read.suppressed[id] = suppressed.at(id);
                }
                const auto texts = row.value("properties", std::map<std::string, std::string>());
                for (const auto& name : to.properties) {
                    read.properties[name] = texts.at(name);
                }
                const auto versions = row.value("versions", std::map<std::string, std::string>());
                for (const auto& id : to.components) {
                    read.versions[id] = versions.at(id);
                }
            }
        }
        if (const auto rules = j.find("rules"); rules != j.end()) {
            for (const auto& rule : *rules) {
                state.rules.push_back({rule.at("name").get<std::string>(), rule.at("text").get<std::string>(),
                                       rule.at("enabled").get<bool>()});
            }
        }
        if (const auto records = j.find("records"); records != j.end()) {
            state.records = package::TextsFrom(*records);
        }
        if (const auto actions = j.find("animation"); actions != j.end()) {
            state.animation = AnimationFromJson(*actions);
        }
        state.properties = package::TextsFrom(j.at("properties"));
        return Out::Success(std::move(state));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The document is damaged: ") + ex.what());
    }
}

} // namespace

bool SameFeatures(const std::vector<FeatureNode>& a, const std::vector<FeatureNode>& b) {
    if (a.size() != b.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i) {
        FeatureNode left = a[i];
        FeatureNode right = b[i];
        if (left.importedBrep == right.importedBrep) { // Often long, and usually shared
            left.importedBrep = nullptr;
            right.importedBrep = nullptr;
        }
        if (left.component != right.component || ToJson(left) != ToJson(right)) {
            return false;
        }
    }
    return true;
}

package::Kind KindOf(const DocumentState& state) {
    const auto started = state.properties.find(kAssemblyProperty);
    const bool isAssembly = (started != state.properties.end() && !started->second.empty()) ||
                            std::any_of(state.features.begin(), state.features.end(), [](const auto& f) { return f.type == FeatureType::Component; });
    return isAssembly ? package::Kind::Assembly : package::Kind::Part;
}

kernel::Result<std::string> SerializeDocument(const DocumentState& state) {
    const auto j = DocumentToJson(state);
    return j ? TextOf(j.value) : kernel::Result<std::string>::Failure(j.error);
}

kernel::Result<DocumentState> ParseDocument(std::string_view text) {
    return DocumentFromJson(json::parse(text, nullptr, false));
}

std::string FeatureTypeName(FeatureType type) {
    return NameOf(kFeatureTypes, type);
}

std::vector<FeatureType> FeatureTypes() {
    std::vector<FeatureType> types;
    for (const auto& entry : kFeatureTypes) {
        types.push_back(entry.value);
    }
    return types;
}

std::string SerializeSketch(const SketchData& sketch) {
    return ToJson(sketch).dump();
}

kernel::Result<SketchData> ParseSketch(std::string_view text) {
    using Out = kernel::Result<SketchData>;
    try {
        return Out::Success(SketchFrom(json::parse(text)));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The sketch is damaged: ") + ex.what());
    }
}

std::string SerializeSpaceSketch(const SpaceSketch& sketch) {
    return ToJson(sketch).dump();
}

kernel::Result<SpaceSketch> ParseSpaceSketch(std::string_view text) {
    using Out = kernel::Result<SpaceSketch>;
    try {
        auto sketch = SpaceSketchFrom(json::parse(text));
        auto damage = CheckSpaceSketch(sketch);
        return damage.empty() ? Out::Success(std::move(sketch)) : Out::Failure(std::move(damage));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The 3D sketch is damaged: ") + ex.what());
    }
}

std::string SerializeHarness(const generators::HarnessPlan& plan) {
    return ToJson(plan).dump();
}

kernel::Result<generators::HarnessPlan> ParseHarness(std::string_view text) {
    using Out = kernel::Result<generators::HarnessPlan>;
    try {
        return Out::Success(HarnessFrom(json::parse(text)));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The wires are damaged: ") + ex.what());
    }
}

std::string SerializeLayup(const Layup& layup) {
    return ToJson(layup).dump();
}

kernel::Result<Layup> ParseLayup(std::string_view text) {
    using Out = kernel::Result<Layup>;
    try {
        return Out::Success(LayupFrom(json::parse(text)));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The layers are damaged: ") + ex.what());
    }
}

std::string SerializeCage(const freeform::Cage& cage) {
    return ToJson(cage).dump();
}

kernel::Result<freeform::Cage> ParseCage(std::string_view text) {
    using Out = kernel::Result<freeform::Cage>;
    try {
        return Out::Success(CageFrom(json::parse(text)));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The form is damaged: ") + ex.what());
    }
}

kernel::Result<bool> SaveDocument(const DocumentState& state, const std::filesystem::path& path, LinkedCopies copies) {
    using Out = kernel::Result<bool>;
    DocumentState written = state;
    auto linked = NoteLinkedParts(written.features, path, copies);
    for (auto& f : written.features) {
        if (!f.componentFile.empty() && !generators::IsLibraryKey(f.componentFile)) {
            f.componentFile = NameFrom(path, f.componentFile);
        }
    }
    NamePointCloudsFrom(written.records, path);
    const auto j = DocumentToJson(written);
    const auto text = j ? TextOf(j.value) : kernel::Result<std::string>::Failure(j.error);
    if (!text) {
        return Out::Failure(text.error);
    }
    std::vector<package::Entry> entries{{std::string(package::kDocumentEntry), text.value, kDocumentFileVersion}};
    if (state.finished && SameFeatures(state.finished->features, state.features)) {
        const std::string history = HistoryOf(j.value);
        auto shapes = state.finished->displayOnly ? StoreShownBodies(*state.finished, history, written.features, path)
                                                  : StoreBodies(*state.finished, history);
        std::move(shapes.begin(), shapes.end(), std::back_inserter(entries));
    }
    std::move(linked.begin(), linked.end(), std::back_inserter(entries));
    return SaveEntries(path, KindOf(state), entries, "document");
}

kernel::Result<std::string> ReadDocumentText(const std::filesystem::path& path) {
    using Out = kernel::Result<std::string>;
    auto opened = OpenEntries(path, package::kDocumentEntry, "document");
    return opened ? Out::Success(std::move(opened.value.text)) : Out::Failure(opened.error);
}

namespace {

/// The document of a file, with its finished bodies when they still belong to it, and with whole paths of other files
kernel::Result<DocumentState> ReadState(const std::filesystem::path& path) {
    const auto opened = OpenEntries(path, package::kDocumentEntry, "document");
    if (!opened) {
        return kernel::Result<DocumentState>::Failure(opened.error);
    }
    json j = json::parse(opened.value.text, nullptr, false);
    const auto& entries = opened.value.entries;
    // Of the features as they are in the file, before an older version is brought up to date
    const bool hasBodies = entries && entries->Has(package::kShapesEntry) && j.is_object() && j.contains("features");
    const std::string history = hasBodies ? HistoryOf(j) : std::string();
    auto state = DocumentFromJson(std::move(j));
    if (state && hasBodies) {
        state.value.finished = ReadBodies(*entries, history, state.value);
    }
    if (!state) {
        return state;
    }
    for (auto& f : state.value.features) {
        if (!f.componentFile.empty() && !generators::IsLibraryKey(f.componentFile)) {
            f.componentFile = LinkedFile(path, f.componentFile);
        }
    }
    if (entries) {
        UseCopies(state.value.features, *entries, path);
    }
    return state;
}

} // namespace

kernel::Result<DocumentState> LoadDocumentWithoutParts(const std::filesystem::path& path, ComponentLibrary& library) {
    auto state = ReadState(path);
    if (!state) {
        return state;
    }
    FindPointClouds(state.value.records, path);
    for (auto& f : state.value.features) {
        if (!library.TakesCopies()) {
            f.componentCopy.clear();
        }
        if (!f.componentFile.empty()) {
            f.component = f.type == FeatureType::Component && !generators::IsLibraryKey(f.componentFile) ? library.StandIn(f)
                                                                                                         : library.Load(f);
        }
    }
    return state;
}

kernel::Result<kernel::Shape> ReadPartShape(const std::filesystem::path& path) {
    using Out = kernel::Result<kernel::Shape>;
    auto state = ReadState(path);
    if (!state) {
        return Out::Failure(state.error);
    }
    std::vector<kernel::Shape> shapes;
    if (const auto& stored = state.value.finished) {
        for (const auto& body : stored->bodies) {
            shapes.push_back(body.shape);
        }
    }
    if (shapes.empty()) {
        ComponentLibrary library;
        for (auto& f : state.value.features) {
            if (!f.componentFile.empty()) {
                if (!generators::IsLibraryKey(f.componentFile)) {
                    return Out::Failure("The document uses other files");
                }
                f.component = library.Load(f);
            }
        }
        DocumentSession session;
        if (const auto opened = session.LoadState(state.value); !opened.ok) {
            return Out::Failure(opened.error);
        }
        for (const auto& body : session.ListBodies()) {
            if (auto shape = session.GetBodyShape(body.id)) {
                shapes.push_back(std::move(shape.value));
            }
        }
    }
    return shapes.empty() ? Out::Failure("The document has no bodies") : kernel::MakeCompound(shapes);
}

void LeaveOutParts(DocumentState& state, const std::set<std::string>& featureIds, ComponentLibrary& library) {
    const auto* version = state.configurations.Find(state.configurations.active);
    const auto isOff = [&](const std::string& id) {
        const auto cell = version ? version->suppressed.find(id) : std::map<std::string, bool>::const_iterator{};
        return version && cell != version->suppressed.end() && cell->second;
    };
    for (auto& f : state.features) {
        if (f.type != FeatureType::Component) {
            continue;
        }
        if (featureIds.contains(f.id) && (!f.suppressed || f.notLoaded)) {
            f.suppressed = f.notLoaded = true;
            f.suppressedWith.clear();
            f.component = library.StandIn(f);
            continue;
        }
        if (std::exchange(f.notLoaded, false)) {
            f.suppressed = isOff(f.id);
            for (auto& other : state.features) {
                if (!f.suppressed && other.suppressedWith == f.id) {
                    other.suppressed = isOff(other.id);
                    other.suppressedWith.clear();
                }
            }
        }
        if (f.component && f.component->read) {
            f.component = library.Load(f);
        }
    }
}

kernel::Result<DocumentState> LoadDocument(const std::filesystem::path& path, ComponentLibrary* library) {
    ComponentLibrary own;
    auto& used = library ? *library : own;
    auto state = LoadDocumentWithoutParts(path, used);
    if (state) {
        LeaveOutParts(state.value, {}, used);
    }
    return state;
}

} // namespace spark3d::document
