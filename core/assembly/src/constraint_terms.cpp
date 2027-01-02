#include "constraint_terms.hpp"

#include "spark3d/assembly/outline.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>

namespace spark3d::assembly::solving {

namespace {

bool IsFlat(Form form) { return form == Form::Plane || form == Form::Circle; }

double Beyond(double value, const Range& range) {
    return value > range.max ? value - range.max : value < range.min ? value - range.min : 0.0;
}

} // namespace

double WantedSense(const PartConstraint& c, double current) {
    const bool flat = IsFlat(c.first.form) && IsFlat(c.second.form);
    const double nearest = current >= 0.0 ? 1.0 : -1.0;
    switch (c.kind) {
    case ConstraintKind::Mate:
        if (c.first.form == Form::Point || c.second.form == Form::Point) {
            return 0.0;
        }
        if (c.first.form == Form::Plane || c.second.form == Form::Plane) {
            return flat ? -1.0 : 0.0;
        }
        return nearest;
    case ConstraintKind::Flush: return 1.0;
    case ConstraintKind::Angle: return 0.0;
    case ConstraintKind::Tangent:
        return c.first.form == Form::Axis && c.second.form == Form::Axis ? nearest : 0.0;
    case ConstraintKind::Insert:
        return !flat ? nearest : c.flipped ? 1.0 : -1.0;
    case ConstraintKind::Ball:
    case ConstraintKind::Gear:
    case ConstraintKind::Rack:
    case ConstraintKind::Screw:
    case ConstraintKind::RigidGroup:
    case ConstraintKind::ContactSet: return 0.0;
    case ConstraintKind::Cam: return c.second.form == Form::Axis ? nearest : 0.0;
    case ConstraintKind::Slot: return nearest;
    case ConstraintKind::Symmetry:
        return c.first.form == Form::Point ? 0.0 : flat ? (c.flipped ? -1.0 : 1.0) : nearest;
    case ConstraintKind::Rigid:
    case ConstraintKind::Rotational:
    case ConstraintKind::Slider:
    case ConstraintKind::Cylindrical:
    case ConstraintKind::Planar: return flat != c.flipped ? -1.0 : 1.0;
    }
    return 0.0;
}

double TurnBetween(const Datum& a, const Datum& b) {
    return std::atan2(Dot(Cross(a.xDir, b.xDir), a.direction), Dot(a.xDir, b.xDir));
}

std::string Problem(const PartConstraint& c) {
    const bool points = c.first.form == Form::Point || c.second.form == Form::Point;
    const auto isRound = [](const Datum& d) {
        return (d.form == Form::Axis || d.form == Form::Point) && d.radius > 0.0;
    };
    switch (c.kind) {
    case ConstraintKind::Mate:
    case ConstraintKind::Ball: break;
    case ConstraintKind::Flush:
        if (!IsFlat(c.first.form) || !IsFlat(c.second.form)) {
            return "Flush needs two flat faces";
        }
        break;
    case ConstraintKind::Angle:
        if (points) {
            return "An angle needs flat faces, edges or cylinders";
        }
        if (c.angleDeg < 0.0 || c.angleDeg > 180.0) {
            return "The angle must be between 0 and 180 degrees";
        }
        break;
    case ConstraintKind::Tangent:
        if ((!isRound(c.first) && !isRound(c.second)) || (!isRound(c.first) && c.first.form != Form::Plane) ||
            (!isRound(c.second) && c.second.form != Form::Plane)) {
            return "Tangent needs a cylinder or a sphere, and a second one or a flat face";
        }
        break;
    case ConstraintKind::Cam:
        if (!c.outline || (c.second.form != Form::Axis && c.second.form != Form::Point && c.second.form != Form::Plane)) {
            return "A cam follower needs a cylinder, a sphere, a flat face or a straight edge";
        }
        break;
    case ConstraintKind::Slot:
        if (!c.outline || c.second.form != Form::Axis) {
            return "The pin in a slot needs a cylinder or a straight edge";
        }
        break;
    case ConstraintKind::Symmetry:
        if (c.third.form != Form::Plane) {
            return "The middle of a symmetry has to be a plane or a flat face";
        }
        if (IsFlat(c.first.form) != IsFlat(c.second.form) ||
            (c.first.form == Form::Point) != (c.second.form == Form::Point)) {
            return "Symmetry needs two of the same: flat faces, axes or points";
        }
        break;
    default:
        if (points) {
            return "Only a ball joint can hold a sphere. Select flat faces, edges or cylinders";
        }
        break;
    }
    if ((c.slideLimits && c.slideLimits->min > c.slideLimits->max) ||
        (c.turnLimits && c.turnLimits->min > c.turnLimits->max)) {
        return "The lower limit is above the upper one";
    }
    return {};
}

std::string LinkProblem(const PartConstraint& c, const std::vector<PartConstraint>& all) {
    const auto find = [&](int joint) {
        const bool exists = joint >= 0 && static_cast<std::size_t>(joint) < all.size();
        return exists && IsJoint(all[static_cast<std::size_t>(joint)].kind) ? &all[static_cast<std::size_t>(joint)] : nullptr;
    };
    const auto* first = find(c.firstJoint);
    const auto* second = c.kind == ConstraintKind::Screw ? first : find(c.secondJoint);
    if (!first || !second) {
        return "Connect the parts with joints first. The motion links them";
    }
    if (c.kind != ConstraintKind::Screw && first == second) {
        return "Select two different joints";
    }
    if (!CanTurn(first->kind) || (c.kind == ConstraintKind::Gear && !CanTurn(second->kind))) {
        return "This motion needs a joint that turns";
    }
    if (c.kind != ConstraintKind::Gear && !CanSlide(second->kind)) {
        return c.kind == ConstraintKind::Screw ? "A screw needs a cylindrical joint, which turns and slides"
                                               : "A rack needs a joint that slides";
    }
    if (c.kind == ConstraintKind::Gear) {
        for (const double count : {c.firstCount, c.secondCount}) {
            if (count < 1.0 || count > 100000.0 || count != std::round(count)) {
                return "The numbers of teeth must be whole numbers from 1";
            }
        }
    } else if (!(c.pitch > 1.0e-6)) {
        return "The distance for one turn must be more than 0";
    }
    return {};
}

std::array<int, 4> PartsOf(const PartConstraint& c, const std::vector<PartConstraint>& all) {
    if (!IsLink(c.kind)) {
        return {c.a, c.b, c.c, -1};
    }
    const auto& first = all[static_cast<std::size_t>(c.firstJoint)];
    if (c.kind == ConstraintKind::Screw) {
        return {first.a, first.b, -1, -1};
    }
    const auto& second = all[static_cast<std::size_t>(c.secondJoint)];
    return {first.a, first.b, second.a, second.b};
}

double TurnOf(const PartConstraint& joint, const std::vector<RigidPart>& parts) {
    return TurnBetween(ToModel(parts[static_cast<std::size_t>(joint.a)].place, joint.first),
                       ToModel(parts[static_cast<std::size_t>(joint.b)].place, joint.second));
}
double SlideOf(const PartConstraint& joint, const std::vector<RigidPart>& parts) {
    const Datum a = ToModel(parts[static_cast<std::size_t>(joint.a)].place, joint.first);
    const Datum b = ToModel(parts[static_cast<std::size_t>(joint.b)].place, joint.second);
    return Dot(b.point - a.point, a.direction);
}

std::pair<double, double> FactorsOf(const PartConstraint& c, const Link& link) {
    if (c.kind == ConstraintKind::Gear) { // Gears turn against each other, a belt does not.
        return {c.firstCount, c.secondCount * link.axes * (c.flipped ? -1.0 : 1.0)};
    }
    return {1.0, 2.0 * kPi / c.pitch * (c.flipped ? 1.0 : -1.0)};
}

double LinkResidual(const PartConstraint& c, const Link& link, const std::vector<PartConstraint>& all,
                    const std::vector<RigidPart>& parts, double size) {
    const auto& firstJoint = all[static_cast<std::size_t>(link.first.joint)];
    const auto& secondJoint = all[static_cast<std::size_t>(link.second.joint)];
    const bool gear = c.kind == ConstraintKind::Gear;
    const double first = link.first.sign * TurnOf(firstJoint, parts);
    const double second = link.second.sign * (gear ? TurnOf(secondJoint, parts) : SlideOf(secondJoint, parts));
    if (link.firstValue) {
        return Wrapped(first - *link.firstValue);
    }
    if (link.secondValue) {
        return gear ? Wrapped(second - *link.secondValue) : (second - *link.secondValue) / size;
    }
    // A full turn of a joint cannot be seen, but it changes the sum by full turns too.
    const auto [a, b] = FactorsOf(c, link);
    return Wrapped(a * first + b * second - c.phaseDeg.value_or(0.0) * kRadians) /
           std::max({1.0, std::abs(a), std::abs(b) * (gear ? 1.0 : size)});
}

namespace {

/// Says how far a constraint is from being met
class ConstraintTerms {
public:
    ConstraintTerms(const PartConstraint& c, double sense, const Plane3& placeA, const Plane3& placeB, const Plane3& placeC,
                    double size, bool withLimits, std::vector<double>& out)
        : c_(c),
          sense_(sense),
          placeA_(placeA),
          placeB_(placeB),
          placeC_(placeC),
          size_(size),
          withLimits_(withLimits),
          out_(out) {}

    void Run();

private:
    void AddLength(double value);
    void AddVector(const Vec3& v, double scale);
    void AddAlignment();
    void AddOnAxis();
    /// Axes and points have no side, so only the size of an offset counts between them.
    void AddApart(const Vec3& way);
    void AddMate();
    void AddTangent();
    void AddOutline();
    void AddDriven();

    const PartConstraint& c_;
    double sense_;
    const Plane3& placeA_;
    const Plane3& placeB_;
    const Plane3& placeC_;
    double size_;
    bool withLimits_;
    std::vector<double>& out_;
    Datum a_;
    Datum b_;
    Vec3 between_;
    const Datum* flat_ = nullptr;
    const Datum* other_ = nullptr;
    double height_ = 0.0;
};

void ConstraintTerms::Run() {
    a_ = c_.kind == ConstraintKind::Symmetry ? Mirrored(ToModel(placeA_, c_.first), ToModel(placeC_, c_.third))
                                             : ToModel(placeA_, c_.first);
    b_ = ToModel(placeB_, c_.second);
    between_ = b_.point - a_.point;
    // The flat side, the other one, and the way from the flat one to the other
    const bool flatFirst = a_.form == Form::Plane;
    flat_ = &(flatFirst ? a_ : b_);
    other_ = &(flatFirst ? b_ : a_);
    height_ = Dot(other_->point - flat_->point, flat_->direction);

    switch (c_.kind) {
    case ConstraintKind::Mate:
        AddMate();
        break;
    case ConstraintKind::Flush:
        AddAlignment();
        AddLength(Dot(between_, a_.direction) - c_.offset);
        break;
    case ConstraintKind::Symmetry:
        if (a_.form == Form::Point) {
            AddVector(between_, 1.0 / size_);
            break;
        }
        AddAlignment();
        IsFlat(a_.form) ? AddLength(Dot(between_, a_.direction)) : AddOnAxis();
        break;
    case ConstraintKind::Angle: {
        const double wanted = c_.angleDeg * kRadians;
        if (wanted < 1.0e-6 || wanted > kPi - 1.0e-6) {
            AddVector(b_.direction - a_.direction * (wanted < 1.0 ? 1.0 : -1.0), 1.0);
        } else {
            out_.push_back(std::atan2(Length(Cross(a_.direction, b_.direction)), Dot(a_.direction, b_.direction)) - wanted);
        }
        break;
    }
    case ConstraintKind::Tangent: {
        AddTangent();
        break;
    }
    case ConstraintKind::Ball: AddVector(between_, 1.0 / size_); break;
    case ConstraintKind::Planar:
        AddAlignment();
        AddLength(Dot(between_, a_.direction) - c_.offset);
        break;
    case ConstraintKind::Insert:
    case ConstraintKind::Rigid:
    case ConstraintKind::Rotational:
        AddAlignment();
        AddVector(between_ - a_.direction * c_.offset, 1.0 / size_);
        break;
    case ConstraintKind::Slider:
    case ConstraintKind::Cylindrical:
        AddAlignment();
        AddOnAxis();
        break;
    case ConstraintKind::Cam:
    case ConstraintKind::Slot: {
        AddOutline();
        return;
    }
    case ConstraintKind::Gear:
    case ConstraintKind::Rack:
    case ConstraintKind::Screw:
    case ConstraintKind::RigidGroup:
    case ConstraintKind::ContactSet: return; // See LinkResidual. Sets do not come here.
    }

    AddDriven();
}

void ConstraintTerms::AddLength(double value) {
    out_.push_back(value / size_);
}

void ConstraintTerms::AddVector(const Vec3& v, double scale) {
    out_.push_back(v.x * scale);
    out_.push_back(v.y * scale);
    out_.push_back(v.z * scale);
}

void ConstraintTerms::AddAlignment() {
    AddVector(b_.direction - a_.direction * sense_, 1.0);
}

void ConstraintTerms::AddOnAxis() {
    AddVector(Cross(between_, a_.direction), 1.0 / size_);
}

void ConstraintTerms::AddApart(const Vec3& way) {
    AddLength(Length(way) - std::abs(c_.offset));
}

void ConstraintTerms::AddMate() {
    if (a_.form == Form::Plane || b_.form == Form::Plane) {
        if (IsFlat(other_->form)) {
            AddAlignment();
            AddLength(Dot(between_, a_.direction) - c_.offset);
        } else {
            if (other_->form == Form::Axis) {
                out_.push_back(Dot(flat_->direction, other_->direction));
            }
            AddLength(height_ - c_.offset);
        }
    } else if (a_.form == Form::Point && b_.form == Form::Point) {
        c_.offset == 0.0 ? AddVector(between_, 1.0 / size_) : AddApart(between_);
    } else if (a_.form == Form::Point) {
        const Vec3 way = Cross(between_, b_.direction);
        c_.offset == 0.0 ? AddVector(way, 1.0 / size_) : AddApart(way);
    } else {
        if (b_.form != Form::Point) {
            AddAlignment();
        }
        c_.offset == 0.0 ? AddOnAxis() : AddApart(Cross(between_, a_.direction));
    }
}

void ConstraintTerms::AddTangent() {
    if (flat_->form == Form::Plane) {
        if (other_->form == Form::Axis) {
            out_.push_back(Dot(flat_->direction, other_->direction));
        }
        AddLength(height_ - (c_.flipped ? -other_->radius : other_->radius));
        return;
    }
    const double wanted = c_.flipped ? std::abs(a_.radius - b_.radius) : a_.radius + b_.radius;
    if (a_.form == Form::Axis && b_.form == Form::Axis) {
        AddAlignment();
    }
    const bool points = a_.form == Form::Point && b_.form == Form::Point;
    AddLength(Length(points ? between_ : Cross(between_, a_.form == Form::Axis ? a_.direction : b_.direction)) - wanted);
}

void ConstraintTerms::AddOutline() {
    const Datum frame = ToModel(placeA_, c_.outline->frame);
    const Vec3 y = Cross(frame.direction, frame.xDir);
    const auto flatten = [&](const Vec3& v) { return kernel::Vec2{Dot(v, frame.xDir), Dot(v, y)}; };
    const kernel::Vec2 at = flatten(b_.point - frame.point);
    if (b_.form == Form::Axis) {
        AddVector(b_.direction - frame.direction * sense_, 1.0);
    }
    if (c_.kind == ConstraintKind::Slot) {
        const auto nearest = NearestOn(*c_.outline, at);
        AddLength(at.u - nearest.u);
        AddLength(at.v - nearest.v);
    } else if (b_.form == Form::Plane) {
        out_.push_back(Dot(b_.direction, frame.direction));
        const kernel::Vec2 normal = flatten(b_.direction);
        double least = std::numeric_limits<double>::max();
        for (const auto& p : c_.outline->points) {
            least = std::min(least, (p.u - at.u) * normal.u + (p.v - at.v) * normal.v);
        }
        AddLength(least);
    } else {
        AddLength(DistanceFrom(*c_.outline, at) - b_.radius);
    }
}

void ConstraintTerms::AddDriven() {
    const double turn = TurnBetween(a_, b_);
    const double slide = Dot(between_, a_.direction);
    if (c_.kind == ConstraintKind::Rigid || c_.kind == ConstraintKind::Slider || (CanTurn(c_.kind) && c_.driven && !c_.freeTurn)) {
        out_.push_back(Wrapped(turn - c_.angleDeg * kRadians));
    } else if (CanTurn(c_.kind) && c_.turnLimits && withLimits_) {
        const Range range{c_.turnLimits->min * kRadians, c_.turnLimits->max * kRadians};
        const double middle = 0.5 * (range.min + range.max);
        out_.push_back(Beyond(middle + Wrapped(turn - middle), range));
    }
    if (CanSlide(c_.kind) && c_.driven && !c_.freeSlide) {
        AddLength(slide - c_.offset);
    } else if (CanSlide(c_.kind) && c_.slideLimits && withLimits_) {
        AddLength(Beyond(slide, *c_.slideLimits));
    }
}

} // namespace

void AddResiduals(const PartConstraint& c, double sense, const Plane3& placeA, const Plane3& placeB, const Plane3& placeC,
                  double size, bool withLimits, std::vector<double>& out) {
    ConstraintTerms(c, sense, placeA, placeB, placeC, size, withLimits, out).Run();
}

Vec3 Along(const PartConstraint& c, const std::vector<RigidPart>& parts) {
    const Plane3& place = parts[static_cast<std::size_t>(c.a)].place;
    if (c.kind == ConstraintKind::Symmetry) {
        return Mirrored(ToModel(place, c.first), ToModel(parts[static_cast<std::size_t>(c.c)].place, c.third)).direction;
    }
    return TurnBy(place, c.outline ? c.outline->frame.direction : c.first.direction);
}

} // namespace spark3d::assembly::solving
