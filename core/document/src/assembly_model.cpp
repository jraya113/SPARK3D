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
#include <map>
#include <optional>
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

/// Makes the constraints of an assembly from its features
class ConstraintReading {
public:
    ConstraintReading(AssemblyModel& model, const std::vector<FeatureNode>& features,
                      const std::function<BodyView(std::string_view)>& findBody)
        : model_(model), features_(features), findBody_(findBody) {}

    void Run();

private:
    std::size_t PartOf(const std::string& bodyId);
    bool ReadSet(assembly::ConstraintKind known, const FeatureNode& f);
    void Side(const std::string& bodyId, const std::string& itemId, int& part, assembly::Datum& datum, bool isFirst,
              AssemblyModel::Constraint& out, bool guides, assembly::ConstraintKind known, assembly::PartConstraint& c);
    void AddConstraint(AssemblyModel::Constraint& out, assembly::ConstraintKind known, const FeatureNode& f,
                       assembly::PartConstraint& c, bool asBuilt, bool guides);
    void AddLinks();

    AssemblyModel& model_;
    const std::vector<FeatureNode>& features_;
    const std::function<BodyView(std::string_view)>& findBody_;
    std::vector<assembly::RigidPart> rigid_;
    std::vector<assembly::PartConstraint> used_;
    std::vector<const FeatureNode*> links_;
};

void ConstraintReading::Run() {
    for (const auto& f : features_) {
        if (IsComponent(f)) {
            model_.parts_.push_back({f.id, f.outputBodyId, f.plane, f.component, f.component ? f.component->shape : kernel::Shape{}});
            rigid_.push_back({f.plane, Get(f, param::kGrounded) != 0.0,
                              f.component ? f.component->bounds : kernel::BoundingBox{}});
        }
    }
    for (const auto& f : features_) {
        if (f.type != FeatureType::Constraint || !IsUsable(f)) {
            continue;
        }
        model_.names_[f.id] = f.name;
        const int kind = static_cast<int>(Get(f, param::kKind));
        const auto known = static_cast<ConstraintKind>(kind);
        if (assembly::IsLink(known)) {
            links_.push_back(&f); // They need the numbers of the joints.
            continue;
        }
        if (kind < 0 || kind > static_cast<int>(ConstraintKind::Symmetry)) {
            model_.constraints_.push_back({f.id, false, "This version of Spark Designer does not know this type of constraint", std::nullopt});
            continue;
        }
        if (!ReadSet(known, f)) {
            continue;
        }
        const bool asBuilt = Get(f, param::kAsBuilt) != 0.0 && assembly::IsJoint(known);
        const bool guides = known == ConstraintKind::Cam || known == ConstraintKind::Slot;
        AssemblyModel::Constraint out{f.id, false, {}, std::nullopt};
        assembly::PartConstraint c;
        Side(f.toolBodyId, f.toolFaceId, c.a, c.first, true, out, guides, known, c);
        if (out.error.empty() && asBuilt) {
            if (ComponentOfBody(features_, f.targetBodyId).pattern) {
                out.error = "This part is a copy in a pattern. Use the original part instead";
            }
            c.b = static_cast<int>(PartOf(f.targetBodyId));
            const bool ball = c.first.form == assembly::Datum::Form::Point;
            if (!ball) {
                c.first.form = assembly::Datum::Form::Circle;
            }
            if (f.frames.size() == 1) {
                c.second = DatumAt(f.frames.front());
            } else {
                // The second part is right where it is now. The two sides of a joint look at each other.
                const auto& d = c.first;
                const auto here = FromPlace(model_.parts_[static_cast<std::size_t>(c.a)].start,
                                            {d.point, {-d.direction.x, -d.direction.y, -d.direction.z}, d.xDir});
                const auto there = InPlace(model_.parts_[static_cast<std::size_t>(c.b)].start, here);
                c.second = DatumAt(there);
                model_.newFrames_[f.id] = {there};
            }
            if (ball) {
                c.second.form = assembly::Datum::Form::Point;
            }
        } else if (out.error.empty()) {
            Side(f.targetBodyId, f.targetFaceId, c.b, c.second, false, out, guides, known, c);
        }
        AddConstraint(out, known, f, c, asBuilt, guides);
        model_.constraints_.push_back(std::move(out));
    }
    AddLinks();
    model_.solver_ = std::make_unique<assembly::ConstraintSolver>(std::move(rigid_), std::move(used_));
}

std::size_t ConstraintReading::PartOf(const std::string& bodyId) {
    const auto found =
        std::find_if(model_.parts_.begin(), model_.parts_.end(), [&](const AssemblyModel::Part& p) { return p.bodyId == bodyId; });
    if (found == model_.parts_.end()) {
        const BodyView body = findBody_(bodyId);
        model_.parts_.push_back({{}, bodyId, {}, nullptr, body.shape ? *body.shape : kernel::Shape{}});
        rigid_.push_back({{}, true, {}});
        return model_.parts_.size() - 1;
    }
    return static_cast<std::size_t>(found - model_.parts_.begin());
}

bool ConstraintReading::ReadSet(assembly::ConstraintKind known, const FeatureNode& f) {
    if (assembly::IsSet(known)) {
        std::vector<std::size_t> members;
        std::string error;
        for (const auto& bodyId : f.toolBodyIds) {
            if (ComponentOfBody(features_, bodyId).pattern) {
                error = "One of the parts is a copy in a pattern. Use the original part instead";
                break;
            }
            members.push_back(PartOf(bodyId));
            if (!model_.parts_[members.back()].source && !findBody_(bodyId).shape) {
                error = "Body not found: '" + bodyId + "'";
                break;
            }
        }
        if (error.empty() && members.size() < 2) {
            error = "Select at least 2 parts";
        }
        if (!error.empty() || known == ConstraintKind::ContactSet) {
            model_.constraints_.push_back({f.id, false, error, std::nullopt});
            if (error.empty()) {
                model_.contactSets_.push_back(members);
            }
            return false;
        }
        // Every other part is held to the first one, where it was when the group was made.
        const auto& base = model_.parts_[members.front()];
        std::vector<kernel::Plane3> frames = f.frames;
        if (frames.size() + 1 != members.size()) {
            frames.clear();
            for (std::size_t i = 1; i < members.size(); ++i) {
                frames.push_back(InPlace(base.start, model_.parts_[members[i]].start));
            }
            model_.newFrames_[f.id] = frames;
        }
        for (std::size_t i = 1; i < members.size(); ++i) {
            assembly::PartConstraint held;
            held.kind = ConstraintKind::Rigid;
            held.a = static_cast<int>(members.front());
            held.b = static_cast<int>(members[i]);
            held.first = DatumAt(frames[i - 1]);
            held.second = DatumAt({{}, {0.0, 0.0, -1.0}, {1.0, 0.0, 0.0}});
            model_.constraints_.push_back({f.id, false, {}, used_.size()});
            used_.push_back(held);
        }
        return false;
    }
    return true;
}

void ConstraintReading::Side(const std::string& bodyId, const std::string& itemId, int& part, assembly::Datum& datum,
                             bool isFirst, AssemblyModel::Constraint& out, bool guides, assembly::ConstraintKind known,
                             assembly::PartConstraint& c) {
    if (ComponentOfBody(features_, bodyId).pattern) {
        out.error = "This part is a copy in a pattern. Use the original part instead";
        return;
    }
    const std::size_t index = PartOf(bodyId);
    part = static_cast<int>(index);
    const auto& source = model_.parts_[index].source;
    const BodyView body = source ? BodyView{} : findBody_(bodyId);
    if (!source && !body.shape && !bodyId.empty()) {
        out.error = "Body not found: '" + bodyId + "'";
        return;
    }
    const auto find = [&](const std::string& id) { return source ? FindItem(*source, bodyId, id) : FindItem(body, id); };
    if (const auto origin = OriginAt(features_, model_.parts_[index].source.get(), bodyId, itemId, find)) {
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
    const auto found = HeldItem(features_, findBody_, source.get(), bodyId, itemId, assembly::IsJoint(known) && known != ConstraintKind::Ball);
    if (found) {
        datum = found.value;
    } else {
        out.error = found.error;
    }
}

void ConstraintReading::AddConstraint(AssemblyModel::Constraint& out, assembly::ConstraintKind known, const FeatureNode& f,
                                      assembly::PartConstraint& c, bool asBuilt, bool guides) {
    if (out.error.empty() && known == ConstraintKind::Symmetry) {
        const std::string middle = f.targetFaceIds.empty() ? std::string() : f.targetFaceIds.front();
        if (middle.empty()) {
            out.error = "Select the plane in the middle";
        } else {
            Side(BodyOfItem(middle), middle, c.c, c.third, false, out, guides, known, c);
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
            if (!rigid_[static_cast<std::size_t>(part)].fixed && datum.form != assembly::Datum::Form::Point) {
                out.second = static_cast<std::size_t>(part);
                out.axis = datum.direction;
                out.isExact = datum.form != assembly::Datum::Form::Plane;
                break;
            }
        }
        out.index = used_.size();
        used_.push_back(c);
    }
}

void ConstraintReading::AddLinks() {
    for (const FeatureNode* f : links_) {
        AssemblyModel::Constraint out{f->id, false, {}, used_.size()};
        assembly::PartConstraint c;
        c.kind = static_cast<ConstraintKind>(static_cast<int>(Get(*f, param::kKind)));
        const auto jointAt = [&](std::size_t which) {
            const auto found = std::find_if(model_.constraints_.begin(), model_.constraints_.end(), [&](const AssemblyModel::Constraint& other) {
                return which < f->referenceFeatureIds.size() && other.featureId == f->referenceFeatureIds[which];
            });
            return found != model_.constraints_.end() && found->index ? static_cast<int>(*found->index) : -1;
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
        used_.push_back(c);
        model_.constraints_.push_back(std::move(out));
    }
}

AssemblyModel::AssemblyModel(const std::vector<FeatureNode>& features,
                             const std::function<BodyView(std::string_view)>& findBody) {
    ConstraintReading(*this, features, findBody).Run();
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
        if (error.empty()) {
            continue;
        }
        std::vector<std::string> others;
        for (const std::size_t index : c.index ? solver_->ConflictsOf(*c.index) : std::vector<std::size_t>{}) {
            const auto other = std::find_if(constraints_.begin(), constraints_.end(), [&](const auto& each) { return each.index == index; });
            if (other == constraints_.end() || other->featureId == c.featureId) {
                continue;
            }
            if (const auto& name = names_.at(other->featureId); std::find(others.begin(), others.end(), name) == others.end()) {
                others.push_back(name);
            }
        }
        std::string text = error;
        if (!others.empty()) {
            text = "This does not fit together with " + others.front();
            for (std::size_t i = 1; i < others.size(); ++i) {
                text += (i + 1 == others.size() ? " or " : ", ") + others[i];
            }
            text += ". Check what was selected there";
        }
        out.try_emplace(c.featureId, std::move(text));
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
    const auto motions = solver_->Motions();
    for (std::size_t i = 0; i < parts_.size(); ++i) {
        if (!parts_[i].featureId.empty()) {
            out.freedom[parts_[i].featureId] = motions[i].Count();
            out.motions[parts_[i].featureId] = motions[i];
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

/// Parts that stop each other. Those that are in each other at the beginning do not.
class AssemblyModel::Contacts {
public:
    Contacts(const AssemblyModel& model, const std::vector<std::vector<std::size_t>>& sets) : model_(model) {
        std::map<std::size_t, std::shared_ptr<const assembly::ContactSurface>> surfaces;
        const auto surfaceOf = [&](std::size_t index) {
            const auto [found, isNew] = surfaces.try_emplace(index);
            if (isNew) {
                found->second = assembly::ContactSurface::Make(model_.parts_[index].shape).value;
            }
            return found->second;
        };
        std::set<std::pair<std::size_t, std::size_t>> seen;
        for (const auto& set : sets) {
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

    struct Hit {
        kernel::Vec3 normal{};
        std::pair<std::string, std::string> bodies;
    };
    [[nodiscard]] std::optional<Hit> Find() const {
        for (const auto& contact : contacts_) {
            if (const auto normal = Overlap(contact)) {
                return Hit{*normal, BodiesOf(contact)};
            }
        }
        return std::nullopt;
    }
    [[nodiscard]] bool IsEmpty() const { return contacts_.empty(); }
    /// The longest way that no part can jump over, in mm
    [[nodiscard]] double Step() const { return step_; }
    [[nodiscard]] const std::vector<std::pair<std::string, std::string>>& Overlapped() const { return overlapped_; }

private:
    struct Contact {
        std::size_t first = 0;
        std::size_t second = 0;
        std::shared_ptr<const assembly::ContactSurface> a;
        std::shared_ptr<const assembly::ContactSurface> b;
    };

    [[nodiscard]] const assembly::RigidPart& Now(std::size_t part) const { return model_.solver_->Parts()[part]; }
    [[nodiscard]] std::optional<kernel::Vec3> Overlap(const Contact& c) const {
        return assembly::FindOverlap(*c.a, Now(c.first).place, *c.b, Now(c.second).place);
    }
    [[nodiscard]] std::pair<std::string, std::string> BodiesOf(const Contact& c) const {
        return {model_.parts_[c.first].bodyId, model_.parts_[c.second].bodyId};
    }

    const AssemblyModel& model_;
    std::vector<Contact> contacts_;
    double step_ = 1.0e6;
    std::vector<std::pair<std::string, std::string>> overlapped_;
};

class AssemblyModel::Pull final : public ComponentDrag {
public:
    Pull(std::shared_ptr<AssemblyModel> model, int part, const kernel::Vec3& pointOnPart)
        : model_(std::move(model)), part_(part), point_(pointOnPart), contacts_(*model_, model_->contactSets_) {}

    std::vector<ComponentPlace> To(const kernel::Vec3& target) override {
        stoppedBy_.reset();
        if (contacts_.IsEmpty()) {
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
    [[nodiscard]] std::vector<std::pair<std::string, std::string>> OverlappedBefore() const override { return contacts_.Overlapped(); }

private:
    [[nodiscard]] kernel::Vec3 Point() const {
        return FromPlace(model_->solver_->Parts()[static_cast<std::size_t>(part_)].place, {point_, {0, 0, 1}, {1, 0, 0}}).origin;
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
        const int steps = static_cast<int>(std::clamp(std::ceil(length / std::max(contacts_.Step(), 0.05)), 1.0, 60.0));
        std::optional<kernel::Vec3> hit;
        const auto isFree = [&](double part) {
            solver.Drag(part_, point_, at(part));
            if (const auto found = contacts_.Find()) {
                hit = found->normal;
                stoppedBy_ = found->bodies;
                return false;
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
    Contacts contacts_;
    std::optional<std::pair<std::string, std::string>> stoppedBy_;
};

class AssemblyModel::Driver final : public ConstraintDrive {
public:
    Driver(std::shared_ptr<AssemblyModel> model, FeatureNode constraint, std::size_t index, assembly::DrivenValue what, bool stopAtContact)
        : model_(std::move(model)), constraint_(std::move(constraint)), index_(index), what_(what),
          contacts_(*model_, stopAtContact ? EveryPart(*model_) : model_->contactSets_) {
        const bool isAngle = what_ == assembly::DrivenValue::Angle;
        const auto kind = static_cast<ConstraintKind>(static_cast<int>(Get(constraint_, param::kKind)));
        isHeld_ = !assembly::IsJoint(kind) || kind == ConstraintKind::Rigid || Get(constraint_, param::kDriven) != 0.0 ||
                  !(isAngle ? assembly::CanTurn(kind) : assembly::CanSlide(kind));
        const auto now = model_->solver_->PositionOf(index_);
        value_ = isHeld_ ? Get(constraint_, isAngle ? param::kAngleDeg : param::kOffset) : isAngle ? now.turnDeg : now.slide;
        for (const auto& part : model_->solver_->Parts()) {
            const auto& b = part.bounds;
            size_ = std::max({size_, b.max.x - b.min.x, b.max.y - b.min.y, b.max.z - b.min.z});
        }
    }

    [[nodiscard]] const std::string& FeatureId() const override { return constraint_.id; }
    [[nodiscard]] double Value() const override { return value_; }
    [[nodiscard]] std::vector<ComponentPlace> Places() const override { return model_->Moved(); }
    [[nodiscard]] std::optional<std::pair<std::string, std::string>> StoppedBy() const override { return stoppedBy_; }

    bool To(double value) override {
        stoppedBy_.reset();
        auto& solver = *model_->solver_;
        // The solver finds its way in small steps, and with contacts no part may jump over another one.
        const bool isAngle = what_ == assembly::DrivenValue::Angle;
        double step = isAngle ? 5.0 : std::max(0.1 * size_, 1.0);
        if (!contacts_.IsEmpty()) {
            const double way = std::max(contacts_.Step(), 0.05);
            step = std::min(step, isAngle ? way / std::max(size_, 1.0) * 57.3 : way);
        }
        const double from = value_;
        const int steps = static_cast<int>(std::clamp(std::ceil(std::abs(value - from) / std::max(step, 1.0e-3)), 1.0, 2000.0));
        const auto isFree = [&](double at) {
            if (!solver.Drive(index_, what_, at)) {
                return false;
            }
            const auto hit = contacts_.Find();
            if (hit) {
                stoppedBy_ = hit->bodies;
            }
            return !hit;
        };
        for (int i = 1; i <= steps; ++i) {
            const double next = i == steps ? value : from + (value - from) * i / steps;
            if (isFree(next)) {
                value_ = next;
                continue;
            }
            double high = next;
            static_cast<void>(solver.Drive(index_, what_, value_));
            for (int half = 0; half < 10; ++half) {
                const double middle = 0.5 * (value_ + high);
                if (isFree(middle)) {
                    value_ = middle;
                } else {
                    high = middle;
                    static_cast<void>(solver.Drive(index_, what_, value_));
                }
            }
            return false;
        }
        return true;
    }

    [[nodiscard]] std::map<std::string, double> Parameters() const override {
        if (!isHeld_) {
            return {};
        }
        if (what_ == assembly::DrivenValue::Offset) {
            return {{param::kOffset, value_}};
        }
        const double inside = value_ - 360.0 * std::floor(value_ / 360.0);
        const bool folds = static_cast<int>(Get(constraint_, param::kKind)) == static_cast<int>(ConstraintKind::Angle);
        return {{param::kAngleDeg, inside > 180.0 ? (folds ? 360.0 - inside : inside - 360.0) : inside}};
    }

private:
    [[nodiscard]] static std::vector<std::vector<std::size_t>> EveryPart(const AssemblyModel& model) {
        std::vector<std::size_t> all;
        for (std::size_t i = 0; i < model.parts_.size(); ++i) {
            if (!model.parts_[i].bodyId.empty()) {
                all.push_back(i);
            }
        }
        return {all};
    }

    std::shared_ptr<AssemblyModel> model_;
    FeatureNode constraint_;
    std::size_t index_;
    assembly::DrivenValue what_;
    Contacts contacts_;
    bool isHeld_ = true; // The feature holds the value, so it changes with the drive
    double value_ = 0.0;
    double size_ = 1.0; // Of the largest part, in mm
    std::optional<std::pair<std::string, std::string>> stoppedBy_;
};

std::vector<assembly::DrivenValue> DrivenValuesOf(const FeatureNode& constraint) {
    using assembly::DrivenValue;
    if (constraint.type != FeatureType::Constraint) {
        return {};
    }
    switch (static_cast<ConstraintKind>(static_cast<int>(Get(constraint, param::kKind)))) {
    case ConstraintKind::Mate:
    case ConstraintKind::Flush:
    case ConstraintKind::Insert:
    case ConstraintKind::Planar:
    case ConstraintKind::Slider: return {DrivenValue::Offset};
    case ConstraintKind::Angle:
    case ConstraintKind::Rotational: return {DrivenValue::Angle};
    case ConstraintKind::Cylindrical: return {DrivenValue::Angle, DrivenValue::Offset};
    default: return {};
    }
}

std::shared_ptr<ConstraintDrive> AssemblyModel::Drive(std::shared_ptr<AssemblyModel> model, const FeatureNode& constraint,
                                                      assembly::DrivenValue what, bool stopAtContact) {
    const auto found = std::find_if(model->constraints_.begin(), model->constraints_.end(),
                                    [&](const auto& c) { return c.featureId == constraint.id; });
    if (found == model->constraints_.end() || !found->index) {
        return nullptr;
    }
    const std::size_t index = *found->index;
    auto drive = std::make_shared<Driver>(model, constraint, index, what, stopAtContact);
    return model->solver_->Drive(index, what, drive->Value()) ? drive : nullptr;
}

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
