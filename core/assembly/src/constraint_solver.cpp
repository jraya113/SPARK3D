#include "spark3d/assembly/constraint_solver.hpp"

#include "constraint_equations.hpp"
#include "free_motions.hpp"
#include "link_motion.hpp"
#include "spark3d/assembly/outline.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <utility>

namespace spark3d::assembly {

using namespace solving;

ConstraintSolver::ConstraintSolver(std::vector<RigidPart> parts, std::vector<PartConstraint> constraints)
    : parts_(std::move(parts)), constraints_(std::move(constraints)), errors_(constraints_.size()), links_(constraints_.size()) {
    for (std::size_t i = 0; i < constraints_.size(); ++i) {
        auto& c = constraints_[i];
        if (IsLink(c.kind)) {
            continue;
        }
        for (auto* datum : {&c.first, &c.second, &c.third}) {
            datum->direction = Unit(datum->direction);
            const Vec3 x = datum->xDir - datum->direction * Dot(datum->xDir, datum->direction);
            datum->xDir = Length(x) > 1.0e-6 ? Unit(x) : Square(datum->direction);
        }
        const auto exists = [&](int part) { return part >= 0 && static_cast<std::size_t>(part) < parts_.size(); };
        if (!exists(c.a) || !exists(c.b) || (c.kind == ConstraintKind::Symmetry && !exists(c.c))) {
            errors_[i] = "The part is not there";
        } else if (c.a == c.b) {
            errors_[i] = "Select faces of two different parts";
        } else {
            errors_[i] = Problem(c);
        }
    }
    PrepareLinks();
}

ConstraintSolver::~ConstraintSolver() = default;

void ConstraintSolver::PrepareLinks() {
    const auto jointAt = [&](int index) -> const PartConstraint& { return constraints_[static_cast<std::size_t>(index)]; };
    const auto isFixed = [&](int part) { return parts_[static_cast<std::size_t>(part)].fixed; };
    std::vector<std::size_t> usable;
    for (std::size_t i = 0; i < constraints_.size(); ++i) {
        auto& c = constraints_[i];
        if (!IsLink(c.kind)) {
            continue;
        }
        if (errors_[i] = LinkProblem(c, constraints_); !errors_[i].empty()) {
            continue;
        }
        const int secondIndex = c.kind == ConstraintKind::Screw ? c.firstJoint : c.secondJoint;
        if (!errors_[static_cast<std::size_t>(c.firstJoint)].empty() || !errors_[static_cast<std::size_t>(secondIndex)].empty()) {
            errors_[i] = "Its joint does not work";
            continue;
        }
        const auto& first = jointAt(c.firstJoint);
        const auto& second = jointAt(secondIndex);
        // The part that both joints share holds the axes. Without one, it is the part that cannot move.
        const auto signOf = [&](const PartConstraint& joint, const PartConstraint& other) {
            const bool shareA = joint.a == other.a || joint.a == other.b;
            const bool shareB = joint.b == other.a || joint.b == other.b;
            const bool frameIsB = shareA != shareB ? shareB : isFixed(joint.b) && !isFixed(joint.a);
            return frameIsB ? -1.0 : 1.0;
        };
        Link& link = links_[i];
        link.first = {c.firstJoint, signOf(first, second)};
        link.second = {secondIndex, signOf(second, first)};
        const auto axisOf = [&](const PartConstraint& joint) {
            return TurnBy(parts_[static_cast<std::size_t>(joint.a)].place, joint.first.direction);
        };
        link.axes = Dot(axisOf(first), axisOf(second)) < -0.5 ? -1.0 : 1.0;
        if (!c.phaseDeg) {
            const auto [a, b] = FactorsOf(c, link);
            const double value = c.kind == ConstraintKind::Gear ? TurnOf(second, parts_) : SlideOf(second, parts_);
            c.phaseDeg = (a * link.first.sign * TurnOf(first, parts_) + b * link.second.sign * value) / kRadians;
        }
        usable.push_back(i);
    }

    // From the joints that are held at a value, along the links
    std::vector<std::optional<double>> turns(constraints_.size());
    std::vector<std::optional<double>> slides(constraints_.size());
    for (std::size_t i = 0; i < constraints_.size(); ++i) {
        const auto& c = constraints_[i];
        if (IsJoint(c.kind) && c.driven) {
            turns[i] = CanTurn(c.kind) && !c.freeTurn ? std::optional(c.angleDeg * kRadians) : std::nullopt;
            slides[i] = CanSlide(c.kind) && !c.freeSlide ? std::optional(c.offset) : std::nullopt;
        }
    }
    for (bool found = true; found;) {
        found = false;
        for (const std::size_t i : usable) {
            const auto& c = constraints_[i];
            Link& link = links_[i];
            auto& first = turns[static_cast<std::size_t>(link.first.joint)];
            auto& second = (c.kind == ConstraintKind::Gear ? turns : slides)[static_cast<std::size_t>(link.second.joint)];
            if (first.has_value() == second.has_value()) {
                continue;
            }
            const auto [a, b] = FactorsOf(c, link);
            const double phase = *c.phaseDeg * kRadians;
            if (first) {
                link.secondValue = (phase - a * link.first.sign * *first) / b;
                second = *link.secondValue * link.second.sign;
            } else {
                link.firstValue = (phase - b * link.second.sign * *second) / a;
                first = *link.firstValue * link.first.sign;
            }
            found = true;
        }
    }
}

std::optional<Coupling> ConstraintSolver::CouplingOf(std::size_t index) const {
    const auto& c = constraints_[index];
    const auto& link = links_[index];
    if (!IsLink(c.kind) || !errors_[index].empty() || link.first.joint < 0 || link.second.joint < 0) {
        return std::nullopt;
    }
    const auto [a, b] = FactorsOf(c, link);
    return Coupling{static_cast<std::size_t>(link.first.joint), static_cast<std::size_t>(link.second.joint), c.kind != ConstraintKind::Gear,
                    a * link.first.sign, b * link.second.sign};
}

std::vector<ConstraintSolver::Group> ConstraintSolver::Groups() const {
    std::vector<int> root(parts_.size());
    std::iota(root.begin(), root.end(), 0);
    const auto find = [&](int part) {
        while (root[static_cast<std::size_t>(part)] != part) {
            part = root[static_cast<std::size_t>(part)];
        }
        return part;
    };
    const auto moves = [&](int part) { return !parts_[static_cast<std::size_t>(part)].fixed; };
    for (std::size_t i = 0; i < constraints_.size(); ++i) {
        if (!errors_[i].empty()) {
            continue;
        }
        int before = -1;
        for (const int part : PartsOf(constraints_[i], constraints_)) {
            if (part >= 0 && moves(part)) {
                if (before >= 0) {
                    root[static_cast<std::size_t>(find(before))] = find(part);
                }
                before = part;
            }
        }
    }
    std::vector<Group> groups(parts_.size());
    for (int p = 0; p < static_cast<int>(parts_.size()); ++p) {
        if (moves(p)) {
            groups[static_cast<std::size_t>(find(p))].parts.push_back(p);
        }
    }
    for (std::size_t i = 0; i < constraints_.size(); ++i) {
        if (!errors_[i].empty()) {
            continue;
        }
        const auto parts = PartsOf(constraints_[i], constraints_);
        const auto moving = std::find_if(parts.begin(), parts.end(), [&](int part) { return part >= 0 && moves(part); });
        if (moving != parts.end()) {
            groups[static_cast<std::size_t>(find(*moving))].constraints.push_back(i);
        }
    }
    std::erase_if(groups, [](const Group& g) { return g.parts.empty(); });
    return groups;
}

void ConstraintSolver::TurnOpposites(const Group& group) {
    const Equations equations(parts_, constraints_, links_, group.parts, group.constraints);
    const auto uses = [&](int part) {
        return std::count_if(group.constraints.begin(), group.constraints.end(), [&](std::size_t i) {
            return constraints_[i].a == part || constraints_[i].b == part;
        });
    };
    for (std::size_t i = 0; i < group.constraints.size(); ++i) {
        const auto& c = constraints_[group.constraints[i]];
        if (IsMotion(c.kind)) {
            continue;
        }
        auto& a = parts_[static_cast<std::size_t>(c.a)];
        auto& b = parts_[static_cast<std::size_t>(c.b)];
        const Datum first = ToModel(a.place, c.first);
        const Datum second = ToModel(b.place, c.second);
        // Right against the wanted way, no small turn looks better than another.
        if (equations.SenseOf(i) * Dot(Along(c, parts_), second.direction) > -0.996) {
            continue;
        }
        const bool turnFirst = b.fixed || (!a.fixed && uses(c.a) < uses(c.b));
        auto& turned = turnFirst ? a : b;
        const Datum& datum = turnFirst ? first : second;
        turned.place = Moved(turned.place, datum.point, datum.xDir * kPi, {});
    }
}

bool ConstraintSolver::Settle(const Group& group, int iterations) {
    return Equations(parts_, constraints_, links_, group.parts, group.constraints).Settle(iterations);
}

bool ConstraintSolver::Approach(const Group& group) {
    if (group.parts.size() > 1) {
        // Without a grounded part, the first one stays where it is and the others come to it. Otherwise
        // each of them would give way a little, and turn for no visible reason.
        const auto before = parts_;
        auto& first = parts_[static_cast<std::size_t>(group.parts.front())];
        const Group others{{group.parts.begin() + 1, group.parts.end()}, group.constraints};
        first.fixed = true;
        TurnOpposites(others);
        const bool holds = Settle(others, 60);
        first.fixed = false;
        if (holds) {
            return true;
        }
        parts_ = before;
    }
    TurnOpposites(group);
    return Settle(group, 60);
}

bool ConstraintSolver::Drive(std::size_t constraint, DrivenValue what, double value) {
    auto& c = constraints_[constraint];
    const auto groups = Groups();
    const auto group = std::find_if(groups.begin(), groups.end(), [&](const Group& g) {
        return std::find(g.constraints.begin(), g.constraints.end(), constraint) != g.constraints.end();
    });
    if (group == groups.end()) {
        return false;
    }
    const auto before = parts_;
    const auto constraints = constraints_;
    const auto links = links_;
    bool holds = false;
    if (c.kind == ConstraintKind::Angle) {
        holds = TurnTo(*group, constraint, value);
    } else {
        if (IsJoint(c.kind)) {
            c.freeSlide = what == DrivenValue::Angle && (!c.driven || c.freeSlide);
            c.freeTurn = what == DrivenValue::Offset && (!c.driven || c.freeTurn);
            c.driven = true;
        }
        (what == DrivenValue::Angle ? c.angleDeg : c.offset) = value;
        const auto errors = errors_; // A link that did not fit before still does not.
        links_ = std::vector<Link>(constraints_.size());
        PrepareLinks();
        for (std::size_t i = 0; i < errors.size(); ++i) {
            errors_[i] = errors_[i].empty() ? errors[i] : errors_[i];
        }
        holds = Approach(*group);
    }
    if (!holds) {
        parts_ = before;
        constraints_ = constraints;
        links_ = links;
    }
    return holds;
}

bool ConstraintSolver::TurnTo(const Group& group, std::size_t constraint, double angleDeg) {
    auto& c = constraints_[constraint];
    auto& partA = parts_[static_cast<std::size_t>(c.a)];
    auto& partB = parts_[static_cast<std::size_t>(c.b)];
    const Datum a = ToModel(partA.place, c.first);
    const Datum b = ToModel(partB.place, c.second);
    const double from = drivenAngle_.value_or(c.angleDeg);
    const auto inOneTurn = [](double angle) { return angle - 360.0 * std::floor(angle / 360.0); };
    // The angle between two directions is the same on both sides. The way there keeps to one side.
    std::vector<Vec3> axes;
    const Vec3 across = Cross(a.direction, b.direction);
    if (Length(across) > 1.0e-3) {
        axes.push_back(Unit(across) * (inOneTurn(from) > 180.0 ? -1.0 : 1.0));
    } else if (drivenAxis_) {
        axes.push_back(TurnBy(partA.place, *drivenAxis_));
    } else {
        for (const std::size_t i : group.constraints) { // Such as the hinge between the two
            const auto& other = constraints_[i];
            if (i == constraint || IsLink(other.kind) || (other.a != c.b && other.b != c.b)) {
                continue;
            }
            const Vec3 axis = TurnBy(parts_[static_cast<std::size_t>(other.a)].place, other.first.direction);
            if (std::abs(Dot(axis, b.direction)) < 1.0e-3) {
                axes.push_back(axis);
            }
        }
        axes.push_back(b.xDir);
        axes.push_back(Cross(b.direction, b.xDir));
    }
    const double inside = inOneTurn(angleDeg);
    c.angleDeg = inside > 180.0 ? 360.0 - inside : inside;
    const double turn = (angleDeg - from) * kRadians;
    const auto before = parts_;
    for (const Vec3& axis : axes) {
        parts_ = before;
        if (partB.fixed) {
            partA.place = Moved(partA.place, a.point, axis * -turn, {});
        } else {
            partB.place = Moved(partB.place, b.point, axis * turn, {});
        }
        if (Approach(group)) {
            const Plane3& place = partA.place;
            drivenAxis_ = Vec3{Dot(axis, place.xDir), Dot(axis, Cross(place.normal, place.xDir)), Dot(axis, place.normal)};
            drivenAngle_ = angleDeg;
            return true;
        }
    }
    return false;
}

bool ConstraintSolver::SolveGroup(const Group& group) {
    const auto before = parts_;
    {
        const Equations equations(parts_, constraints_, links_, group.parts, group.constraints);
        if (Largest(equations.Residuals()) < kHolds) {
            return true; // Nothing moves, not even by rounding.
        }
    }
    if (Approach(group)) {
        return true;
    }
    // The way there may lead over a hump, so try from other places nearby. They are the same each
    // time, so that a document always opens in the same way.
    std::uint32_t seed = 1;
    const auto random = [&seed]() {
        seed = seed * 1664525U + 1013904223U;
        return static_cast<double>(seed >> 8U) / static_cast<double>(1U << 23U) - 1.0;
    };
    for (const double reach : {0.2, 0.5, 1.0, 1.5, 2.0, 3.0}) {
        parts_ = before;
        for (const int p : group.parts) {
            auto& part = parts_[static_cast<std::size_t>(p)];
            const double size = Length(part.bounds.max - part.bounds.min);
            const Vec3 turn{random(), random(), random()};
            const Vec3 move{random(), random(), random()};
            part.place = Moved(part.place, CenterOf(part), turn * reach, move * (0.2 * reach * size));
        }
        if (Settle(group, 100)) {
            return true;
        }
    }
    parts_ = before;
    return false;
}

std::vector<std::size_t> ConstraintSolver::FindConflicts(const Group& fitting, std::size_t constraint) {
    constexpr int kMostTries = 12; // Each one solves the parts again.
    constexpr std::size_t kMostNamed = 3;
    std::vector<std::size_t> out;
    if (IsLink(constraints_[constraint].kind)) {
        return out;
    }
    const auto before = parts_;
    const auto isNeeded = [&](std::size_t joint) { // By a link
        return std::any_of(fitting.constraints.begin(), fitting.constraints.end(), [&](std::size_t i) {
            const auto& c = constraints_[i];
            return IsLink(c.kind) && (c.firstJoint == static_cast<int>(joint) || c.secondJoint == static_cast<int>(joint));
        });
    };
    int tries = 0;
    for (auto other = fitting.constraints.rbegin(); other != fitting.constraints.rend(); ++other) {
        if (IsLink(constraints_[*other].kind) || isNeeded(*other)) {
            continue;
        }
        if (tries++ == kMostTries || out.size() == kMostNamed) {
            break;
        }
        Group without = fitting;
        std::erase(without.constraints, *other);
        without.constraints.push_back(constraint);
        parts_ = before;
        if (Approach(without)) {
            out.push_back(*other);
        }
    }
    parts_ = before;
    std::sort(out.begin(), out.end());
    return out;
}

bool ConstraintSolver::Solve() {
    conflicts_.assign(constraints_.size(), {});
    for (std::size_t i = 0; i < constraints_.size(); ++i) {
        const auto& c = constraints_[i];
        if (errors_[i].empty() && !IsLink(c.kind) && parts_[static_cast<std::size_t>(c.a)].fixed &&
            parts_[static_cast<std::size_t>(c.b)].fixed && (c.c < 0 || parts_[static_cast<std::size_t>(c.c)].fixed) &&
            Largest(Equations(parts_, constraints_, links_, {}, {i}).Residuals()) >= kHolds) {
            errors_[i] = "Neither of these parts can move. One of them must not be grounded";
        }
    }
    for (const Group& group : Groups()) {
        if (SolveGroup(group)) {
            continue;
        }
        Group fitting{group.parts, {}};
        for (const std::size_t i : group.constraints) {
            const auto& c = constraints_[i];
            const auto works = [&](int joint) { return joint < 0 || errors_[static_cast<std::size_t>(joint)].empty(); };
            if (IsLink(c.kind) && (!works(c.firstJoint) || !works(c.secondJoint))) {
                errors_[i] = "Its joint does not work";
                continue;
            }
            fitting.constraints.push_back(i);
            if (!SolveGroup(fitting)) {
                fitting.constraints.pop_back();
                errors_[i] = group.constraints.size() == 1 ? "The parts cannot be placed like this"
                                                           : "This does not fit to the other constraints of these parts";
                conflicts_[i] = FindConflicts(fitting, i);
            }
        }
    }
    return std::all_of(errors_.begin(), errors_.end(), [](const auto& e) { return e.empty(); });
}

JointPosition ConstraintSolver::PositionOf(std::size_t constraint) const {
    const auto& c = constraints_[constraint];
    const Datum a = ToModel(parts_[static_cast<std::size_t>(c.a)].place, c.first);
    const Datum b = ToModel(parts_[static_cast<std::size_t>(c.b)].place, c.second);
    const double middle = c.turnLimits ? 0.5 * (c.turnLimits->min + c.turnLimits->max) * kRadians : 0.0;
    return {Dot(b.point - a.point, a.direction), (middle + Wrapped(TurnBetween(a, b) - middle)) / kRadians};
}

std::vector<int> ConstraintSolver::Freedom() const {
    std::vector<int> out;
    for (const auto& motions : Motions()) {
        out.push_back(motions.Count());
    }
    return out;
}

std::vector<FreeMotions> ConstraintSolver::Motions() const {
    std::vector<FreeMotions> out(parts_.size());
    auto parts = parts_;
    for (const Group& group : Groups()) {
        Equations equations(parts, constraints_, links_, group.parts, group.constraints);
        const Matrix free = NullSpace(equations.Derivatives(false), 1.0e-6);
        for (std::size_t m = 0; m < group.parts.size(); ++m) {
            // Its own six rows: what they do not reach is what the part cannot do.
            Matrix own(free.Columns(), 6);
            for (std::size_t c = 0; c < free.Columns(); ++c) {
                for (std::size_t k = 0; k < 6; ++k) {
                    own(c, k) = free(6 * m + k, c);
                }
            }
            const Matrix can = NullSpace(Transposed(NullSpace(own, 1.0e-6)), 1.0e-6);
            const auto part = static_cast<std::size_t>(group.parts[m]);
            out[part] = SplitMotions(can, parts_[part], equations.Size());
        }
    }
    return out;
}

void ConstraintSolver::Drag(int part, const Vec3& pointOnPart, const Vec3& target) {
    const auto groups = Groups();
    const auto group = std::find_if(groups.begin(), groups.end(), [&](const Group& g) {
        return std::find(g.parts.begin(), g.parts.end(), part) != g.parts.end();
    });
    if (group == groups.end()) {
        return;
    }
    auto& dragged = parts_[static_cast<std::size_t>(part)];
    if (group->constraints.empty()) {
        dragged.place.origin = dragged.place.origin + target - ToModel(dragged.place, pointOnPart);
        return;
    }
    Equations equations(parts_, constraints_, links_, group->parts, group->constraints);
    const std::size_t first = 6 * static_cast<std::size_t>(
        std::find(group->parts.begin(), group->parts.end(), part) - group->parts.begin());
    // A part that can slide to the target should not turn on the way.
    constexpr double kTurnWeight = 0.01;
    const auto weight = [](std::size_t unknown) { return unknown % 6 < 3 ? 1.0 : kTurnWeight; };

    double distance = Length(target - ToModel(dragged.place, pointOnPart));
    for (int i = 0; i < 25 && distance > 1.0e-6 * equations.Size(); ++i) {
        Matrix j = equations.Derivatives(false);
        for (std::size_t r = 0; r < j.Rows(); ++r) {
            for (std::size_t c = 0; c < j.Columns(); ++c) {
                j(r, c) *= weight(c);
            }
        }
        const Matrix free = NullSpace(j, 1.0e-6);
        const Vec3 point = ToModel(dragged.place, pointOnPart);
        const Vec3 arm = (point - CenterOf(dragged)) * (1.0 / equations.Size());
        const Vec3 way = (target - point) * (1.0 / equations.Size());
        // How the point follows each free motion
        Matrix follow(3, free.Columns());
        for (std::size_t c = 0; c < free.Columns(); ++c) {
            const Vec3 move{free(first, c), free(first + 1, c), free(first + 2, c)};
            const Vec3 turn{free(first + 3, c), free(first + 4, c), free(first + 5, c)};
            const Vec3 moved = move + Cross(turn * kTurnWeight, arm);
            follow(0, c) = moved.x;
            follow(1, c) = moved.y;
            follow(2, c) = moved.z;
        }
        Matrix normal(3, 3);
        for (std::size_t r = 0; r < 3; ++r) {
            normal(r, r) = 1.0e-10;
            for (std::size_t s = 0; s < 3; ++s) {
                for (std::size_t c = 0; c < free.Columns(); ++c) {
                    normal(r, s) += follow(r, c) * follow(s, c);
                }
            }
        }
        const auto pull = SolveSymmetric(std::move(normal), {way.x, way.y, way.z});
        if (pull.empty()) {
            return;
        }
        std::vector<double> step(equations.Unknowns(), 0.0);
        for (std::size_t c = 0; c < free.Columns(); ++c) {
            const double amount = follow(0, c) * pull[0] + follow(1, c) * pull[1] + follow(2, c) * pull[2];
            for (std::size_t u = 0; u < step.size(); ++u) {
                step[u] += free(u, c) * amount * weight(u);
            }
        }
        Equations::Shorten(step, 0.5);

        const auto before = equations.Places();
        const double start = distance;
        for (int half = 0; half < 5; ++half) {
            equations.Apply(step);
            distance = equations.Settle(30) ? Length(target - ToModel(dragged.place, pointOnPart)) : start;
            if (distance < start) {
                break;
            }
            equations.SetPlaces(before);
            distance = start;
            for (auto& value : step) {
                value *= 0.4;
            }
        }
        if (start - distance < 1.0e-5 * start) {
            return;
        }
    }
}

} // namespace spark3d::assembly
