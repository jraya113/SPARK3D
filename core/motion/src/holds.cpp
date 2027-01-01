#include "spark3d/motion/holds.hpp"

#include "vectors.hpp"

#include <algorithm>

namespace spark3d::motion {

namespace {

using assembly::ConstraintKind;
using assembly::Datum;
using Form = Datum::Form;
using Held = std::array<bool, 6>;

constexpr Held kAll{true, true, true, true, true, true};
constexpr Held kPoint{true, true, true, false, false, false};
constexpr Held kAxle{true, true, true, true, true, false};
constexpr Held kSleeve{true, true, false, true, true, false};
constexpr Held kOnFace{false, false, true, true, true, false};

Datum InModel(const Plane3& place, Datum d) {
    d.point = ToModel(place, d.point);
    d.direction = Unit(TurnedBy(place, d.direction));
    d.xDir = Unit(TurnedBy(place, d.xDir));
    return d;
}

bool IsFlat(const Datum& d) { return d.form == Form::Plane || d.form == Form::Circle; }

/// Two places in the model, and the bodies that they are on
struct Sides {
    Datum a;
    Datum b;
    std::size_t bodyA;
    std::size_t bodyB;

    [[nodiscard]] Sides Swapped() const { return {b, a, bodyB, bodyA}; }
};

/// The axes lie at `s.a`, and the point of the other body is `point`.
Hold Axes(const Sides& s, const Held& held, const Vec3& point) {
    Hold out;
    out.master = s.bodyA;
    out.slave = s.bodyB;
    out.point = point;
    out.slavePoint = point;
    out.z = s.a.direction;
    out.x = Unit(s.a.xDir - s.a.direction * Dot(s.a.xDir, s.a.direction));
    if (Length(s.a.xDir - s.a.direction * Dot(s.a.xDir, s.a.direction)) < 1.0e-6) {
        out.x = Square(out.z);
    }
    out.held = held;
    return out;
}

/// A line or a ball at a fixed height over a face
Hold OnFace(const Sides& s) {
    Hold out = Axes(s, {false, false, true, false, false, false}, s.b.point);
    if (IsFlat(s.b)) {
        out.held = kOnFace;
    } else if (s.b.form == Form::Axis) { // It may turn around the normal and roll around itself.
        out.x = Unit(s.b.direction - out.z * Dot(s.b.direction, out.z));
        out.held[4] = true;
    }
    return out;
}

/// Points or axes at a distance from each other, which is 0 when they lie on each other
Hold Apart(const Sides& s) {
    const bool pointA = s.a.form == Form::Point;
    const bool pointB = s.b.form == Form::Point;
    if (pointA && !pointB) {
        return Apart(s.Swapped());
    }
    const Vec3 way = s.b.point - s.a.point;
    if (pointA) {
        Hold out = Axes(s, kPoint, s.a.point);
        if (Length(way) > 1.0e-4) {
            out.way = Hold::Way::Distance;
            out.slavePoint = s.b.point;
        }
        return out;
    }
    const Vec3 onAxis = s.a.point + s.a.direction * Dot(way, s.a.direction);
    const bool touches = Length(s.b.point - onAxis) < 1.0e-4;
    Hold out = Axes(s, pointB ? Held{true, true, false, false, false, false} : kSleeve, touches ? s.b.point : onAxis);
    if (!touches) {
        out.way = Hold::Way::AroundAxis;
        out.slavePoint = s.b.point;
        out.held = pointB ? Held{} : Held{false, false, false, true, true, false};
    }
    return out;
}

Hold AtAngle(const Sides& s) {
    Hold out = Axes(s, {false, false, false, false, false, true}, s.b.point);
    const Vec3 across = Cross(s.a.direction, s.b.direction);
    if (Length(across) < 1.0e-6) {
        out.held = {false, false, false, true, true, false};
    } else if (std::abs(Dot(s.a.direction, s.b.direction)) < 1.0e-9) { // Square to each other, as a line in a face is
        out.x = s.b.direction;
        out.held = {false, false, false, false, true, false};
    } else {
        out.z = Unit(across);
        out.x = s.a.direction;
    }
    return out;
}

/// A pin in a slot. The outline is the way of the middle of the pin.
Hold InSlot(const Sides& s, const assembly::Outline& outline, const Plane3& place) {
    const Datum frame = InModel(place, outline.frame);
    const Vec3 y = Cross(frame.direction, frame.xDir);
    const auto at = [&](const kernel::Vec2& p) { return frame.point + frame.xDir * p.u + y * p.v; };
    const Vec3 first = at(outline.points.front());
    const Vec3 middle = at(outline.points[outline.points.size() / 2]);
    const Vec3 last = at(outline.points.back());
    const Vec3 way = last - first;
    const Vec3 height = frame.direction * Dot(s.b.point - first, frame.direction);
    Sides sides = s;
    sides.a.direction = frame.direction;
    sides.a.xDir = Unit(way);
    const Vec3 bend = Cross(middle - first, way);
    if (Length(bend) < 1.0e-3 * Dot(way, way)) { // Straight. X runs along the pin here, because a slide is along Z.
        sides.a.direction = Unit(way);
        sides.a.xDir = frame.direction;
        Hold out = Axes(sides, {false, true, false, false, true, true}, s.b.point);
        const double now = Dot(s.b.point - first, sides.a.direction);
        out.slide = assembly::Range{-now, Length(way) - now};
        return out;
    }
    // On an arc: the pin stays at its distance from the middle of the arc.
    const Vec3 u = middle - first;
    const double area = 2.0 * Dot(bend, bend);
    const Vec3 center = first + Cross(bend, u) * (Dot(way, way) / area) + Cross(way, bend) * (Dot(u, u) / area);
    Hold out = Axes(sides, {false, false, false, true, true, false}, center + height);
    out.way = Hold::Way::AroundAxis;
    out.slavePoint = s.b.point;
    return out;
}

std::optional<assembly::Range> FromNow(const std::optional<assembly::Range>& range, double now) {
    return range ? std::optional(assembly::Range{range->min - now, range->max - now}) : std::nullopt;
}

} // namespace

std::optional<Hold> HoldOf(const assembly::PartConstraint& c, const std::vector<Body>& bodies, const assembly::JointPosition& position) {
    if (assembly::IsLink(c.kind) || assembly::IsSet(c.kind) || c.kind == ConstraintKind::Symmetry || c.kind == ConstraintKind::Cam) {
        return std::nullopt;
    }
    const auto bodyA = static_cast<std::size_t>(c.a);
    const auto bodyB = static_cast<std::size_t>(c.b);
    const Sides s{InModel(bodies[bodyA].place, c.first), InModel(bodies[bodyB].place, c.second), bodyA, bodyB};
    switch (c.kind) {
    case ConstraintKind::Mate:
    case ConstraintKind::Tangent:
        if (s.a.form == Form::Plane) {
            return OnFace(s);
        }
        return s.b.form == Form::Plane ? OnFace(s.Swapped()) : Apart(s);
    case ConstraintKind::Flush: return OnFace(s);
    case ConstraintKind::Angle: return AtAngle(s);
    case ConstraintKind::Insert: return Axes(s, kAxle, s.b.point);
    case ConstraintKind::Rigid: return Axes(s, kAll, s.b.point);
    case ConstraintKind::Planar: return Axes(s, kOnFace, s.b.point);
    case ConstraintKind::Ball: return Axes(s, kPoint, s.b.point);
    case ConstraintKind::Slot: return c.outline && c.outline->points.size() > 1 ? std::optional(InSlot(s, *c.outline, bodies[bodyA].place)) : std::nullopt;
    default: break;
    }
    // The joints that turn or slide
    Hold out = Axes(s, c.kind == ConstraintKind::Rotational ? kAxle : c.kind == ConstraintKind::Slider ? Held{true, true, false, true, true, true} : kSleeve,
                    s.b.point);
    if (assembly::CanTurn(c.kind)) {
        out.held[5] = c.driven && !c.freeTurn;
        out.turn = FromNow(c.turnLimits, position.turnDeg);
    }
    if (assembly::CanSlide(c.kind)) {
        out.held[2] = c.driven && !c.freeSlide;
        out.slide = FromNow(c.slideLimits, position.slide);
    }
    return out;
}

int RemoveRepeats(std::vector<Hold>& holds, const std::vector<Body>& bodies) {
    std::vector<int> column(bodies.size(), -1);
    int count = 0;
    double size = 1.0;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        if (!bodies[i].fixed) {
            column[i] = count;
            count += 6;
            size = std::max(size, bodies[i].size);
        }
    }
    // Rows of speeds that must be 0, made square to all rows before them.
    std::vector<std::vector<double>> rows;
    const auto isNew = [&](std::vector<double> row) {
        const auto lengthOf = [](const std::vector<double>& v) {
            double sum = 0.0;
            for (const double each : v) {
                sum += each * each;
            }
            return std::sqrt(sum);
        };
        const double before = lengthOf(row);
        if (before < 1.0e-9) {
            return false; // Between two fixed bodies
        }
        for (int round = 0; round < 2; ++round) { // Once more, because of rounding
            for (const auto& other : rows) {
                double along = 0.0;
                for (std::size_t i = 0; i < row.size(); ++i) {
                    along += row[i] * other[i];
                }
                for (std::size_t i = 0; i < row.size(); ++i) {
                    row[i] -= along * other[i];
                }
            }
        }
        const double after = lengthOf(row);
        if (after < 1.0e-5 * before) {
            return false;
        }
        for (double& each : row) {
            each /= after;
        }
        rows.push_back(std::move(row));
        return true;
    };
    const auto put = [&](std::vector<double>& row, std::size_t body, const Vec3& slide, const Vec3& turn) {
        if (column[body] >= 0) {
            const auto at = static_cast<std::size_t>(column[body]);
            const std::array<double, 6> values{slide.x, slide.y, slide.z, turn.x, turn.y, turn.z};
            for (std::size_t i = 0; i < values.size(); ++i) {
                row[at + i] += values[i];
            }
        }
    };
    const auto slideRow = [&](const Hold& h, const Vec3& way, const Vec3& masterPoint, const Vec3& slavePoint) {
        std::vector<double> row(static_cast<std::size_t>(count));
        // The speed of a point is that of the origin of the body and what its turn adds.
        put(row, h.slave, way, Cross(slavePoint - bodies[h.slave].place.origin, way) * (1.0 / size));
        put(row, h.master, way * -1.0, Cross(masterPoint - bodies[h.master].place.origin, way) * (-1.0 / size));
        return row;
    };
    for (auto& h : holds) {
        if (h.way != Hold::Way::Axes) {
            const Vec3 way = Unit(h.slavePoint - h.point);
            static_cast<void>(isNew(slideRow(h, way, h.slavePoint, h.slavePoint)));
            if (h.way == Hold::Way::AroundAxis) {
                static_cast<void>(isNew(slideRow(h, h.z, h.slavePoint, h.slavePoint)));
            }
        }
        const std::array<Vec3, 3> axes{h.x, Cross(h.z, h.x), h.z};
        for (std::size_t i = 0; i < 6; ++i) {
            if (!h.held[i]) {
                continue;
            }
            const Vec3& axis = axes[i % 3];
            if (i < 3) {
                h.held[i] = isNew(slideRow(h, axis, h.slavePoint, h.slavePoint));
                continue;
            }
            std::vector<double> row(static_cast<std::size_t>(count));
            put(row, h.slave, {}, axis);
            put(row, h.master, {}, axis * -1.0);
            h.held[i] = isNew(std::move(row));
        }
    }
    return count - static_cast<int>(rows.size());
}

} // namespace spark3d::motion
