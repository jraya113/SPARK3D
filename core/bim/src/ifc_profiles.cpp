#include "ifc_shapes.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace spark3d::bim {

namespace {

constexpr double kFullTurn = 2.0 * std::numbers::pi;
constexpr int kDeepest = 12;

double NumberAt(const std::vector<StepValue>& values, std::size_t index) {
    return index < values.size() ? values[index].number : 0.0;
}

int IdAt(const std::vector<StepValue>& values, std::size_t index) {
    return index < values.size() ? values[index].id : 0;
}

/// Points from one angle to the other, on a circle or an ellipse
std::vector<Vec3> Arc(const Frame& frame, double radiusX, double radiusY, double from, double to) {
    const int pieces = std::clamp(static_cast<int>(std::ceil(std::abs(to - from) / kFullTurn * 32.0)), 2, 64);
    std::vector<Vec3> out;
    for (int i = 0; i <= pieces; ++i) {
        const double angle = from + (to - from) * i / pieces;
        out.push_back(frame.Point({radiusX * std::cos(angle), radiusY * std::sin(angle), 0.0}));
    }
    return out;
}

/// The arc through three points that lie in one plane of constant z
std::vector<Vec3> ArcThrough(const Vec3& a, const Vec3& b, const Vec3& c) {
    const double d = 2.0 * (a.x * (b.y - c.y) + b.x * (c.y - a.y) + c.x * (a.y - b.y));
    if (std::abs(d) < 1e-12) {
        return {a, b, c};
    }
    const double aa = a.x * a.x + a.y * a.y;
    const double bb = b.x * b.x + b.y * b.y;
    const double cc = c.x * c.x + c.y * c.y;
    Frame frame;
    frame.origin = {(aa * (b.y - c.y) + bb * (c.y - a.y) + cc * (a.y - b.y)) / d,
                    (aa * (c.x - b.x) + bb * (a.x - c.x) + cc * (b.x - a.x)) / d, a.z};
    const auto angle = [&](const Vec3& p) { return std::atan2(p.y - frame.origin.y, p.x - frame.origin.x); };
    const double from = angle(a);
    double to = angle(c);
    const bool left = d > 0.0; // Counterclockwise
    while (left && to < from) {
        to += kFullTurn;
    }
    while (!left && to > from) {
        to -= kFullTurn;
    }
    const double radius = std::hypot(a.x - frame.origin.x, a.y - frame.origin.y);
    return Arc(frame, radius, radius, from, to);
}

void Append(std::vector<Vec3>& curve, const std::vector<Vec3>& more) {
    for (const auto& p : more) {
        const bool same = !curve.empty() && std::abs(curve.back().x - p.x) + std::abs(curve.back().y - p.y) +
                                                    std::abs(curve.back().z - p.z) < 1e-9;
        if (!same) {
            curve.push_back(p);
        }
    }
}

Loop Rectangle(double width, double height) {
    const double x = width * 0.5;
    const double y = height * 0.5;
    return {{-x, -y}, {x, -y}, {x, y}, {-x, y}};
}

Loop Oval(double radiusX, double radiusY) {
    Loop out;
    for (const auto& p : Arc({}, radiusX, radiusY, 0.0, kFullTurn)) {
        out.push_back({p.x, p.y});
    }
    out.pop_back(); // The last point is the first one
    return out;
}

} // namespace

std::vector<Vec3> IfcShapes::CurveOf(int id, int depth) {
    if (depth > kDeepest || --itemsLeft_ < 0) {
        return {};
    }
    const auto type = step_.TypeOf(id);
    const auto values = step_.ValuesOf(id);
    std::vector<Vec3> out;
    if (type == "IFCPOLYLINE" && !values.empty()) {
        for (const auto& point : values[0].items) {
            out.push_back(Numbers(point.id));
        }
    } else if (type == "IFCINDEXEDPOLYCURVE") {
        out = IndexedCurve(values);
    } else if (type == "IFCCOMPOSITECURVE" && !values.empty()) {
        for (const auto& segment : values[0].items) {
            const auto parts = step_.ValuesOf(segment.id); // Transition, SameSense, ParentCurve
            auto piece = CurveOf(IdAt(parts, 2), depth + 1);
            if (parts.size() > 1 && parts[1].text == "F") {
                std::reverse(piece.begin(), piece.end());
            }
            Append(out, piece);
        }
    } else if (type == "IFCTRIMMEDCURVE") {
        out = TrimmedCurve(values, depth);
    } else if (type == "IFCCIRCLE" || type == "IFCELLIPSE") {
        const double radius = NumberAt(values, 1);
        out = Arc(AxesOf(IdAt(values, 0)), radius, type == "IFCELLIPSE" ? NumberAt(values, 2) : radius, 0.0, kFullTurn);
    } else {
        LeaveOut(id);
    }
    return out;
}

std::vector<Vec3> IfcShapes::IndexedCurve(const std::vector<StepValue>& values) const {
    const auto list = step_.ValueOf(IdAt(values, 0), 0).items;
    std::vector<Vec3> points;
    for (const auto& p : list) {
        points.push_back({NumberAt(p.items, 0), NumberAt(p.items, 1), NumberAt(p.items, 2)});
    }
    if (values.size() < 2 || values[1].items.empty()) {
        return points;
    }
    std::vector<Vec3> out;
    for (const auto& segment : values[1].items) {
        std::vector<Vec3> piece;
        for (const auto& index : segment.items) {
            if (index.number >= 1.0 && index.number <= static_cast<double>(points.size())) {
                piece.push_back(points[static_cast<std::size_t>(index.number) - 1]);
            }
        }
        const bool arc = segment.text == "IFCARCINDEX" && piece.size() == 3;
        Append(out, arc ? ArcThrough(piece[0], piece[1], piece[2]) : piece);
    }
    return out;
}

std::vector<Vec3> IfcShapes::TrimmedCurve(const std::vector<StepValue>& values, int depth) {
    const int basis = IdAt(values, 0);
    const auto type = step_.TypeOf(basis);
    const auto curve = step_.ValuesOf(basis);
    const bool forward = values.size() < 4 || values[3].text != "F";
    // Each end is a point, a number along the curve, or both
    const auto pointAt = [&](std::size_t end) -> std::optional<Vec3> {
        for (const auto& value : end < values.size() ? values[end].items : std::vector<StepValue>{}) {
            if (value.kind == StepValue::Kind::Reference) {
                return Numbers(value.id);
            }
        }
        return std::nullopt;
    };
    const auto numberAt = [&](std::size_t end) {
        for (const auto& value : end < values.size() ? values[end].items : std::vector<StepValue>{}) {
            if (value.IsNumber()) {
                return value.number;
            }
        }
        return 0.0;
    };

    if (type == "IFCLINE") { // Point, IfcVector(Direction, Length)
        const Vec3 start = Numbers(IdAt(curve, 0));
        const auto vector = step_.ValuesOf(IdAt(curve, 1));
        const Vec3 direction = Numbers(IdAt(vector, 0));
        const double length = NumberAt(vector, 1);
        const auto along = [&](std::size_t end) {
            const double t = numberAt(end) * length;
            return pointAt(end).value_or(Vec3{start.x + direction.x * t, start.y + direction.y * t, start.z + direction.z * t});
        };
        return {along(1), along(2)};
    }
    if (type != "IFCCIRCLE" && type != "IFCELLIPSE") {
        return CurveOf(basis, depth + 1);
    }
    const Frame frame = AxesOf(IdAt(curve, 0));
    const double radiusX = NumberAt(curve, 1);
    const double radiusY = type == "IFCELLIPSE" ? NumberAt(curve, 2) : radiusX;
    const auto angleAt = [&](std::size_t end) {
        const auto p = pointAt(end);
        if (!p || radiusX <= 0.0 || radiusY <= 0.0) {
            return numberAt(end) * radian_;
        }
        const Vec3 v{p->x - frame.origin.x, p->y - frame.origin.y, p->z - frame.origin.z};
        const double x = v.x * frame.x.x + v.y * frame.x.y + v.z * frame.x.z;
        const double y = v.x * frame.y.x + v.y * frame.y.y + v.z * frame.y.z;
        return std::atan2(y / radiusY, x / radiusX);
    };
    const double from = std::fmod(angleAt(1), kFullTurn);
    double to = std::fmod(angleAt(2), kFullTurn);
    if (forward && to <= from) {
        to += to + kFullTurn <= from ? 2.0 * kFullTurn : kFullTurn;
    } else if (!forward && to >= from) {
        to -= to - kFullTurn >= from ? 2.0 * kFullTurn : kFullTurn;
    }
    return Arc(frame, radiusX, radiusY, from, to);
}

Loop IfcShapes::LoopOf(int curve) {
    Loop out;
    for (const auto& p : CurveOf(curve, 0)) {
        out.push_back({p.x, p.y});
    }
    if (out.size() > 1 && std::hypot(out.front().x - out.back().x, out.front().y - out.back().y) < 1e-9) {
        out.pop_back();
    }
    return out;
}

std::vector<Loop> IfcShapes::ProfileOf(int id) {
    const auto type = step_.TypeOf(id);
    const auto values = step_.ValuesOf(id);
    if (type == "IFCARBITRARYCLOSEDPROFILEDEF" || type == "IFCARBITRARYPROFILEDEFWITHVOIDS") {
        std::vector<Loop> loops{LoopOf(IdAt(values, 2))};
        if (values.size() > 3) {
            for (const auto& hole : values[3].items) {
                loops.push_back(LoopOf(hole.id));
            }
        }
        return loops;
    }

    std::vector<Loop> loops;
    const double a = NumberAt(values, 3);
    const double b = NumberAt(values, 4);
    const double c = NumberAt(values, 5);
    if (type == "IFCRECTANGLEPROFILEDEF" || type == "IFCROUNDEDRECTANGLEPROFILEDEF") {
        loops = {Rectangle(a, b)};
    } else if (type == "IFCRECTANGLEHOLLOWPROFILEDEF") {
        loops = {Rectangle(a, b), Rectangle(a - 2.0 * c, b - 2.0 * c)};
    } else if (type == "IFCCIRCLEPROFILEDEF") {
        loops = {Oval(a, a)};
    } else if (type == "IFCCIRCLEHOLLOWPROFILEDEF") {
        loops = {Oval(a, a), Oval(a - b, a - b)};
    } else if (type == "IFCELLIPSEPROFILEDEF") {
        loops = {Oval(a, b)};
    } else {
        loops = SteelProfile(type, values);
    }
    if (loops.empty()) {
        LeaveOut(id);
    }
    if (const int position = IdAt(values, 2); position != 0) {
        const Frame frame = AxesOf(position);
        for (auto& loop : loops) {
            for (auto& p : loop) {
                const Vec3 moved = frame.Point({p.x, p.y, 0.0});
                p = {moved.x, moved.y};
            }
        }
    }
    return loops;
}

/// The straight edges of a section. Its small roundings are left out.
std::vector<Loop> IfcShapes::SteelProfile(std::string_view type, const std::vector<StepValue>& values) const {
    const double first = NumberAt(values, 3);
    const double second = NumberAt(values, 4);
    const double web = NumberAt(values, 5);
    const double flange = NumberAt(values, 6);
    if (type == "IFCISHAPEPROFILEDEF") { // Width, depth, web, flange
        const double x = first * 0.5;
        const double y = second * 0.5;
        const double w = web * 0.5;
        const double f = y - flange;
        return {{{-x, -y}, {x, -y}, {x, -f}, {w, -f}, {w, f}, {x, f}, {x, y}, {-x, y}, {-x, f}, {-w, f}, {-w, -f}, {-x, -f}}};
    }
    const double y = first * 0.5; // The others start with the depth, then the width
    const double x = (second > 0.0 ? second : first) * 0.5;
    if (type == "IFCLSHAPEPROFILEDEF") {
        return {{{-x, -y}, {x, -y}, {x, -y + web}, {-x + web, -y + web}, {-x + web, y}, {-x, y}}};
    }
    if (type == "IFCUSHAPEPROFILEDEF") {
        const double f = y - flange;
        return {{{-x, -y}, {x, -y}, {x, -f}, {-x + web, -f}, {-x + web, f}, {x, f}, {x, y}, {-x, y}}};
    }
    if (type == "IFCTSHAPEPROFILEDEF") {
        const double w = web * 0.5;
        const double f = y - flange;
        return {{{-w, -y}, {w, -y}, {w, f}, {x, f}, {x, y}, {-x, y}, {-x, f}, {-w, f}}};
    }
    return {};
}

} // namespace spark3d::bim
