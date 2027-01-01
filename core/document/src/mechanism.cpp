#include "spark3d/document/mechanism.hpp"

#include "assembly_model.hpp"
#include "spark3d/document/component.hpp"

#include <algorithm>
#include <map>
#include <utility>

namespace spark3d::document {

Mechanism AssemblyModel::AsMechanism() const {
    Mechanism out;
    const auto& now = solver_->Parts();
    for (std::size_t i = 0; i < parts_.size(); ++i) {
        const auto& p = parts_[i];
        out.parts.push_back({p.featureId, p.bodyId, {}, now[i].place, now[i].fixed, p.shape, p.source});
    }
    // One entry for each constraint of the solver, in its order, so that the numbers of the links stay right.
    const auto& all = solver_->Constraints();
    out.held.resize(all.size());
    for (const auto& c : constraints_) {
        if (!c.index) {
            continue;
        }
        auto& held = out.held[*c.index];
        held.featureId = c.featureId;
        held.name = names_.at(c.featureId);
        held.constraint = all[*c.index];
        held.position = c.isJoint ? solver_->PositionOf(*c.index) : assembly::JointPosition{};
        held.coupling = solver_->CouplingOf(*c.index);
    }
    return out;
}

Mechanism MechanismOf(const ICommandSession& session) {
    struct Kept {
        kernel::Shape shape;
        std::vector<FaceRef> faces;
        std::vector<EdgeRef> edges;
    };
    std::map<std::string, Kept, std::less<>> bodies;
    auto features = session.ListFeatures();
    std::erase_if(features, [](const FeatureNode& f) { return !f.error.empty(); });
    const AssemblyModel model(features, [&](std::string_view id) {
        auto found = bodies.find(id);
        if (found == bodies.end()) {
            auto shape = session.GetBodyShape(id);
            if (!shape) {
                return BodyView{};
            }
            found = bodies.emplace(std::string(id), Kept{shape.value, session.ListFaces(id), session.ListEdges(id)}).first;
        }
        return BodyView{&found->second.shape, &found->second.faces, &found->second.edges};
    });
    auto out = model.AsMechanism();
    for (auto& part : out.parts) {
        const auto f = std::find_if(features.begin(), features.end(), [&](const auto& each) { return each.id == part.featureId; });
        part.name = f != features.end() ? f->name : part.bodyId;
    }
    return out;
}

} // namespace spark3d::document
