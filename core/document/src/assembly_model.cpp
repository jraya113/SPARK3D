#include "assembly_model.hpp"

#include "spark3d/assembly/datum.hpp"
#include "spark3d/assembly/outline.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"

#include <algorithm>
#include <charconv>
#include <utility>

namespace spark3d::document {

namespace {

using DatumResult = kernel::Result<assembly::Datum>;

double Get(const FeatureNode& f, const char* name, double fallback = 0.0) {
    const auto it = f.parameters.find(name);
    return it == f.parameters.end() ? fallback : it->second;
}

bool IsUsable(const FeatureNode& f) { return !f.suppressed && !f.rolledBack; }

bool IsComponent(const FeatureNode& f) { return f.type == FeatureType::Component && IsUsable(f); }

bool IsEdge(std::string_view itemId) { return itemId.find("/edge/") != std::string_view::npos; }

/// A face or an edge, by its number in a shape.
struct Item {
    const kernel::Shape* shape = nullptr;
    bool isEdge = false;
    int index = -1;
};

/// The face or edge in the coordinates of the part, which stay the same wherever it is placed.
kernel::Result<Item> Find(const ComponentPart& part, const std::string& bodyId, const std::string& itemId) {
    using Out = kernel::Result<Item>;
    if (part.shape.IsNull()) {
        return Out::Failure(part.error);
    }
    const bool edge = IsEdge(itemId);
    const std::string prefix = bodyId + (edge ? "/edge/" : "/face/");
    const std::string own = itemId.starts_with(prefix) ? itemId.substr(prefix.size()) : std::string();
    const auto& ids = edge ? part.edgeIds : part.faceIds;
    int index = -1;
    if (ids.empty()) {
        const auto [end, failed] = std::from_chars(own.data(), own.data() + own.size(), index);
        if (failed != std::errc{} || end != own.data() + own.size()) {
            index = -1;
        }
    } else if (const auto found = std::find(ids.begin(), ids.end(), own); found != ids.end()) {
        index = static_cast<int>(found - ids.begin());
    }
    if (index < 0) {
        return Out::Failure(std::string(edge ? "The edge" : "The face") + " is not in the part '" + part.name +
                                    "' any more");
    }
    return Out::Success({&part.shape, edge, index});
}

Item Find(const BodyView& body, const std::string& itemId) {
    const auto find = [&](const auto& refs) {
        const auto found = std::find_if(refs.begin(), refs.end(), [&](const auto& ref) { return ref.id == itemId; });
        return found == refs.end() ? -1 : found->currentIndex;
    };
    return IsEdge(itemId) ? Item{body.shape, true, find(*body.edges)} : Item{body.shape, false, find(*body.faces)};
}

std::optional<assembly::Range> RangeOf(const FeatureNode& f, const char* limited, const char* min, const char* max) {
    if (Get(f, limited) == 0.0) {
        return std::nullopt;
    }
    return assembly::Range{Get(f, min), Get(f, max)};
}

} // namespace

AssemblyModel::AssemblyModel(const std::vector<FeatureNode>& features,
                             const std::function<BodyView(std::string_view)>& findBody) {
    std::vector<assembly::RigidPart> rigid;
    for (const auto& f : features) {
        if (IsComponent(f)) {
            parts_.push_back({f.id, f.outputBodyId, f.plane, f.component});
            rigid.push_back({f.plane, Get(f, param::kGrounded) != 0.0,
                             f.component ? f.component->bounds : kernel::BoundingBox{}});
        }
    }
    const auto partOf = [&](const std::string& bodyId) {
        const auto found =
            std::find_if(parts_.begin(), parts_.end(), [&](const Part& p) { return p.bodyId == bodyId; });
        if (found == parts_.end()) {
            parts_.push_back({{}, bodyId, {}, nullptr});
            rigid.push_back({{}, true, {}});
            return parts_.size() - 1;
        }
        return static_cast<std::size_t>(found - parts_.begin());
    };
    std::vector<assembly::PartConstraint> used;
    std::vector<const FeatureNode*> links;
    for (const auto& f : features) {
        if (f.type != FeatureType::Constraint || !IsUsable(f)) {
            continue;
        }
        const int kind = static_cast<int>(Get(f, param::kKind));
        const auto known = static_cast<ConstraintKind>(kind);
        if (assembly::IsLink(known)) {
            links.push_back(&f); // They need the numbers of the joints.
            continue;
        }
        const bool guides = known == ConstraintKind::Cam || known == ConstraintKind::Slot;
        Constraint out{f.id, false, {}, std::nullopt};
        assembly::PartConstraint c;
        const auto side = [&](const std::string& bodyId, const std::string& itemId, int& part, assembly::Datum& datum, bool isFirst) {
            if (ComponentOfBody(features, bodyId).pattern) {
                out.error = "This part is a copy in a pattern. Use the original part instead";
                return;
            }
            const std::size_t index = partOf(bodyId);
            part = static_cast<int>(index);
            const auto& source = parts_[index].source;
            const BodyView body = source ? BodyView{} : findBody(bodyId);
            if (!source && !body.shape) {
                out.error = "Body not found: '" + bodyId + "'";
                return;
            }
            const auto item = source ? Find(*source, bodyId, itemId) : kernel::Result<Item>::Success(Find(body, itemId));
            if (!item) {
                out.error = item.error;
                return;
            }
            const auto& [shape, isEdge, number] = item.value;
            if (isFirst && guides) {
                const auto outline = known == ConstraintKind::Slot ? assembly::SlotAt(*shape, isEdge, number)
                                                                   : assembly::OutlineAt(*shape, isEdge, number);
                c.outline = outline.value;
                out.error = outline.error;
                return;
            }
            const auto found = isEdge ? assembly::DatumOfEdge(*shape, number) : assembly::DatumOfFace(*shape, number);
            if (found) {
                datum = found.value;
            } else {
                out.error = found.error;
            }
        };
        side(f.toolBodyId, f.toolFaceId, c.a, c.first, true);
        if (out.error.empty()) {
            side(f.targetBodyId, f.targetFaceId, c.b, c.second, false);
        }
        if (kind < 0 || kind > static_cast<int>(ConstraintKind::Slot)) {
            out.error = "This version of SPARK3D does not know this type of constraint";
        }
        if (out.error.empty()) {
            c.kind = known;
            c.offset = Get(f, param::kOffset);
            c.angleDeg = Get(f, param::kAngleDeg);
            c.flipped = Get(f, param::kFlipped) != 0.0;
            c.driven = Get(f, param::kDriven) != 0.0;
            c.slideLimits = RangeOf(f, param::kSlideLimited, param::kSlideMin, param::kSlideMax);
            c.turnLimits = RangeOf(f, param::kTurnLimited, param::kTurnMin, param::kTurnMax);
            out.isJoint = assembly::IsJoint(c.kind);
            for (const auto& [part, datum] : {std::pair{c.b, c.second}, std::pair{c.a, c.first}}) {
                if (!rigid[static_cast<std::size_t>(part)].fixed && datum.form != assembly::Datum::Form::Point) {
                    out.second = static_cast<std::size_t>(part);
                    out.axis = datum.direction;
                    out.isExact = datum.form != assembly::Datum::Form::Plane;
                    break;
                }
            }
            out.index = used.size();
            used.push_back(c);
        }
        constraints_.push_back(std::move(out));
    }
    for (const FeatureNode* f : links) {
        Constraint out{f->id, false, {}, used.size()};
        assembly::PartConstraint c;
        c.kind = static_cast<ConstraintKind>(static_cast<int>(Get(*f, param::kKind)));
        const auto jointAt = [&](std::size_t which) {
            const auto found = std::find_if(constraints_.begin(), constraints_.end(), [&](const Constraint& other) {
                return which < f->referenceFeatureIds.size() && other.featureId == f->referenceFeatureIds[which];
            });
            return found != constraints_.end() && found->index ? static_cast<int>(*found->index) : -1;
        };
        c.firstJoint = jointAt(0);
        c.secondJoint = jointAt(1);
        c.firstCount = Get(*f, param::kFirstCount, 1.0);
        c.secondCount = Get(*f, param::kSecondCount, 1.0);
        c.pitch = Get(*f, param::kPitch);
        c.flipped = Get(*f, param::kFlipped) != 0.0;
        if (const auto phase = f->parameters.find(param::kAngleDeg); phase != f->parameters.end()) {
            c.phaseDeg = phase->second;
        }
        used.push_back(c);
        constraints_.push_back(std::move(out));
    }
    solver_ = std::make_unique<assembly::ConstraintSolver>(std::move(rigid), std::move(used));
}

bool AssemblyModel::NeedsBodies(const std::vector<FeatureNode>& features) {
    const auto modeled = [&](const std::string& bodyId) {
        return std::none_of(features.begin(), features.end(),
                            [&](const auto& f) { return IsComponent(f) && f.outputBodyId == bodyId; });
    };
    return std::any_of(features.begin(), features.end(), [&](const auto& f) {
        return f.type == FeatureType::Constraint && IsUsable(f) &&
               !IsLinkOfJoints(f) && (modeled(f.toolBodyId) || modeled(f.targetBodyId));
    });
}

void AssemblyModel::Solve() {
    solver_->Solve();
}

std::vector<ComponentPlace> AssemblyModel::Moved() const {
    const auto same = [](const kernel::Vec3& a, const kernel::Vec3& b) {
        return a.x == b.x && a.y == b.y && a.z == b.z;
    };
    std::vector<ComponentPlace> out;
    for (std::size_t i = 0; i < parts_.size(); ++i) {
        const auto& now = solver_->Parts()[i].place;
        const auto& start = parts_[i].start;
        if (!parts_[i].featureId.empty() &&
            !(same(now.origin, start.origin) && same(now.normal, start.normal) && same(now.xDir, start.xDir))) {
            out.push_back({parts_[i].featureId, parts_[i].bodyId, now});
        }
    }
    return out;
}

std::map<std::string, std::string> AssemblyModel::Errors() const {
    std::map<std::string, std::string> out;
    for (const auto& c : constraints_) {
        const auto& error = c.index ? solver_->ErrorOf(*c.index) : c.error;
        if (!error.empty()) {
            out[c.featureId] = error;
        }
    }
    return out;
}

std::optional<double> AssemblyModel::PhaseOf(std::string_view featureId) const {
    const auto found = std::find_if(constraints_.begin(), constraints_.end(),
                                    [&](const auto& c) { return c.featureId == featureId; });
    return found != constraints_.end() && found->index ? std::optional(solver_->PhaseOf(*found->index)) : std::nullopt;
}

AssemblyState AssemblyModel::State() const {
    AssemblyState out;
    const auto freedom = solver_->Freedom();
    for (std::size_t i = 0; i < parts_.size(); ++i) {
        if (!parts_[i].featureId.empty()) {
            out.freedom[parts_[i].featureId] = freedom[i];
        }
    }
    for (const bool exact : {true, false}) {
        for (const auto& c : constraints_) {
            const bool hasAxis = c.axis.x != 0.0 || c.axis.y != 0.0 || c.axis.z != 0.0;
            if (hasAxis && c.isExact == exact && !parts_[c.second].featureId.empty()) {
                const auto& x = solver_->Parts()[c.second].place.xDir;
                const auto& z = solver_->Parts()[c.second].place.normal;
                const kernel::Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
                const auto& a = c.axis;
                out.axes.try_emplace(parts_[c.second].featureId,
                                     kernel::Vec3{a.x * x.x + a.y * y.x + a.z * z.x, a.x * x.y + a.y * y.y + a.z * z.y,
                                                  a.x * x.z + a.y * y.z + a.z * z.z});
            }
        }
    }
    for (const auto& c : constraints_) {
        if (c.isJoint && solver_->ErrorOf(*c.index).empty()) {
            out.joints[c.featureId] = solver_->PositionOf(*c.index);
        }
    }
    return out;
}

class AssemblyModel::Pull final : public ComponentDrag {
public:
    Pull(std::shared_ptr<AssemblyModel> model, int part, const kernel::Vec3& pointOnPart)
        : model_(std::move(model)), part_(part), point_(pointOnPart) {}

    std::vector<ComponentPlace> To(const kernel::Vec3& target) override {
        model_->solver_->Drag(part_, point_, target);
        return model_->Moved();
    }

private:
    std::shared_ptr<AssemblyModel> model_;
    int part_;
    kernel::Vec3 point_;
};

std::shared_ptr<ComponentDrag> AssemblyModel::Drag(std::shared_ptr<AssemblyModel> model, std::string_view bodyId,
                                                   const kernel::Vec3& grabbed) {
    for (std::size_t i = 0; i < model->parts_.size(); ++i) {
        const auto& part = model->solver_->Parts()[i];
        if (model->parts_[i].bodyId != bodyId || part.fixed) {
            continue;
        }
        const auto& x = part.place.xDir;
        const auto& z = part.place.normal;
        const kernel::Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
        const auto& o = part.place.origin;
        const auto along = [&](const kernel::Vec3& axis) {
            return (grabbed.x - o.x) * axis.x + (grabbed.y - o.y) * axis.y + (grabbed.z - o.z) * axis.z;
        };
        const kernel::Vec3 own{along(x), along(y), along(z)};
        return std::make_shared<Pull>(std::move(model), static_cast<int>(i), own);
    }
    return nullptr;
}

} // namespace spark3d::document
