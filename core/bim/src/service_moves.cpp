#include "service_moves.hpp"

#include "run_joints.hpp"

#include "spark3d/bim/equipment.hpp"
#include "spark3d/bim/part_form.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <deque>
#include <map>
#include <set>
#include <string_view>
#include <utility>

namespace spark3d::bim {

namespace {

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 Plus(const Vec3& a, const Vec3& b, double by = 1.0) {
    return {a.x + b.x * by, a.y + b.y * by, a.z + b.z * by};
}
/// What is left of a move without its part in this direction
Vec3 Across(const Vec3& move, const Vec3& along) {
    return Plus(move, along, -Dot(move, along));
}
bool IsNothing(const Vec3& move) {
    return Dot(move, move) < 1e-14;
}

class Follower {
public:
    explicit Follower(const std::vector<IfcElement>& parts) : parts_(parts), joints_(RunJointsOf(parts)), isDone_(joints_.size(), false) {
        for (std::size_t j = 0; j < joints_.size(); ++j) {
            for (const auto& end : joints_[j].ends) {
                runs_[end.run].ends[end.end] = j;
            }
            if (joints_[j].through) {
                runs_[*joints_[j].through].sides.push_back(j);
            }
        }
        for (std::size_t i = 0; i < parts.size(); ++i) {
            const auto* kind = EquipmentKindOf(parts[i]);
            if (kind && kind->service != Service::Power) {
                devices_[i] = JointsIn(parts[i].bounds);
            }
        }
    }

    void Move(const std::set<std::string_view>& ids, const Vec3& by) {
        for (const auto& [run, joined] : runs_) {
            if (ids.contains(parts_[run].globalId)) {
                const Vec3 along = AxesOf(*parts_[run].form).along;
                for (const std::size_t end : {0U, 1U}) {
                    const auto& main = joints_[joined.ends[end]].through;
                    const bool isHeld = main && !ids.contains(parts_[*main].globalId) && std::abs(Dot(along, AxesOf(*parts_[*main].form).along)) < 0.99;
                    waiting_.push_back({joined.ends[end], isHeld ? Across(by, along) : by}); // It stays at the side of the other one.
                }
                Pass(run, by);
            }
        }
        for (const auto& [device, joints] : devices_) {
            if (ids.contains(parts_[device].globalId)) {
                hasGone_.insert(device);
                for (const std::size_t joint : joints) {
                    waiting_.push_back({joint, by});
                }
            }
        }
        while (!waiting_.empty()) {
            const auto [joint, way] = waiting_.front();
            waiting_.pop_front();
            MoveJoint(joint, way);
        }
    }

    [[nodiscard]] const std::map<std::size_t, std::array<Vec3, 2>>& Runs() const { return newLines_; }
    [[nodiscard]] const std::map<std::size_t, Vec3>& Devices() const { return newPlaces_; }

private:
    struct Joined {
        std::array<std::size_t, 2> ends{};
        std::vector<std::size_t> sides; // The joints of the branches along it
    };

    std::vector<std::size_t> JointsIn(const Aabb3& box) const {
        std::vector<std::size_t> out;
        for (std::size_t j = 0; j < joints_.size(); ++j) {
            const Vec3& p = joints_[j].at;
            constexpr double kNear = 0.005;
            if (p.x > box.min.x - kNear && p.x < box.max.x + kNear && p.y > box.min.y - kNear && p.y < box.max.y + kNear && p.z > box.min.z - kNear && p.z < box.max.z + kNear) {
                out.push_back(j);
            }
        }
        return out;
    }

    /// Moves the branches of a run sideways with it.
    void Pass(std::size_t run, const Vec3& by) {
        const Vec3 side = Across(by, AxesOf(*parts_[run].form).along);
        for (const std::size_t joint : runs_[run].sides) {
            waiting_.push_back({joint, side});
        }
    }

    void MoveJoint(std::size_t j, const Vec3& by) {
        if (isDone_[j] || IsNothing(by)) {
            return;
        }
        isDone_[j] = true;
        const auto& joint = joints_[j];
        for (const auto& end : joint.ends) {
            auto [line, isNew] = newLines_.try_emplace(end.run);
            const auto& form = *parts_[end.run].form;
            if (isNew) {
                line->second = {form.line[0], form.line[1]};
            }
            line->second[end.end] = Plus(form.line[end.end], by);
            const Vec3 side = Across(by, AxesOf(form).along);
            waiting_.push_back({runs_[end.run].ends[1 - end.end], side});
            Pass(end.run, side);
        }
        if (joint.through) {
            const Vec3 side = Across(by, AxesOf(*parts_[*joint.through].form).along);
            for (const std::size_t end : runs_[*joint.through].ends) {
                waiting_.push_back({end, side});
            }
            Pass(*joint.through, side);
        }
        for (const auto& [device, joints] : devices_) {
            if (std::find(joints.begin(), joints.end(), j) != joints.end() && hasGone_.insert(device).second) {
                newPlaces_[device] = by;
                for (const std::size_t other : joints) {
                    waiting_.push_back({other, by});
                }
            }
        }
    }

    const std::vector<IfcElement>& parts_;
    std::vector<RunJoint> joints_;
    std::vector<bool> isDone_;
    std::map<std::size_t, Joined> runs_;
    std::map<std::size_t, std::vector<std::size_t>> devices_;
    std::set<std::size_t> hasGone_;
    std::deque<std::pair<std::size_t, Vec3>> waiting_;
    std::map<std::size_t, std::array<Vec3, 2>> newLines_;
    std::map<std::size_t, Vec3> newPlaces_;
};

} // namespace

Result<bool> FollowServices(const IfcDocument& building, IfcDocument& moved, const std::vector<std::string>& ids, const Vec3& by) {
    using Answer = Result<bool>;
    const std::set<std::string_view> all(ids.begin(), ids.end());
    const auto& parts = building.Elements();
    const bool hasServices = std::any_of(parts.begin(), parts.end(), [&](const auto& part) { return all.contains(part.globalId) && (IsServiceRun(part) || EquipmentKindOf(part)); });
    if (!hasServices) {
        return Answer::Success(true);
    }
    Follower follower(parts);
    follower.Move(all, by);
    for (const auto& [run, line] : follower.Runs()) {
        auto part = parts[run];
        auto form = *part.form;
        const Vec3 along = AxesOf(form).along;
        if (Dot(Plus(line[1], line[0], -1.0), along) < 0.01) {
            return Answer::Failure(part.name + " would have no length left.");
        }
        form.line = {line[0], line[1]};
        SetForm(part, std::move(form));
        moved.UpdateElement(part);
    }
    for (const auto& [device, way] : follower.Devices()) {
        auto part = parts[device];
        part.bounds = {Plus(part.bounds.min, way), Plus(part.bounds.max, way)};
        moved.UpdateElement(part);
    }
    return Answer::Success(true);
}

} // namespace spark3d::bim
