#include "spark3d/trade/part_maker.hpp"

#include "spark3d/document/feature_params.hpp"
#include "vectors.hpp"

#include <cmath>
#include <memory>
#include <numbers>
#include <utility>

namespace spark3d::trade {

using document::FeatureNode;
using document::FeatureType;
using kernel::BooleanOp;
using kernel::Plane3;
namespace param = document::param;

namespace {

/// A document moves the origin of a sketch as close as it can to its own, and turns it upright. So the sketch gets an
/// offset and a turn that take it back to where it was drawn.
void PutOn(FeatureNode& sketch, const Plane3& plane) {
    const Vec3& normal = plane.normal;
    const Vec3 up = std::abs(normal.z) < 0.999 ? Vec3{0.0, 0.0, 1.0} : Vec3{0.0, 1.0, 0.0};
    Vec3 x = Cross(up, normal);
    x = x * (1.0 / Length(x));
    const Vec3 y = Cross(normal, x);
    if (normal.z > 1.0 - 1.0e-12) {
        sketch.parameters[param::kPlane] = static_cast<double>(document::StandardPlane::XY);
        sketch.parameters[param::kOffset] = plane.origin.z;
    } else {
        sketch.parameters[param::kPlane] = static_cast<double>(document::StandardPlane::Free);
        sketch.plane = plane;
    }
    const auto put = [&](const char* name, double value) {
        if (std::abs(value) > 1.0e-9) {
            sketch.parameters[name] = value;
        }
    };
    put(param::kPlaceU, Dot(plane.origin, x));
    put(param::kPlaceV, Dot(plane.origin, y));
    put(param::kPlaceDeg, std::atan2(Dot(plane.xDir, y), Dot(plane.xDir, x)) * 180.0 / std::numbers::pi);
}

} // namespace

PartMaker::PartMaker(document::ICommandSession& session, const Plane3& place)
    : session_(session),
      place_(place) {}

Vec3 PartMaker::Turned(const Vec3& direction) const {
    return place_.xDir * direction.x + Cross(place_.normal, place_.xDir) * direction.y + place_.normal * direction.z;
}

Vec3 PartMaker::InModel(const Vec3& point) const {
    return place_.origin + Turned(point);
}

Plane3 PartMaker::InModel(const Plane3& plane) const {
    return {InModel(plane.origin), Turned(plane.normal), Turned(plane.xDir)};
}

std::string PartMaker::Feature(const FeatureNode& feature) {
    const auto added = session_.AddFeature(feature);
    if (!added.ok) {
        throw TradeError(feature.name + ": " + added.error);
    }
    return session_.ListFeatures().back().id;
}

std::string PartMaker::NewBody() {
    bodies_.push_back(session_.ListFeatures().back().outputBodyId);
    return bodies_.back();
}

std::string PartMaker::Box(const std::string& name, const Vec3& corner, const Vec3& size) {
    const bool isStraight = std::abs(place_.normal.z - 1.0) < 1.0e-12 && std::abs(place_.xDir.x - 1.0) < 1.0e-12;
    if (!isStraight) { // A box always lies along the axes.
        return Extrude(name, LevelAt(corner.z), Outline().Rectangle({corner.x + 0.5 * size.x, corner.y + 0.5 * size.y}, size.x, size.y), size.z);
    }
    FeatureNode box;
    box.type = FeatureType::Box;
    box.name = name;
    box.origin = InModel(corner);
    box.parameters = {{param::kDx, size.x}, {param::kDy, size.y}, {param::kDz, size.z}};
    Feature(box);
    return NewBody();
}

std::string PartMaker::Sketch(const std::string& name, const Plane3& plane, const Outline& outline) {
    FeatureNode sketch;
    sketch.type = FeatureType::Sketch;
    sketch.name = name + " sketch";
    PutOn(sketch, InModel(plane));
    sketch.sketch = std::make_shared<const document::SketchData>(outline.Sketch());
    return Feature(sketch);
}

std::string PartMaker::Push(const std::string& name, const Plane3& plane, const Outline& outline, double height, double taperDeg,
                            const std::string& body, BooleanOp how) {
    FeatureNode solid;
    solid.type = FeatureType::ExtrudeSketch;
    solid.name = name;
    solid.referenceFeatureId = Sketch(name, plane, outline);
    solid.targetBodyId = body;
    solid.booleanOp = how;
    solid.parameters[param::kDistance] = height;
    if (taperDeg != 0.0) {
        solid.parameters[param::kTaperDeg] = taperDeg;
    }
    Feature(solid);
    return body.empty() ? NewBody() : body;
}

std::string PartMaker::Extrude(const std::string& name, const Plane3& plane, const Outline& outline, double height, double taperDeg) {
    return Push(name, plane, outline, height, taperDeg, {}, BooleanOp::Fuse);
}

void PartMaker::Add(const std::string& name, const std::string& body, const Plane3& plane, const Outline& outline, double height, double taperDeg) {
    Push(name, plane, outline, height, taperDeg, body, BooleanOp::Fuse);
}

void PartMaker::Cut(const std::string& name, const std::string& body, const Plane3& plane, const Outline& outline, double height, double taperDeg) {
    Push(name, plane, outline, height, taperDeg, body, BooleanOp::Cut);
}

void PartMaker::Keep(const std::string& name, const std::string& body, const Plane3& plane, const Outline& outline, double height) {
    Push(name, plane, outline, height, 0.0, body, BooleanOp::Common);
}

std::string PartMaker::AddLoft(const std::string& name, const std::string& body, const std::vector<std::pair<Plane3, Outline>>& sections) {
    FeatureNode loft;
    loft.type = FeatureType::LoftSketch;
    loft.name = name;
    loft.targetBodyId = body;
    loft.booleanOp = BooleanOp::Fuse;
    for (std::size_t i = 0; i < sections.size(); ++i) {
        loft.referenceFeatureIds.push_back(Sketch(name + " " + std::to_string(i + 1), sections[i].first, sections[i].second));
    }
    return Feature(loft);
}

void PartMaker::Repeat(const std::string& name, const std::string& body, const std::string& feature, int count) {
    FeatureNode pattern;
    pattern.type = FeatureType::PatternCircular;
    pattern.name = name;
    pattern.targetBodyId = body;
    pattern.referenceFeatureIds = {feature};
    pattern.parameters = {{param::kCount, static_cast<double>(count)}, {param::kAngleDeg, 360.0}};
    pattern.toolBodyId = body;
    for (const auto& face : session_.ListFaces(body)) {
        if (face.info.surfaceType == kernel::FaceSurfaceType::Cylinder) {
            pattern.toolFaceId = face.id;
            break;
        }
    }
    Feature(pattern);
}

Plane3 LevelAt(double z, double x, double y) {
    return {{x, y, z}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
}

} // namespace spark3d::trade
