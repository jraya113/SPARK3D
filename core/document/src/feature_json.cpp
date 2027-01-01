#include "feature_json.hpp"

#include "base64.hpp"
#include "json_names.hpp"
#include "shape_json.hpp"
#include "sketch_json.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/layup.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/generators/harness_plan.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <array>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::document {

using nlohmann::json;

namespace {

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

/// Whether the feature offsets faces, so that the order of its new faces matters, see FeatureNode::inLibraryOrder.
bool MakesOffsets(FeatureType type) {
    switch (type) {
    case FeatureType::Shell:
    case FeatureType::ThickenFace:
    case FeatureType::OffsetSurface:
    case FeatureType::CopyObject:
    case FeatureType::MoldedPart:
    case FeatureType::CompositeLayup:
    case FeatureType::Weld: return true;
    default: return false;
    }
}

/// An extrusion or cut in both directions
bool GoesBothWays(const FeatureNode& f) {
    const auto side = f.parameters.find(param::kSide);
    return (f.type == FeatureType::ExtrudeSketch || f.type == FeatureType::CutParts) && side != f.parameters.end() &&
           side->second >= static_cast<double>(ExtrudeSide::BothSides);
}

} // namespace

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
    if (MakesOffsets(f.type) && !f.inLibraryOrder) {
        j["steadyFaces"] = true;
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
    for (const auto& name : f.madeNames) {
        j[name.isEdge ? "madeEdges" : "madeFaces"].push_back({{"id", name.id}, {"from", name.from}});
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
    f.inLibraryOrder = MakesOffsets(f.type) && !j.value("steadyFaces", false);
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
    for (const bool isEdge : {false, true}) {
        if (const auto names = j.find(isEdge ? "madeEdges" : "madeFaces"); names != j.end()) {
            for (const auto& name : *names) {
                f.madeNames.push_back({name.at("id").get<std::string>(), name.at("from").get<std::vector<std::string>>(), isEdge});
            }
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

} // namespace spark3d::document
