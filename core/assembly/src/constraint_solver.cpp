#include "spark3d/assembly/constraint_solver.hpp"

#include "link_motion.hpp"
#include "spark3d/assembly/outline.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numbers>
#include <numeric>
#include <utility>

namespace spark3d::assembly {

namespace {

using kernel::Plane3;
using kernel::Vec3;
using Form = Datum::Form;

constexpr double kPi = std::numbers::pi;
constexpr double kRadians = kPi / 180.0;
// Residuals have no unit: lengths are divided by the size of the parts, angles are in radians.
constexpr double kTolerance = 1.0e-9; // Good enough to stop
constexpr double kHolds = 1.0e-7;     // Good enough to call the constraint met

Vec3 operator+(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3 operator-(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3 operator*(const Vec3& v, double s) { return {v.x * s, v.y * s, v.z * s}; }
double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double Length(const Vec3& v) { return std::sqrt(Dot(v, v)); }
Vec3 Unit(const Vec3& v) {
    const double length = Length(v);
    return length > 1.0e-12 ? v * (1.0 / length) : Vec3{1.0, 0.0, 0.0};
}
Vec3 Square(const Vec3& v) { // Any direction square to v
    return Unit(Cross(v, std::abs(v.x) < 0.6 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0}));
}

Vec3 TurnBy(const Plane3& place, const Vec3& v) {
    return place.xDir * v.x + Cross(place.normal, place.xDir) * v.y + place.normal * v.z;
}
Vec3 ToModel(const Plane3& place, const Vec3& point) { return place.origin + TurnBy(place, point); }
Datum ToModel(const Plane3& place, Datum datum) {
    datum.point = ToModel(place, datum.point);
    datum.direction = TurnBy(place, datum.direction);
    datum.xDir = TurnBy(place, datum.xDir);
    return datum;
}

/// `v` turned around the direction of `turn` by its length, in radians.
Vec3 Turned(const Vec3& v, const Vec3& turn) {
    const double angle = Length(turn);
    if (angle < 1.0e-300) {
        return v;
    }
    const Vec3 axis = turn * (1.0 / angle);
    return v * std::cos(angle) + Cross(axis, v) * std::sin(angle) + axis * (Dot(axis, v) * (1.0 - std::cos(angle)));
}

/// The mirror image in a plane. A direction that points out of the material still does.
Datum Mirrored(Datum datum, const Datum& plane) {
    const Vec3& n = plane.direction;
    const auto across = [&](const Vec3& v) { return v - n * (2.0 * Dot(v, n)); };
    datum.point = plane.point + across(datum.point - plane.point);
    datum.direction = across(datum.direction);
    datum.xDir = across(datum.xDir);
    return datum;
}

/// Turns a part around a point of the model and then moves it.
Plane3 Moved(const Plane3& place, const Vec3& pivot, const Vec3& turn, const Vec3& move) {
    Plane3 out;
    out.normal = Unit(Turned(place.normal, turn));
    const Vec3 x = Turned(place.xDir, turn);
    out.xDir = Unit(x - out.normal * Dot(x, out.normal));
    out.origin = pivot + Turned(place.origin - pivot, turn) + move;
    return out;
}

Vec3 CenterOf(const RigidPart& part) {
    return ToModel(part.place, (part.bounds.min + part.bounds.max) * 0.5);
}

double Wrapped(double angle) { return std::remainder(angle, 2.0 * kPi); }

bool IsFlat(Form form) { return form == Form::Plane || form == Form::Circle; }

/// How `second` should point: 1 along `first`, -1 against it, 0 where that does not matter.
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

double Beyond(double value, const Range& range) {
    return value > range.max ? value - range.max : value < range.min ? value - range.min : 0.0;
}

/// Why the solver cannot use a constraint, or nothing.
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

/// Why a link cannot be used, or nothing.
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

/// The parts that a constraint moves, also through the joints that it links. -1 stands for none.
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

/// The factors in: factorA * (first value) + factorB * (second value) = phase, in radians.
std::pair<double, double> FactorsOf(const PartConstraint& c, const Link& link) {
    if (c.kind == ConstraintKind::Gear) { // Gears turn against each other, a belt does not.
        return {c.firstCount, c.secondCount * link.axes * (c.flipped ? -1.0 : 1.0)};
    }
    return {1.0, 2.0 * kPi / c.pitch * (c.flipped ? 1.0 : -1.0)};
}

/// How far a link is from being met.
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

/// How far a constraint is from being met, as a list of numbers that all have to be 0. The list has
/// the same length at every place.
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

/// The direction that `second` has to follow, in the model.
Vec3 Along(const PartConstraint& c, const std::vector<RigidPart>& parts) {
    const Plane3& place = parts[static_cast<std::size_t>(c.a)].place;
    if (c.kind == ConstraintKind::Symmetry) {
        return Mirrored(ToModel(place, c.first), ToModel(parts[static_cast<std::size_t>(c.c)].place, c.third)).direction;
    }
    return TurnBy(place, c.outline ? c.outline->frame.direction : c.first.direction);
}

class Matrix {
public:
    Matrix(std::size_t rows, std::size_t columns) : rows_(rows), columns_(columns), values_(rows * columns, 0.0) {}
    [[nodiscard]] std::size_t Rows() const { return rows_; }
    [[nodiscard]] std::size_t Columns() const { return columns_; }
    double& operator()(std::size_t row, std::size_t column) { return values_[row * columns_ + column]; }
    double operator()(std::size_t row, std::size_t column) const { return values_[row * columns_ + column]; }

private:
    std::size_t rows_;
    std::size_t columns_;
    std::vector<double> values_;
};

/// Solves the symmetric system a * x = b by Cholesky. Empty when `a` is not positive definite.
std::vector<double> SolveSymmetric(Matrix a, std::vector<double> b) {
    const std::size_t n = b.size();
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = 0; j <= i; ++j) {
            double sum = a(i, j);
            for (std::size_t k = 0; k < j; ++k) {
                sum -= a(i, k) * a(j, k);
            }
            if (i != j) {
                a(i, j) = sum / a(j, j);
            } else if (sum > 0.0) {
                a(i, i) = std::sqrt(sum);
            } else {
                return {};
            }
        }
    }
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t k = 0; k < i; ++k) {
            b[i] -= a(i, k) * b[k];
        }
        b[i] /= a(i, i);
    }
    for (std::size_t i = n; i-- > 0;) {
        for (std::size_t k = i + 1; k < n; ++k) {
            b[i] -= a(k, i) * b[k];
        }
        b[i] /= a(i, i);
    }
    return b;
}

/// Splits the space that the rows of `a` do and do not reach, by Householder steps that take the
/// largest remaining row first. The columns of the result are directions x with a * x = 0.
Matrix NullSpace(const Matrix& a, double tolerance) {
    const std::size_t n = a.Columns();
    std::vector<std::vector<double>> rows(a.Rows(), std::vector<double>(n));
    for (std::size_t r = 0; r < a.Rows(); ++r) {
        for (std::size_t c = 0; c < n; ++c) {
            rows[r][c] = a(r, c);
        }
    }
    std::vector<std::vector<double>> mirrors; // Unit vectors, zero before their own step
    const auto reflect = [n](const std::vector<double>& mirror, std::vector<double>& v, std::size_t from) {
        double dot = 0.0;
        for (std::size_t i = from; i < n; ++i) {
            dot += mirror[i] * v[i];
        }
        for (std::size_t i = from; i < n; ++i) {
            v[i] -= 2.0 * dot * mirror[i];
        }
    };
    for (std::size_t step = 0; step < std::min(n, rows.size()); ++step) {
        const auto tail = [&](const std::vector<double>& row) {
            return std::sqrt(std::inner_product(row.begin() + static_cast<std::ptrdiff_t>(step), row.end(),
                                                row.begin() + static_cast<std::ptrdiff_t>(step), 0.0));
        };
        std::size_t best = step;
        for (std::size_t r = step + 1; r < rows.size(); ++r) {
            best = tail(rows[r]) > tail(rows[best]) ? r : best;
        }
        const double size = tail(rows[best]);
        if (size < tolerance) {
            break;
        }
        std::swap(rows[step], rows[best]);
        std::vector<double> mirror = rows[step];
        std::fill(mirror.begin(), mirror.begin() + static_cast<std::ptrdiff_t>(step), 0.0);
        mirror[step] += mirror[step] >= 0.0 ? size : -size;
        const double scale = tail(mirror);
        for (auto& value : mirror) {
            value /= scale;
        }
        for (std::size_t r = step; r < rows.size(); ++r) {
            reflect(mirror, rows[r], step);
        }
        mirrors.push_back(std::move(mirror));
    }
    const std::size_t rank = mirrors.size();
    Matrix out(n, n - rank);
    for (std::size_t c = 0; c < n - rank; ++c) {
        std::vector<double> v(n, 0.0);
        v[rank + c] = 1.0;
        for (std::size_t m = rank; m-- > 0;) {
            reflect(mirrors[m], v, m);
        }
        for (std::size_t i = 0; i < n; ++i) {
            out(i, c) = v[i];
        }
    }
    return out;
}

double Largest(const std::vector<double>& values) {
    double largest = 0.0;
    for (const double v : values) {
        largest = std::max(largest, std::abs(v));
    }
    return largest;
}

/// The equations of some constraints for some parts. Six unknowns for each part: a move, divided by
/// the size, and a turn around the middle of the part.
class Equations {
public:
    Equations(std::vector<RigidPart>& parts, const std::vector<PartConstraint>& constraints,
              const std::vector<Link>& links, std::vector<int> moving, std::vector<std::size_t> used)
        : parts_(parts), constraints_(constraints), links_(links), moving_(std::move(moving)), used_(std::move(used)) {
        size_ = 1.0;
        for (const int p : moving_) {
            const auto& bounds = parts_[static_cast<std::size_t>(p)].bounds;
            size_ = std::max(size_, Length(bounds.max - bounds.min));
        }
        for (const std::size_t i : used_) {
            const auto& c = constraints_[i];
            if (IsLink(c.kind)) {
                sense_.push_back(0.0);
                continue;
            }
            sense_.push_back(WantedSense(c, Dot(Along(c, parts_), TurnBy(PlaceOf(c.b), c.second.direction))));
        }
    }

    [[nodiscard]] double Size() const { return size_; }
    [[nodiscard]] std::size_t Unknowns() const { return 6 * moving_.size(); }
    [[nodiscard]] double SenseOf(std::size_t i) const { return sense_[i]; }

    [[nodiscard]] std::vector<double> Residuals(bool withLimits = true) const {
        std::vector<double> out;
        for (std::size_t i = 0; i < used_.size(); ++i) {
            Add(i, withLimits, out);
        }
        return out;
    }

    [[nodiscard]] Matrix Derivatives(bool withLimits = true) {
        Matrix out(Residuals(withLimits).size(), Unknowns());
        std::size_t row = 0;
        for (std::size_t i = 0; i < used_.size(); ++i) {
            const auto touched = PartsOf(constraints_[used_[i]], constraints_);
            std::vector<double> plus;
            std::vector<double> minus;
            Add(i, withLimits, plus);
            const std::size_t count = plus.size();
            for (std::size_t m = 0; m < moving_.size(); ++m) {
                if (std::find(touched.begin(), touched.end(), moving_[m]) == touched.end()) {
                    continue;
                }
                Plane3& place = parts_[static_cast<std::size_t>(moving_[m])].place;
                const Plane3 before = place;
                for (std::size_t k = 0; k < 6; ++k) {
                    constexpr double kStep = 1.0e-5;
                    std::array<double, 6> x{};
                    x[k] = kStep;
                    place = Stepped(moving_[m], x);
                    plus.clear();
                    Add(i, withLimits, plus);
                    place = before;
                    x[k] = -kStep;
                    place = Stepped(moving_[m], x);
                    minus.clear();
                    Add(i, withLimits, minus);
                    place = before;
                    for (std::size_t r = 0; r < count; ++r) {
                        out(row + r, 6 * m + k) = (plus[r] - minus[r]) / (2.0 * kStep);
                    }
                }
            }
            row += count;
        }
        return out;
    }

    void Apply(const std::vector<double>& x) {
        for (std::size_t m = 0; m < moving_.size(); ++m) {
            std::array<double, 6> own{};
            std::copy_n(x.begin() + static_cast<std::ptrdiff_t>(6 * m), 6, own.begin());
            parts_[static_cast<std::size_t>(moving_[m])].place = Stepped(moving_[m], own);
        }
    }

    [[nodiscard]] std::vector<Plane3> Places() const {
        std::vector<Plane3> out;
        for (const int p : moving_) {
            out.push_back(PlaceOf(p));
        }
        return out;
    }
    void SetPlaces(const std::vector<Plane3>& places) {
        for (std::size_t m = 0; m < moving_.size(); ++m) {
            parts_[static_cast<std::size_t>(moving_[m])].place = places[m];
        }
    }

    /// Levenberg and Marquardt's method. Its short steps keep the parts near where they were.
    [[nodiscard]] bool Settle(int iterations) {
        PartCoincident();
        double damping = 1.0e-3;
        auto residuals = Residuals();
        const auto cost = [](const std::vector<double>& r) {
            return std::inner_product(r.begin(), r.end(), r.begin(), 0.0);
        };
        for (int i = 0; i < iterations; ++i) {
            if (Largest(residuals) < kTolerance) {
                return true;
            }
            const std::size_t n = Unknowns();
            const Matrix j = Derivatives();
            Matrix normal(n, n);
            std::vector<double> gradient(n, 0.0);
            std::vector<std::size_t> filled;
            for (std::size_t r = 0; r < j.Rows(); ++r) {
                filled.clear();
                for (std::size_t c = 0; c < n; ++c) {
                    if (j(r, c) != 0.0) {
                        filled.push_back(c);
                    }
                }
                for (const std::size_t c : filled) {
                    gradient[c] -= j(r, c) * residuals[r];
                    for (const std::size_t d : filled) {
                        normal(c, d) += j(r, c) * j(r, d);
                    }
                }
            }
            if (Largest(gradient) < 1.0e-13) {
                break;
            }
            bool better = false;
            while (!better && damping < 1.0e8) {
                Matrix damped = normal;
                for (std::size_t c = 0; c < n; ++c) {
                    // A part would rather move than turn, as a hand would put it there. The last, short steps are exact.
                    damped(c, c) += c % 6 < 3 || damping < 1.0e-6 ? damping : 100.0 * damping;
                }
                auto step = SolveSymmetric(std::move(damped), gradient);
                if (!step.empty()) {
                    Shorten(step, 0.7);
                    const auto before = Places();
                    Apply(step);
                    auto now = Residuals();
                    if (cost(now) < cost(residuals)) {
                        residuals = std::move(now);
                        better = true;
                    } else {
                        SetPlaces(before);
                    }
                }
                damping = better ? std::max(damping * 0.1, 1.0e-9) : damping * 10.0;
            }
            if (!better) {
                break;
            }
        }
        return Largest(residuals) < kHolds;
    }

    /// Keeps the turns below `most` radians, where a step still goes the right way.
    static void Shorten(std::vector<double>& x, double most) {
        double turn = 0.0;
        for (std::size_t m = 0; m < x.size(); m += 6) {
            turn = std::max(turn, Length({x[m + 3], x[m + 4], x[m + 5]}));
        }
        if (turn > most) {
            for (auto& value : x) {
                value *= most / turn;
            }
        }
    }

private:
    /// Axes or points that lie in one place and should have a distance show no way to go. This gives them one.
    void PartCoincident() {
        for (const std::size_t i : used_) {
            const auto& c = constraints_[i];
            if (c.kind != ConstraintKind::Mate || c.offset == 0.0 || c.first.form == Form::Plane || c.second.form == Form::Plane) {
                continue;
            }
            const Datum a = ToModel(PlaceOf(c.a), c.first);
            const Datum b = ToModel(PlaceOf(c.b), c.second);
            const Vec3 between = b.point - a.point;
            const Vec3 along = a.form != Form::Point ? a.direction : b.form != Form::Point ? b.direction : Vec3{};
            if (Length(between - along * Dot(between, along)) > 1.0e-6 * size_) {
                continue;
            }
            const auto part = std::find_if(moving_.begin(), moving_.end(), [&](int p) { return p == c.a || p == c.b; });
            if (part != moving_.end()) {
                const Datum& axis = a.form != Form::Point ? a : b;
                auto& origin = parts_[static_cast<std::size_t>(*part)].place.origin;
                origin = origin + (axis.xDir + Cross(axis.direction, axis.xDir)) * (1.0e-3 * size_);
            }
        }
    }
    [[nodiscard]] const Plane3& PlaceOf(int part) const { return parts_[static_cast<std::size_t>(part)].place; }
    void Add(std::size_t i, bool withLimits, std::vector<double>& out) const {
        const auto& c = constraints_[used_[i]];
        if (IsLink(c.kind)) {
            out.push_back(LinkResidual(c, links_[used_[i]], constraints_, parts_, size_));
            return;
        }
        AddResiduals(c, sense_[i], PlaceOf(c.a), PlaceOf(c.b), c.c < 0 ? Plane3{} : PlaceOf(c.c), size_, withLimits, out);
    }
    [[nodiscard]] Plane3 Stepped(int part, const std::array<double, 6>& x) const {
        return Moved(PlaceOf(part), CenterOf(parts_[static_cast<std::size_t>(part)]), {x[3], x[4], x[5]},
                     Vec3{x[0], x[1], x[2]} * size_);
    }

    std::vector<RigidPart>& parts_;
    const std::vector<PartConstraint>& constraints_;
    const std::vector<Link>& links_;
    std::vector<int> moving_;
    std::vector<std::size_t> used_;
    std::vector<double> sense_;
    double size_ = 1.0;
};

/// Rows become columns.
Matrix Transposed(const Matrix& a) {
    Matrix out(a.Columns(), a.Rows());
    for (std::size_t r = 0; r < a.Rows(); ++r) {
        for (std::size_t c = 0; c < a.Columns(); ++c) {
            out(c, r) = a(r, c);
        }
    }
    return out;
}

/// A small motion of a part: how its middle moves, and around what it turns.
struct SmallMotion {
    Vec3 move{};
    Vec3 turn{};
};
SmallMotion operator*(const SmallMotion& m, double by) { return {m.move * by, m.turn * by}; }
SmallMotion operator+(const SmallMotion& a, const SmallMotion& b) { return {a.move + b.move, a.turn + b.turn}; }

/// The same motions, but along the axes of the part where that is possible. `way` is the turn or the
/// move of a motion, whichever tells them apart.
std::vector<SmallMotion> AlongAxes(std::vector<SmallMotion> motions, const Plane3& place, Vec3 SmallMotion::*way) {
    std::vector<SmallMotion> square;
    const auto rest = [&](SmallMotion m, const std::vector<SmallMotion>& others) {
        for (const auto& other : others) {
            m = m + other * -Dot(m.*way, other.*way);
        }
        return m;
    };
    for (const auto& each : motions) {
        const auto m = rest(each, square);
        if (const double length = Length(m.*way); length > 1.0e-6) {
            square.push_back(m * (1.0 / length));
        }
    }
    std::vector<SmallMotion> out;
    while (out.size() < square.size()) {
        SmallMotion best;
        double longest = 0.0;
        for (const Vec3& axis : {place.xDir, Cross(place.normal, place.xDir), place.normal}) {
            SmallMotion onAxis;
            for (const auto& each : square) {
                onAxis = onAxis + each * Dot(axis, each.*way);
            }
            onAxis = rest(onAxis, out);
            if (const double length = Length(onAxis.*way); length > longest + 1.0e-6) {
                longest = length;
                best = onAxis * (1.0 / length);
            }
        }
        if (longest == 0.0) {
            break;
        }
        out.push_back(best);
    }
    return out;
}

/// `can` has the motions of the part as columns, square to each other.
FreeMotions SplitMotions(const Matrix& can, const RigidPart& part, double size) {
    const auto combine = [&](const Matrix& factors) {
        std::vector<SmallMotion> out(factors.Columns());
        for (std::size_t f = 0; f < factors.Columns(); ++f) {
            for (std::size_t c = 0; c < can.Columns(); ++c) {
                out[f] = out[f] + SmallMotion{{can(0, c), can(1, c), can(2, c)}, {can(3, c), can(4, c), can(5, c)}} * factors(c, f);
            }
        }
        return out;
    };
    Matrix turns(3, can.Columns());
    for (std::size_t c = 0; c < can.Columns(); ++c) {
        for (std::size_t k = 0; k < 3; ++k) {
            turns(k, c) = can(3 + k, c);
        }
    }
    const Matrix still = NullSpace(turns, 1.0e-6); // These do not turn it.
    FreeMotions out;
    for (const auto& each : AlongAxes(combine(still), part.place, &SmallMotion::move)) {
        out.slides.push_back(each.move);
    }
    for (const auto& each : AlongAxes(combine(NullSpace(Transposed(still), 1.0e-6)), part.place, &SmallMotion::turn)) {
        out.turns.push_back({each.turn, CenterOf(part) + Cross(each.turn, each.move) * size});
    }
    return out;
}

} // namespace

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
