#include "feature_list.hpp"

#include "profile_sketch.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <gp_Ax2.hxx>

#include <algorithm>
#include <cmath>

namespace spark3d::recognition {

using document::FeatureNode;
using document::FeatureType;
using kernel::Plane3;
namespace param = document::param;

gp_Dir DirectionOf(const kernel::Vec3& v) {
    return {v.x, v.y, v.z};
}

gp_Pnt PointOf(const kernel::Vec3& v) {
    return {v.x, v.y, v.z};
}

bool HasVolume(const TopoDS_Shape& body, double wanted, double slack) {
    return !body.IsNull() && std::abs(VolumeOf(body) - wanted) <= std::max(2.0e-6 * wanted, (3.0e-5 + slack) * AreaOf(body));
}

FeatureList::FeatureList(std::string bodyId, int firstNumber, SizeRule rule)
    : bodyId_(std::move(bodyId)), nextNumber_(firstNumber), rule_(std::move(rule)) {}

TopoDS_Shape FeatureList::Body() const {
    const auto shape = session_->GetBodyShape(bodyId_);
    return shape ? kernel::OcctShape(shape.value) : TopoDS_Shape();
}

double FeatureList::CurrentVolume() const {
    const TopoDS_Shape body = Body();
    return body.IsNull() ? 0.0 : VolumeOf(body);
}

FeatureNode FeatureList::NewFeature(FeatureType type, const std::string& name) {
    FeatureNode f;
    f.id = "feat_" + std::to_string(nextNumber_++);
    f.type = type;
    f.name = name + " " + std::to_string(++names_[name]);
    if (features_.empty()) {
        f.outputBodyId = type == FeatureType::Sketch ? "" : bodyId_;
    } else {
        f.targetBodyId = type == FeatureType::Sketch ? "" : bodyId_;
    }
    return f;
}

bool FeatureList::HasBody() const {
    return !session_->ListBodies().empty();
}

void FeatureList::SetBody(FeatureNode& f) const {
    f.outputBodyId = HasBody() ? "" : bodyId_;
    f.targetBodyId = HasBody() ? bodyId_ : "";
}

bool FeatureList::Add(const std::vector<FeatureNode>& nodes, std::optional<double> volume) {
    const auto added = session_->AddFeatures(nodes);
    error_ = added.error;
    if (!added.ok) {
        return false;
    }
    if (volume && !HasVolume(Body(), *volume, rule_.slack)) {
        session_->Undo();
        return false;
    }
    for (const auto& node : nodes) {
        features_.push_back(*session_->GetFeature(node.id));
    }
    return true;
}

void FeatureList::TakeBack(std::size_t nodes) {
    session_->Undo();
    features_.resize(features_.size() - std::min(nodes, features_.size()));
}

FeatureNode FeatureList::SketchAt(const gp_Pnt& at, const gp_Dir& normal, Plane3& plane) {
    FeatureNode f = NewFeature(FeatureType::Sketch, "Sketch");
    SetBody(f);
    f.outputBodyId.clear();
    f.targetBodyId.clear();
    const TopoDS_Shape body = HasBody() ? Body() : TopoDS_Shape();
    const ShapeMap faces = SubShapes(body, TopAbs_FACE);
    if (HasBody()) {
        const double reach = 1.0e-4 + 2.0 * rule_.slack;
        double closest = reach;
        for (const auto& face : session_->ListFaces(bodyId_)) {
            if (face.info.surfaceType != kernel::FaceSurfaceType::Plane ||
                !AreParallel(DirectionOf(face.info.normal), normal) ||
                std::abs(Along(normal, PointOf(face.info.centroid)) - Along(normal, at)) > reach) {
                continue;
            }
            const double distance = DistanceToSurface(at, faces.FindKey(face.currentIndex + 1));
            if (distance < closest) {
                closest = distance;
                f.targetBodyId = bodyId_;
                f.targetFaceId = face.id;
            }
        }
    }
    if (f.targetFaceId.empty()) {
        const std::pair<document::StandardPlane, gp_Dir> mains[] = {
            {document::StandardPlane::XY, gp_Dir(0, 0, 1)},
            {document::StandardPlane::XZ, gp_Dir(0, 1, 0)},
            {document::StandardPlane::YZ, gp_Dir(1, 0, 0)}};
        f.parameters[param::kPlane] = static_cast<double>(document::StandardPlane::Free);
        f.plane = {ToVec(at), ToVec(normal), ToVec(gp_Dir(gp_Ax2(at, normal).XDirection()))};
        for (const auto& [main, direction] : mains) {
            if (AreParallel(direction, normal)) {
                f.parameters[param::kPlane] = static_cast<double>(main);
                f.parameters[param::kOffset] = rule_.Round(Along(direction, at), true);
            }
        }
    }
    f.sketch = std::make_shared<const document::SketchData>();
    const auto found = session_->PlaneForSketch(f);
    plane = found ? found.value : f.plane;
    return f;
}

} // namespace spark3d::recognition
