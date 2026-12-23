#include "assembly_model.hpp"

#include "held_item.hpp"
#include "joint_origin.hpp"
#include "spark3d/assembly/contact.hpp"
#include "spark3d/assembly/outline.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/feature_params.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <set>
#include <utility>

namespace spark3d::document {

namespace {

double Get(const FeatureNode& f, const char* name, double fallback = 0.0) {
    const auto it = f.parameters.find(name);
    return it == f.parameters.end() ? fallback : it->second;
}

bool IsUsable(const FeatureNode& f) { return !f.suppressed && !f.rolledBack; }

bool IsComponent(const FeatureNode& f) { return f.type == FeatureType::Component && IsUsable(f); }

std::optional<assembly::Range> RangeOf(const FeatureNode& f, const char* limited, const char* min, const char* max) {
    if (Get(f, limited) == 0.0) {
        return std::nullopt;
    }
    return assembly::Range{Get(f, min), Get(f, max)};
}

/// The joint origin with this ID, of the assembly or of the part itself. Nothing for a face or an edge.
std::optional<kernel::Result<kernel::Plane3>> OriginAt(
    const std::vector<FeatureNode>& features, const ComponentPart* part, const std::string& bodyId, const std::string& itemId,
    const std::function<kernel::Result<ShapeItem>(const std::string&)>& find) {
    using Out = kernel::Result<kernel::Plane3>;
    if (const std::string own = JointOriginId(bodyId, {}, true); itemId.starts_with(own)) {
        if (part) {
            for (const auto& origin : part->jointOrigins) {
                if (own + origin.id == itemId) {
                    return Out::Success(origin.frame);
                }
            }
        }
        return Out::Failure("The joint origin is not in the part any more");
    }
    if (itemId.find("/face/") != std::string::npos || itemId.find("/edge/") != std::string::npos) {
        return std::nullopt;
    }
    for (const auto& f : features) {
        if (f.type == FeatureType::JointOrigin && itemId == JointOriginId(bodyId, f.id)) {
            return IsUsable(f) ? FrameOf(f, find) : Out::Failure("The joint origin '" + f.name + "' is switched off");
        }
    }
    return std::nullopt;
}

} // namespace

AssemblyModel::AssemblyModel(const std::vector<FeatureNode>& features,
                             const std::function<BodyView(std::string_view)>& findBody) {
    std::vector<assembly::RigidPart> rigid;
    for (const auto& f : features) {
        if (IsComponent(f)) {
            parts_.push_back({f.id, f.outputBodyId, f.plane, f.component, f.component ? f.component->shape : kernel::Shape{}});
            rigid.push_back({f.plane, Get(f, param::kGrounded) != 0.0,
                             f.component ? f.component->bounds : kernel::BoundingBox{}});
        }
    }
    const auto partOf = [&](const std::string& bodyId) {
        const auto found =
            std::find_if(parts_.begin(), parts_.end(), [&](const Part& p) { return p.bodyId == bodyId; });
        if (found == parts_.end()) {
            const BodyView body = findBody(bodyId);
            parts_.push_back({{}, bodyId, {}, nullptr, body.shape ? *body.shape : kernel::Shape{}});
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
        if (kind < 0 || kind > static_cast<int>(ConstraintKind::Symmetry)) {
            constraints_.push_back({f.id, false, "This version of SPARK3D does not know this type of constraint", std::nullopt});
            continue;
        }
        if (assembly::IsSet(known)) {
            std::vector<std::size_t> members;
            std::string error;
            for (const auto& bodyId : f.toolBodyIds) {
                if (ComponentOfBody(features, bodyId).pattern) {
                    error = "One of the parts is a copy in a pattern. Use the original part instead";
                    break;
                }
                members.push_back(partOf(bodyId));
                if (!parts_[members.back()].source && !findBody(bodyId).shape) {
                    error = "Body not found: '" + bodyId + "'";
                    break;
                }
            }
            if (error.empty() && members.size() < 2) {
                error = "Select at least 2 parts";
            }
            if (!error.empty() || known == ConstraintKind::ContactSet) {
                constraints_.push_back({f.id, false, error, std::nullopt});
                if (error.empty()) {
                    contactSets_.push_back(members);
                }
                continue;
            }
            // Every other part is held to the first one, where it was when the group was made.
            const auto& base = parts_[members.front()];
            std::vector<kernel::Plane3> frames = f.frames;
            if (frames.size() + 1 != members.size()) {
                frames.clear();
                for (std::size_t i = 1; i < members.size(); ++i) {
                    frames.push_back(InPlace(base.start, parts_[members[i]].start));
                }
                newFrames_[f.id] = frames;
            }
            for (std::size_t i = 1; i < members.size(); ++i) {
                assembly::PartConstraint held;
                held.kind = ConstraintKind::Rigid;
                held.a = static_cast<int>(members.front());
                held.b = static_cast<int>(members[i]);
                held.first = DatumAt(frames[i - 1]);
                held.second = DatumAt({{}, {0.0, 0.0, -1.0}, {1.0, 0.0, 0.0}});
                constraints_.push_back({f.id, false, {}, used.size()});
                used.push_back(held);
            }
            continue;
        }
        const bool asBuilt = Get(f, param::kAsBuilt) != 0.0 && assembly::IsJoint(known);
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
            if (!source && !body.shape && !bodyId.empty()) {
                out.error = "Body not found: '" + bodyId + "'";
                return;
            }
            const auto find = [&](const std::string& id) { return source ? FindItem(*source, bodyId, id) : FindItem(body, id); };
            if (const auto origin = OriginAt(features, parts_[index].source.get(), bodyId, itemId, find)) {
                if (isFirst && guides) {
                    out.error = "A cam or a slot needs a face or an edge";
                } else if (*origin) {
                    datum = DatumAt(origin->value);
                } else {
                    out.error = origin->error;
                }
                return;
            }
            if (isFirst && guides) {
                const auto item = find(WithoutPoint(itemId));
                if (!item) {
                    out.error = item.error;
                    return;
                }
                const auto& [shape, isEdge, number] = item.value;
                const auto outline = known == ConstraintKind::Slot ? assembly::SlotAt(*shape, isEdge, number)
                                                                   : assembly::OutlineAt(*shape, isEdge, number);
                c.outline = outline.value;
                out.error = outline.error;
                return;
            }
            const auto found = HeldItem(features, findBody, source.get(), bodyId, itemId, assembly::IsJoint(known) && known != ConstraintKind::Ball);
            if (found) {
                datum = found.value;
            } else {
                out.error = found.error;
            }
        };
        side(f.toolBodyId, f.toolFaceId, c.a, c.first, true);
        if (out.error.empty() && asBuilt) {
            if (ComponentOfBody(features, f.targetBodyId).pattern) {
                out.error = "This part is a copy in a pattern. Use the original part instead";
            }
            c.b = static_cast<int>(partOf(f.targetBodyId));
            const bool ball = c.first.form == assembly::Datum::Form::Point;
            if (!ball) {
                c.first.form = assembly::Datum::Form::Circle;
            }
            if (f.frames.size() == 1) {
                c.second = DatumAt(f.frames.front());
            } else {
                // The second part is right where it is now. The two sides of a joint look at each other.
                const auto& d = c.first;
                const auto here = FromPlace(parts_[static_cast<std::size_t>(c.a)].start,
                                            {d.point, {-d.direction.x, -d.direction.y, -d.direction.z}, d.xDir});
                const auto there = InPlace(parts_[static_cast<std::size_t>(c.b)].start, here);
                c.second = DatumAt(there);
                newFrames_[f.id] = {there};
            }
            if (ball) {
                c.second.form = assembly::Datum::Form::Point;
            }
        } else if (out.error.empty()) {
            side(f.targetBodyId, f.targetFaceId, c.b, c.second, false);
        }
        if (out.error.empty() && known == ConstraintKind::Symmetry) {
            const std::string middle = f.targetFaceIds.empty() ? std::string() : f.targetFaceIds.front();
            if (middle.empty()) {
                out.error = "Select the plane in the middle";
            } else {
                side(BodyOfItem(middle), middle, c.c, c.third, false);
            }
        }
        if (out.error.empty() && c.a == c.b) {
            out.error = "Select two different parts";
        }
        if (out.error.empty()) {
            c.kind = known;
            c.offset = Get(f, param::kOffset);
            c.angleDeg = Get(f, param::kAngleDeg);
            c.flipped = Get(f, param::kFlipped) != 0.0;
            c.driven = Get(f, param::kDriven) != 0.0;
            if (asBuilt) { // What the joint does not leave free is already where it belongs.
                c.offset = assembly::CanSlide(known) ? c.offset : 0.0;
                c.angleDeg = assembly::CanTurn(known) ? c.angleDeg : 0.0;
                c.flipped = false;
            }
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
        return !bodyId.empty() && std::none_of(features.begin(), features.end(), [&](const auto& f) {
            return IsComponent(f) && f.outputBodyId == bodyId;
        });
    };
    const auto onModel = [&](const std::string& bodyId, const std::string& itemId) {
        return bodyId.empty() ? ItemNeedsBodies(features, itemId) : modeled(bodyId);
    };
    return std::any_of(features.begin(), features.end(), [&](const auto& f) {
        return f.type == FeatureType::Constraint && IsUsable(f) &&
               !IsLinkOfJoints(f) &&
               (IsSetOfParts(f) ? std::any_of(f.toolBodyIds.begin(), f.toolBodyIds.end(), modeled)
                                : onModel(f.toolBodyId, f.toolFaceId) || onModel(f.targetBodyId, f.targetFaceId) ||
                                      std::any_of(f.targetFaceIds.begin(), f.targetFaceIds.end(),
                                                  [&](const auto& id) { return onModel(BodyOfItem(id), id); }));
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
            out.try_emplace(c.featureId, error);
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
        : model_(std::move(model)), part_(part), point_(pointOnPart) {
        std::map<std::size_t, std::shared_ptr<const assembly::ContactSurface>> surfaces;
        const auto surfaceOf = [&](std::size_t index) {
            const auto [found, isNew] = surfaces.try_emplace(index);
            if (isNew) {
                found->second = assembly::ContactSurface::Make(model_->parts_[index].shape).value;
            }
            return found->second;
        };
        std::set<std::pair<std::size_t, std::size_t>> seen;
        for (const auto& set : model_->contactSets_) {
            for (auto a = set.begin(); a != set.end(); ++a) {
                for (auto b = std::next(a); b != set.end(); ++b) {
                    const auto pair = std::minmax(*a, *b);
                    if (*a == *b || !seen.insert(pair).second || (Now(*a).fixed && Now(*b).fixed)) {
                        continue;
                    }
                    const Contact contact{pair.first, pair.second, surfaceOf(pair.first), surfaceOf(pair.second)};
                    if (!contact.a || !contact.b) {
                        continue;
                    }
                    if (Overlap(contact)) {
                        overlapped_.push_back(BodiesOf(contact));
                    } else {
                        contacts_.push_back(contact);
                        step_ = std::min({step_, 0.4 * contact.a->Thickness(), 0.4 * contact.b->Thickness()});
                    }
                }
            }
        }
    }

    std::vector<ComponentPlace> To(const kernel::Vec3& target) override {
        stoppedBy_.reset();
        if (contacts_.empty()) {
            model_->solver_->Drag(part_, point_, target);
        } else if (const auto hit = MoveTo(target)) {
            // The rest of the way along the face that was hit
            const auto at = Point();
            const auto& n = *hit;
            const double into = (target.x - at.x) * n.x + (target.y - at.y) * n.y + (target.z - at.z) * n.z;
            static_cast<void>(MoveTo({target.x - into * n.x, target.y - into * n.y, target.z - into * n.z}));
        }
        return model_->Moved();
    }

    [[nodiscard]] std::optional<std::pair<std::string, std::string>> StoppedBy() const override { return stoppedBy_; }
    [[nodiscard]] std::vector<std::pair<std::string, std::string>> OverlappedBefore() const override { return overlapped_; }

private:
    struct Contact {
        std::size_t first = 0;
        std::size_t second = 0;
        std::shared_ptr<const assembly::ContactSurface> a;
        std::shared_ptr<const assembly::ContactSurface> b;
    };

    [[nodiscard]] const assembly::RigidPart& Now(std::size_t part) const { return model_->solver_->Parts()[part]; }
    [[nodiscard]] kernel::Vec3 Point() const {
        return FromPlace(Now(static_cast<std::size_t>(part_)).place, {point_, {0, 0, 1}, {1, 0, 0}}).origin;
    }
    [[nodiscard]] std::optional<kernel::Vec3> Overlap(const Contact& c) const {
        return assembly::FindOverlap(*c.a, Now(c.first).place, *c.b, Now(c.second).place);
    }
    [[nodiscard]] std::pair<std::string, std::string> BodiesOf(const Contact& c) const {
        return {model_->parts_[c.first].bodyId, model_->parts_[c.second].bodyId};
    }

    /// Goes there in steps that no part can jump over, and stops at the first contact. Returns the
    /// normal of the face that was hit.
    std::optional<kernel::Vec3> MoveTo(const kernel::Vec3& target) {
        auto& solver = *model_->solver_;
        const auto from = Point();
        const auto at = [&](double part) {
            return kernel::Vec3{from.x + (target.x - from.x) * part, from.y + (target.y - from.y) * part,
                                from.z + (target.z - from.z) * part};
        };
        const double length = std::hypot(target.x - from.x, target.y - from.y, target.z - from.z);
        const int steps = static_cast<int>(std::clamp(std::ceil(length / std::max(step_, 0.05)), 1.0, 60.0));
        std::optional<kernel::Vec3> hit;
        const auto isFree = [&](double part) {
            solver.Drag(part_, point_, at(part));
            for (const auto& contact : contacts_) {
                if (const auto normal = Overlap(contact)) {
                    hit = normal;
                    stoppedBy_ = BodiesOf(contact);
                    return false;
                }
            }
            return true;
        };
        for (int i = 1; i <= steps; ++i) {
            auto last = solver.Parts();
            double low = static_cast<double>(i - 1) / steps;
            double high = static_cast<double>(i) / steps;
            if (isFree(high)) {
                continue;
            }
            for (int half = 0; half < 10; ++half) {
                solver.SetParts(last);
                const double middle = 0.5 * (low + high);
                if (isFree(middle)) {
                    last = solver.Parts();
                    low = middle;
                } else {
                    high = middle;
                }
            }
            solver.SetParts(std::move(last));
            return hit;
        }
        return std::nullopt;
    }

    std::shared_ptr<AssemblyModel> model_;
    int part_;
    kernel::Vec3 point_;
    std::vector<Contact> contacts_;
    double step_ = 1.0e6; // In mm
    std::optional<std::pair<std::string, std::string>> stoppedBy_;
    std::vector<std::pair<std::string, std::string>> overlapped_;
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
