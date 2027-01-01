#include "spark3d/motion/study_scene.hpp"

#include "spark3d/constants/physical_constants.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/kernel/body_inertia.hpp"
#include "spark3d/motion/holds.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::motion {

namespace {

using assembly::ConstraintKind;
using kernel::Result;

constexpr double kGravity = 1000.0 * constants::kStandardGravity; // mm/s²

class Builder {
public:
    Builder(const document::ICommandSession& session, const MotionStudy& study, const DensityOf& densityOf, bool withPieces)
        : session_(session), study_(study), densityOf_(densityOf), withPieces_(withPieces || study.collides || study.hasFloor) {}

    Result<StudyScene> Build() {
        mechanism_ = document::MechanismOf(session_);
        for (const auto& held : mechanism_.held) { // Followers stay on their cam by touching it.
            if (held.constraint.kind == ConstraintKind::Cam && !IsReleased(held)) {
                withPieces_ = true;
                out_.scene.contacts.emplace_back(static_cast<std::size_t>(held.constraint.a), static_cast<std::size_t>(held.constraint.b));
            }
        }
        AddContactSets();
        AddBodies();
        if (error_.empty()) {
            AddHolds();
        }
        AddSurroundings();
        for (const auto& d : study_.drivers) {
            if (d.active && error_.empty()) {
                AddDriver(d);
            }
        }
        if (error_.empty()) {
            CheckThatItMoves();
        }
        return error_.empty() ? Result<StudyScene>::Success(std::move(out_)) : Result<StudyScene>::Failure(error_);
    }

private:
    [[nodiscard]] bool IsReleased(const document::Mechanism::Held& held) const {
        return std::find(study_.released.begin(), study_.released.end(), held.featureId) != study_.released.end();
    }

    void AddContactSets() {
        for (const auto& f : session_.ListFeatures()) {
            const auto kind = f.parameters.find("kind");
            if (f.type != document::FeatureType::Constraint || f.suppressed || f.rolledBack || kind == f.parameters.end() ||
                static_cast<ConstraintKind>(static_cast<int>(kind->second)) != ConstraintKind::ContactSet) {
                continue;
            }
            withPieces_ = true;
            for (std::size_t a = 0; a < f.toolBodyIds.size(); ++a) {
                for (std::size_t b = a + 1; b < f.toolBodyIds.size(); ++b) {
                    const auto first = PartOf(f.toolBodyIds[a]);
                    const auto second = PartOf(f.toolBodyIds[b]);
                    if (first && second && *first != *second) {
                        out_.scene.contacts.emplace_back(*first, *second);
                    }
                }
            }
        }
    }

    [[nodiscard]] std::optional<std::size_t> PartOf(const std::string& bodyId) const {
        const auto found = std::find_if(mechanism_.parts.begin(), mechanism_.parts.end(), [&](const auto& p) { return p.bodyId == bodyId; });
        return found == mechanism_.parts.end() ? std::nullopt : std::optional(static_cast<std::size_t>(found - mechanism_.parts.begin()));
    }

    void AddBodies() {
        // What was modeled in the assembly, and copies in patterns, hold still. Others can run into them.
        int still = 0;
        for (const auto& body : session_.ListBodies()) {
            if (!PartOf(body.id)) {
                if (const auto shape = session_.GetBodyShape(body.id)) {
                    mechanism_.parts.push_back({{}, body.id, body.id, {}, true, shape.value, nullptr});
                    ++still;
                }
            }
        }
        if (still > 0) {
            out_.notes.push_back(still == 1 ? "One body that was modeled in the assembly, or is a copy in a pattern, holds still"
                                            : std::to_string(still) + " bodies that were modeled in the assembly, or are copies in a pattern, hold still");
        }
        out_.parts = mechanism_.parts;
        for (const auto& part : mechanism_.parts) {
            out_.scene.bodies.push_back(BodyOf(part));
        }
    }

    Body BodyOf(const document::Mechanism::Part& part) {
        Body b;
        b.place = part.place;
        b.fixed = part.fixed;
        if (part.shape.IsNull()) {
            b.fixed = true; // An empty part
            return b;
        }
        // Copies of a part share their work.
        const void* key = part.source ? static_cast<const void*>(part.source.get()) : static_cast<const void*>(&part);
        if (auto& known = inertias_[key]; !known) {
            known = kernel::InertiaOf(part.shape);
        }
        const auto& found = *inertias_[key];
        if (found) {
            const double kgPerMm3 = std::max(densityOf_(part.bodyId), 1.0) * 1.0e-9;
            const auto& v = found.value;
            b.massKg = v.volume * kgPerMm3;
            b.center = v.center;
            b.inertia = {{v.xx * kgPerMm3, v.yy * kgPerMm3, v.zz * kgPerMm3, v.xy * kgPerMm3, v.xz * kgPerMm3, v.yz * kgPerMm3}};
        } else if (!part.fixed) {
            error_ = part.name + " cannot move. " + found.error;
        }
        if (const auto bounds = session_.GetBodyBoundingBox(part.bodyId)) {
            b.size = std::max({bounds.value.SizeX(), bounds.value.SizeY(), bounds.value.SizeZ(), 1.0e-3});
            const double lowest = LowestOf(bounds.value);
            lowest_ = std::min(lowest_, lowest);
        }
        if (withPieces_) {
            const auto [pieces, isNew] = pieces_.try_emplace(key);
            if (isNew) {
                pieces->second = ConvexPieces(part.shape);
            }
            b.pieces = pieces->second;
        }
        return b;
    }

    /// Along the direction of gravity
    [[nodiscard]] double LowestOf(const kernel::BoundingBox& box) const {
        const Vec3 up = Unit(study_.down) * -1.0;
        const auto least = [](double way, double from, double to) { return std::min(way * from, way * to); };
        return least(up.x, box.min.x, box.max.x) + least(up.y, box.min.y, box.max.y) + least(up.z, box.min.z, box.max.z);
    }

    void AddHolds() {
        std::vector<std::optional<std::size_t>> holdOf(mechanism_.held.size());
        for (std::size_t i = 0; i < mechanism_.held.size(); ++i) {
            const auto& held = mechanism_.held[i];
            auto constraint = held.constraint;
            const bool isReleased = IsReleased(held);
            const auto kind = constraint.kind;
            if (assembly::IsLink(kind) || (isReleased && !assembly::IsJoint(kind))) {
                continue;
            }
            constraint.driven = constraint.driven && !isReleased && !HasMotor(held.featureId);
            const auto hold = HoldOf(constraint, out_.scene.bodies, held.position);
            if (!hold) {
                out_.notes.push_back(kind == ConstraintKind::Cam ? held.name + " only presses: the follower can lift off its cam"
                                                                 : held.name + " is left out, because a motion cannot follow it");
                continue;
            }
            holdOf[i] = out_.scene.holds.size();
            out_.scene.holds.push_back(*hold);
            out_.scene.holds.back().source = i;
            out_.joints.push_back({held.featureId, held.name});
        }
        for (std::size_t i = 0; i < mechanism_.held.size(); ++i) {
            const auto& held = mechanism_.held[i];
            if (!held.coupling || IsReleased(held)) {
                continue;
            }
            const auto first = holdOf[held.coupling->firstJoint];
            const auto second = holdOf[held.coupling->secondJoint];
            if (first && second) {
                out_.scene.coupled.push_back({i, *first, *second, held.coupling->secondSlides, held.coupling->firstFactor, held.coupling->secondFactor});
            }
        }
    }

    [[nodiscard]] bool HasMotor(const std::string& jointId) const {
        return std::any_of(study_.drivers.begin(), study_.drivers.end(),
                           [&](const auto& d) { return d.active && d.kind == Driver::Kind::Motor && d.jointId == jointId; });
    }

    void AddSurroundings() {
        auto& scene = out_.scene;
        const Vec3 down = Unit(study_.down);
        scene.gravity = study_.hasGravity ? down * kGravity : Vec3{};
        scene.collides = study_.collides;
        scene.friction = study_.friction;
        scene.bounce = study_.bounce;
        if (study_.hasFloor && lowest_ < std::numeric_limits<double>::max()) {
            scene.floor = Floor{down * -(lowest_ - study_.floorDrop), down * -1.0};
        }
    }

    void AddDriver(const Driver& d) {
        if (d.kind == Driver::Kind::Motor) {
            AddMotor(d);
            return;
        }
        const auto end = EndOf(d, d.bodyId, d.itemId);
        if (!end) {
            return;
        }
        if (d.kind == Driver::Kind::Force) {
            Vec3 way = d.alongFace ? end->way * -1.0 : Unit(d.direction);
            way = d.flipped ? way * -1.0 : way;
            out_.scene.pushes.push_back({end->body, end->point, way * d.value, d.turnsWithPart, d.from, d.until});
            return;
        }
        const auto other = EndOf(d, d.otherBodyId, d.otherItemId);
        if (!other) {
            return;
        }
        if (Length(other->point - end->point) < 1.0e-6) {
            error_ = d.name + " has both ends at the same place.";
            return;
        }
        out_.scene.springs.push_back({end->body, other->body, end->point, other->point, d.newtonPerMm, d.damping,
                                      d.restLength > 0.0 ? std::optional(d.restLength) : std::nullopt});
        out_.springs.push_back(d);
    }

    void AddMotor(const Driver& d) {
        const auto found = std::find_if(out_.joints.begin(), out_.joints.end(), [&](const auto& j) { return j.featureId == d.jointId; });
        if (found == out_.joints.end()) {
            error_ = d.name + " has lost its joint.";
            return;
        }
        out_.scene.motors.push_back({static_cast<std::size_t>(found - out_.joints.begin()), d.slides, d.drive, d.value, d.most, d.from, d.until});
        out_.motors.push_back(d);
    }

    struct End {
        std::size_t body = 0;
        Vec3 point{};
        Vec3 way{}; // Out of a face
    };
    std::optional<End> EndOf(const Driver& d, const std::string& bodyId, const std::string& itemId) {
        if (bodyId.empty()) {
            return End{Ground(), d.place, {0.0, 0.0, 1.0}};
        }
        const auto body = PartOf(bodyId);
        const auto item = document::FindHeldItem(session_, bodyId, itemId, false);
        if (!body || !item) {
            error_ = d.name + " has lost its place. Select it again.";
            return std::nullopt;
        }
        return End{*body, item.value.point, item.value.direction};
    }

    /// A body that stands for the model, for springs that hang from a place
    std::size_t Ground() {
        if (!ground_) {
            ground_ = out_.scene.bodies.size();
            Body still;
            still.fixed = true;
            out_.scene.bodies.push_back(still);
            out_.parts.push_back({{}, {}, "Ground", {}, true, {}, nullptr});
        }
        return *ground_;
    }

    void CheckThatItMoves() {
        const bool allFixed = std::all_of(out_.scene.bodies.begin(), out_.scene.bodies.end(), [](const auto& b) { return b.fixed; });
        if (allFixed) {
            error_ = "All parts are grounded, so nothing can move. Turn Grounded off for the parts that should.";
            return;
        }
        auto holds = out_.scene.holds;
        if (RemoveRepeats(holds, out_.scene.bodies) > 0) {
            return;
        }
        std::set<std::string> names;
        for (const auto& joint : out_.joints) {
            names.insert(joint.name);
        }
        std::string list;
        for (const auto& name : names) {
            list += (list.empty() ? "" : ", ") + name;
            if (list.size() > 200) {
                list += " and others";
                break;
            }
        }
        error_ = "Nothing can move, because these hold every part: " + list + ". Release one of them in the settings of the study.";
    }

    const document::ICommandSession& session_;
    const MotionStudy& study_;
    const DensityOf& densityOf_;
    bool withPieces_;
    document::Mechanism mechanism_;
    StudyScene out_;
    std::string error_;
    std::map<const void*, std::optional<Result<kernel::BodyInertia>>> inertias_;
    std::map<const void*, std::vector<std::vector<Vec3>>> pieces_;
    std::optional<std::size_t> ground_;
    double lowest_ = std::numeric_limits<double>::max();
};

} // namespace

Result<StudyScene> SceneOf(const document::ICommandSession& session, const MotionStudy& study, const DensityOf& densityOf, bool withPieces) {
    if (auto problem = ProblemOf(study); !problem.empty()) {
        return Result<StudyScene>::Failure(std::move(problem));
    }
    return Builder(session, study, densityOf, withPieces).Build();
}

std::vector<document::ComponentPlace> StudyScene::PlacesAt(const Moment& moment) const {
    std::vector<document::ComponentPlace> out;
    for (std::size_t i = 0; i < parts.size() && i < moment.bodies.size(); ++i) {
        if (!parts[i].featureId.empty() && !scene.bodies[i].fixed && moment.bodies[i].place != parts[i].place) {
            out.push_back({parts[i].featureId, parts[i].bodyId, moment.bodies[i].place});
        }
    }
    return out;
}

} // namespace spark3d::motion
