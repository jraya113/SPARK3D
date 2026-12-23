#include "spark3d/document/glue_joints.hpp"

#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/bonded_area.hpp"

#include <algorithm>

namespace spark3d::document {

namespace {

double ParameterOf(const FeatureNode& f, const char* name, double other) {
    const auto found = f.parameters.find(name);
    return found == f.parameters.end() ? other : found->second;
}

} // namespace

double WidestGlueGap(double layer) {
    return std::max(0.1, 2.0 * layer);
}

kernel::Result<GlueJointFacts> DescribeGlueJoint(const ICommandSession& session, const FeatureNode& joint) {
    using Out = kernel::Result<GlueJointFacts>;
    const auto body = session.GetBodyShape(joint.targetBodyId);
    const auto other = session.GetBodyShape(joint.toolBodyId);
    if (!body || !other) {
        return Out::Failure(body ? other.error : body.error);
    }
    std::vector<int> faces;
    for (const auto& id : joint.targetFaceIds) {
        const auto index = session.ResolveFaceIndex(joint.targetBodyId, id);
        if (!index) {
            return Out::Failure("A face of the glue joint is not there any more");
        }
        faces.push_back(*index);
    }
    GlueJointFacts facts;
    facts.featureId = joint.id;
    facts.glue = joint.text;
    facts.layer = ParameterOf(joint, param::kThickness, 0.1);
    const auto found = kernel::FindBondedArea(body.value, faces, other.value, WidestGlueGap(facts.layer));
    if (!found) {
        return Out::Failure(found.error);
    }
    facts.area = found.value.area;
    facts.volume = facts.area * facts.layer * (1.0 + 0.01 * ParameterOf(joint, param::kSurplus, 20.0));
    facts.shearLoad = facts.area * ParameterOf(joint, param::kShearStrength, 0.0);
    return Out::Success(std::move(facts));
}

} // namespace spark3d::document
