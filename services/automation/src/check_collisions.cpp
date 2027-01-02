#include "check_collisions.hpp"

#include "list_geometry.hpp"
#include "request_checks.hpp"

#include "spark3d/assembly/clearance.hpp"
#include "spark3d/document/assembly_state.hpp"
#include "spark3d/document/clearance_settings.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/fastener_stack.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/welds.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <utility>

namespace spark3d::services::automation {

using namespace document;
using assembly::DrivenValue;
using assembly::PairState;
using kernel::Plane3;
using kernel::Vec3;

namespace {

constexpr int kUsualSteps = 24;
constexpr int kMostSteps = 360;
constexpr std::chrono::seconds kLongest{60}; // AI programs do not wait much longer for an answer.

double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

/// `v` in the directions of `from`, laid along those of `to`
Vec3 Turned(const Vec3& v, const Plane3& from, const Plane3& to) {
    const double x = Dot(v, from.xDir);
    const double y = Dot(v, Cross(from.normal, from.xDir));
    const double z = Dot(v, from.normal);
    const Vec3 toY = Cross(to.normal, to.xDir);
    return {to.xDir.x * x + toY.x * y + to.normal.x * z, to.xDir.y * x + toY.y * y + to.normal.y * z, to.xDir.z * x + toY.z * y + to.normal.z * z};
}

/// Where the origin and the axes of the model go when a part moves between two places
Plane3 WayBetween(const Plane3& from, const Plane3& to) {
    const Vec3 origin = Turned({-from.origin.x, -from.origin.y, -from.origin.z}, from, to);
    Plane3 way;
    way.origin = {origin.x + to.origin.x, origin.y + to.origin.y, origin.z + to.origin.z};
    way.normal = Turned({0.0, 0.0, 1.0}, from, to);
    way.xDir = Turned({1.0, 0.0, 0.0}, from, to);
    return way;
}

double NumberOf(const json& arguments, const char* name, double otherwise) {
    const auto found = arguments.find(name);
    if (found == arguments.end()) {
        return otherwise;
    }
    if (!found->is_number()) {
        throw ApiError(std::string("'") + name + "' must be a number");
    }
    return found->get<double>();
}

/// What a pair does during a motion
struct Clash {
    double largest = -1.0;
    double largestAt = 0.0;
    std::vector<std::pair<std::size_t, std::size_t>> steps; // First and last one of each time that they overlap
};

class CollisionCheck {
public:
    CollisionCheck(ICommandSession& session, const json& arguments)
        : session_(session), arguments_(arguments), features_(session.ListFeatures()), end_(std::chrono::steady_clock::now() + kLongest) {
        ReadParts();
        options_.least = std::max(NumberOf(arguments, "gap", 0.0), 0.0);
        options_.withTouching = arguments.value("touching", json(false)) == json(true);
        options_.ignored = ReadClearanceSettings(session).ignored;
    }

    json Run() { return arguments_.contains("joint") ? WhileMoving() : AsTheyAre(); }

private:
    void ReadParts();
    json AsTheyAre();
    json WhileMoving();
    void ReadMotion(const FeatureNode& joint);
    void AddStep(const assembly::ClearanceReport& report, std::size_t step);
    [[nodiscard]] assembly::ClearanceReport Check(const std::vector<assembly::CheckedPart>& parts);
    [[nodiscard]] std::vector<assembly::CheckedPart> PartsAt(const std::vector<ComponentPlace>& places);
    [[nodiscard]] json PairToJson(const std::string& a, const std::string& b) const;
    void Note(std::string text) {
        if (std::ranges::find(notes_, text) == notes_.end()) {
            notes_.push_back(std::move(text));
        }
    }

    ICommandSession& session_;
    const json& arguments_;
    std::vector<FeatureNode> features_;
    std::chrono::steady_clock::time_point end_;
    std::vector<assembly::CheckedPart> parts_;
    std::map<std::string, std::string> names_;
    assembly::ClearanceOptions options_;
    std::vector<std::string> notes_;

    DrivenValue what_ = DrivenValue::Angle;
    std::vector<double> values_;
    std::map<std::pair<std::string, std::string>, Clash> clashes_;
};

void CollisionCheck::ReadParts() {
    std::set<std::string> chosen;
    if (const auto bodies = arguments_.find("bodies"); bodies != arguments_.end()) {
        if (!bodies->is_array()) {
            throw ApiError("'bodies' must be a list of bodies");
        }
        for (const auto& each : *bodies) {
            if (!each.is_string()) {
                throw ApiError("'bodies' must hold IDs or names");
            }
            chosen.insert(FindBody(each.get<std::string>(), session_));
        }
    }
    for (const auto& body : session_.ListBodies()) {
        names_[body.id] = body.name;
        if (!chosen.empty() && !chosen.contains(body.id)) {
            continue;
        }
        if (const auto shape = session_.GetBodyShape(body.id)) {
            parts_.push_back({body.id, shape.value});
        }
    }
    if (parts_.size() < 2) {
        throw ApiError("A check for collisions needs two bodies or more");
    }
}

assembly::ClearanceReport CollisionCheck::Check(const std::vector<assembly::CheckedPart>& parts) {
    auto report = assembly::CheckClearances(parts, options_, [this](double) { return std::chrono::steady_clock::now() < end_; });
    if (LeaveOutThreads(report, session_) > 0) {
        Note("Screws in their threads are left out");
    }
    if (LeaveOutMeetingWelds(report, session_) > 0) {
        Note("Welds that meet are left out");
    }
    for (const auto& pair : report.pairs) {
        if (pair.state == PairState::NotChecked) {
            Note(names_[pair.a] + " and " + names_[pair.b] + " could not be checked: " + pair.note);
        }
    }
    return report;
}

json CollisionCheck::PairToJson(const std::string& a, const std::string& b) const {
    return {{"bodies", {a, b}}, {"names", {names_.at(a), names_.at(b)}}};
}

json CollisionCheck::AsTheyAre() {
    const auto report = Check(parts_);
    json j{{"parts", parts_.size()}, {"overlaps", json::array()}};
    for (const auto& pair : report.pairs) {
        json one = PairToJson(pair.a, pair.b);
        one["at"] = ToJson(pair.atA);
        if (pair.state == PairState::Overlap) {
            one["volume"] = Tidy(pair.volume);
            j["overlaps"].push_back(std::move(one));
        } else if (pair.state == PairState::TooClose) {
            one["distance"] = Tidy(pair.distance);
            j["tooClose"].push_back(std::move(one));
        } else if (pair.state == PairState::Touch && options_.withTouching) {
            j["touching"].push_back(std::move(one));
        }
    }
    if (report.wasStopped) {
        Note("The check took too long and is not complete. Name fewer bodies");
    }
    if (!notes_.empty()) {
        j["notes"] = notes_;
    }
    return j;
}

/// The values to go through, and whether they are angles or lengths
void CollisionCheck::ReadMotion(const FeatureNode& joint) {
    const auto possible = DrivenValuesOf(joint);
    if (possible.empty()) {
        throw ApiError("'" + joint.name + "' has no angle or offset that could move. Name a joint or a constraint with one");
    }
    what_ = possible.front();
    if (arguments_.contains("value")) {
        const auto asked = TextOf(arguments_, "value");
        if (asked != param::kAngleDeg && asked != param::kOffset) {
            throw ApiError("'value' must be angleDeg or offset");
        }
        what_ = asked == param::kAngleDeg ? DrivenValue::Angle : DrivenValue::Offset;
        if (std::ranges::find(possible, what_) == possible.end()) {
            throw ApiError("'" + joint.name + "' has no " + asked + " that could move");
        }
    }
    const auto get = [&](const char* name) {
        const auto found = joint.parameters.find(name);
        return found == joint.parameters.end() ? 0.0 : found->second;
    };
    const bool turns = what_ == DrivenValue::Angle;
    const bool isLimited = get(turns ? param::kTurnLimited : param::kSlideLimited) != 0.0;
    if (!turns && !isLimited && (!arguments_.contains("from") || !arguments_.contains("to"))) {
        throw ApiError("Say how far '" + joint.name + "' slides, with from and to in mm");
    }
    const double from = NumberOf(arguments_, "from", isLimited ? get(turns ? param::kTurnMin : param::kSlideMin) : 0.0);
    const double to = NumberOf(arguments_, "to", isLimited ? get(turns ? param::kTurnMax : param::kSlideMax) : 360.0);
    const double steps = NumberOf(arguments_, "steps", kUsualSteps);
    if (!std::isfinite(from) || !std::isfinite(to) || steps < 1.0 || steps > kMostSteps || steps != std::floor(steps)) {
        throw ApiError("'steps' must be a whole number from 1 to " + std::to_string(kMostSteps));
    }
    for (int i = 0; i <= static_cast<int>(steps); ++i) {
        values_.push_back(from + (to - from) * i / steps);
    }
}

std::vector<assembly::CheckedPart> CollisionCheck::PartsAt(const std::vector<ComponentPlace>& places) {
    auto parts = parts_;
    for (auto& part : parts) {
        const auto placed = ComponentOfBody(features_, part.id);
        if (placed.component == nullptr) {
            continue;
        }
        const auto moved = std::ranges::find(places, placed.component->id, &ComponentPlace::featureId);
        if (moved == places.end()) {
            continue;
        }
        if (placed.pattern != nullptr) {
            Note("Copies that a pattern makes of a moving part are checked where they are now");
            continue;
        }
        const auto there = kernel::PlaceCopy(part.shape, WayBetween(placed.component->plane, moved->place));
        if (!there) {
            throw ApiError(there.error);
        }
        part.shape = there.value;
    }
    return parts;
}

void CollisionCheck::AddStep(const assembly::ClearanceReport& report, std::size_t step) {
    for (const auto& pair : report.pairs) {
        if (pair.state != PairState::Overlap) {
            continue;
        }
        auto& clash = clashes_[{pair.a, pair.b}];
        if (pair.volume > clash.largest) {
            clash.largest = pair.volume;
            clash.largestAt = values_[step];
        }
        if (!clash.steps.empty() && clash.steps.back().second + 1 == step) {
            clash.steps.back().second = step;
        } else {
            clash.steps.emplace_back(step, step);
        }
    }
}

json CollisionCheck::WhileMoving() {
    const auto joint = session_.GetFeature(FindFeature(TextOf(arguments_, "joint"), session_));
    ReadMotion(*joint);
    options_.withTouching = false;
    options_.least = 0.0;
    const auto drive = session_.DriveConstraint(joint->id, what_, false);
    if (!drive) {
        throw ApiError(drive.error);
    }
    json missed = json::array();
    std::size_t checked = 0;
    for (std::size_t i = 0; i < values_.size(); ++i) {
        if (!drive.value->To(values_[i])) {
            missed.push_back(Tidy(values_[i]));
            continue;
        }
        const auto report = Check(PartsAt(drive.value->Places()));
        if (report.wasStopped) {
            Note("The check took too long and ended before " + std::to_string(values_[i]) + ". Ask for a shorter way, fewer steps or fewer bodies");
            break;
        }
        AddStep(report, i);
        ++checked;
    }
    json j{{"parts", parts_.size()}, {"joint", joint->name}, {"value", what_ == DrivenValue::Angle ? param::kAngleDeg : param::kOffset}, {"from", values_.front()}, {"to", values_.back()}, {"positions", checked}, {"overlaps", json::array()}};
    for (const auto& [pair, clash] : clashes_) {
        json one = PairToJson(pair.first, pair.second);
        one["largestVolume"] = Tidy(clash.largest);
        one["largestAt"] = Tidy(clash.largestAt);
        for (const auto& [first, last] : clash.steps) {
            one["ranges"].push_back({Tidy(values_[first]), Tidy(values_[last])});
        }
        j["overlaps"].push_back(std::move(one));
    }
    if (!missed.empty()) {
        j["notReached"] = std::move(missed);
    }
    if (!notes_.empty()) {
        j["notes"] = notes_;
    }
    return j;
}

} // namespace

json CheckCollisions(ICommandSession& session, const json& arguments) { return CollisionCheck(session, arguments).Run(); }

} // namespace spark3d::services::automation
