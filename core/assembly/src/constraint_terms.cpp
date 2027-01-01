#include "constraint_terms.hpp"

#include "spark3d/assembly/outline.hpp"

#include <algorithm>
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

void AddResiduals(const PartConstraint& c, double sense, const Plane3& placeA, const Plane3& placeB, const Plane3& placeC,
                  double size, bool withLimits, std::vector<double>& out) {
    const Datum a = c.kind == ConstraintKind::Symmetry ? Mirrored(ToModel(placeA, c.first), ToModel(placeC, c.third))
                                                       : ToModel(placeA, c.first);
    const Datum b = ToModel(placeB, c.second);
    const Vec3 between = b.point - a.point;
    const auto length = [&](double value) { out.push_back(value / size); };
    const auto vector = [&](const Vec3& v, double scale) {
        out.push_back(v.x * scale);
        out.push_back(v.y * scale);
        out.push_back(v.z * scale);
    };
    const auto align = [&]() { vector(b.direction - a.direction * sense, 1.0); };
    const auto onAxis = [&]() { vector(Cross(between, a.direction), 1.0 / size); };
    // Axes and points have no side, so only the size of an offset counts between them.
    const auto apart = [&](const Vec3& way) { length(Length(way) - std::abs(c.offset)); };
    // The flat side, the other one, and the way from the flat one to the other
    const bool flatFirst = a.form == Form::Plane;
    const Datum& flat = flatFirst ? a : b;
    const Datum& other = flatFirst ? b : a;
    const double height = Dot(other.point - flat.point, flat.direction);

    switch (c.kind) {
    case ConstraintKind::Mate:
        if (a.form == Form::Plane || b.form == Form::Plane) {
            if (IsFlat(other.form)) {
                align();
                length(Dot(between, a.direction) - c.offset);
            } else {
                if (other.form == Form::Axis) {
                    out.push_back(Dot(flat.direction, other.direction));
                }
                length(height - c.offset);
            }
        } else if (a.form == Form::Point && b.form == Form::Point) {
            c.offset == 0.0 ? vector(between, 1.0 / size) : apart(between);
        } else if (a.form == Form::Point) {
            const Vec3 way = Cross(between, b.direction);
            c.offset == 0.0 ? vector(way, 1.0 / size) : apart(way);
        } else {
            if (b.form != Form::Point) {
                align();
            }
            c.offset == 0.0 ? onAxis() : apart(Cross(between, a.direction));
        }
        break;
    case ConstraintKind::Flush:
        align();
        length(Dot(between, a.direction) - c.offset);
        break;
    case ConstraintKind::Symmetry:
        if (a.form == Form::Point) {
            vector(between, 1.0 / size);
            break;
        }
        align();
        IsFlat(a.form) ? length(Dot(between, a.direction)) : onAxis();
        break;
    case ConstraintKind::Angle: {
        const double wanted = c.angleDeg * kRadians;
        if (wanted < 1.0e-6 || wanted > kPi - 1.0e-6) {
            vector(b.direction - a.direction * (wanted < 1.0 ? 1.0 : -1.0), 1.0);
        } else {
            out.push_back(std::atan2(Length(Cross(a.direction, b.direction)), Dot(a.direction, b.direction)) - wanted);
        }
        break;
    }
    case ConstraintKind::Tangent: {
        if (flat.form == Form::Plane) {
            if (other.form == Form::Axis) {
                out.push_back(Dot(flat.direction, other.direction));
            }
            length(height - (c.flipped ? -other.radius : other.radius));
            break;
        }
        const double wanted = c.flipped ? std::abs(a.radius - b.radius) : a.radius + b.radius;
        if (a.form == Form::Axis && b.form == Form::Axis) {
            align();
        }
        const bool points = a.form == Form::Point && b.form == Form::Point;
        length(Length(points ? between : Cross(between, a.form == Form::Axis ? a.direction : b.direction)) - wanted);
        break;
    }
    case ConstraintKind::Ball: vector(between, 1.0 / size); break;
    case ConstraintKind::Planar:
        align();
        length(Dot(between, a.direction) - c.offset);
        break;
    case ConstraintKind::Insert:
    case ConstraintKind::Rigid:
    case ConstraintKind::Rotational:
        align();
        vector(between - a.direction * c.offset, 1.0 / size);
        break;
    case ConstraintKind::Slider:
    case ConstraintKind::Cylindrical:
        align();
        onAxis();
        break;
    case ConstraintKind::Cam:
    case ConstraintKind::Slot: {
        const Datum frame = ToModel(placeA, c.outline->frame);
        const Vec3 y = Cross(frame.direction, frame.xDir);
        const auto flatten = [&](const Vec3& v) { return kernel::Vec2{Dot(v, frame.xDir), Dot(v, y)}; };
        const kernel::Vec2 at = flatten(b.point - frame.point);
        if (b.form == Form::Axis) {
            vector(b.direction - frame.direction * sense, 1.0);
        }
        if (c.kind == ConstraintKind::Slot) {
            const auto nearest = NearestOn(*c.outline, at);
            length(at.u - nearest.u);
            length(at.v - nearest.v);
        } else if (b.form == Form::Plane) {
            out.push_back(Dot(b.direction, frame.direction));
            const kernel::Vec2 normal = flatten(b.direction);
            double least = std::numeric_limits<double>::max();
            for (const auto& p : c.outline->points) {
                least = std::min(least, (p.u - at.u) * normal.u + (p.v - at.v) * normal.v);
            }
            length(least);
        } else {
            length(DistanceFrom(*c.outline, at) - b.radius);
        }
        return;
    }
    case ConstraintKind::Gear:
    case ConstraintKind::Rack:
    case ConstraintKind::Screw:
    case ConstraintKind::RigidGroup:
    case ConstraintKind::ContactSet: return; // See LinkResidual. Sets do not come here.
    }

    const double turn = TurnBetween(a, b);
    const double slide = Dot(between, a.direction);
    if (c.kind == ConstraintKind::Rigid || c.kind == ConstraintKind::Slider || (CanTurn(c.kind) && c.driven && !c.freeTurn)) {
        out.push_back(Wrapped(turn - c.angleDeg * kRadians));
    } else if (CanTurn(c.kind) && c.turnLimits && withLimits) {
        const Range range{c.turnLimits->min * kRadians, c.turnLimits->max * kRadians};
        const double middle = 0.5 * (range.min + range.max);
        out.push_back(Beyond(middle + Wrapped(turn - middle), range));
    }
    if (CanSlide(c.kind) && c.driven && !c.freeSlide) {
        length(slide - c.offset);
    } else if (CanSlide(c.kind) && c.slideLimits && withLimits) {
        length(Beyond(slide, *c.slideLimits));
    }
}

Vec3 Along(const PartConstraint& c, const std::vector<RigidPart>& parts) {
    const Plane3& place = parts[static_cast<std::size_t>(c.a)].place;
    if (c.kind == ConstraintKind::Symmetry) {
        return Mirrored(ToModel(place, c.first), ToModel(parts[static_cast<std::size_t>(c.c)].place, c.third)).direction;
    }
    return TurnBy(place, c.outline ? c.outline->frame.direction : c.first.direction);
}

} // namespace spark3d::assembly::solving
