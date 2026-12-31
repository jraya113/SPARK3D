#include "spark3d/trade/outline.hpp"

#include <cmath>
#include <numbers>

namespace spark3d::trade {

using kernel::SketchCurveKind;
using kernel::Vec2;

namespace {

constexpr double kSame = 1.0e-9;

} // namespace

int Outline::Point(Vec2 at) {
    sketch_.points.push_back({sketch_.nextId, at});
    return sketch_.nextId++;
}

void Outline::Line(int from, int to) {
    document::SketchCurve line;
    line.id = sketch_.nextId++;
    line.points = {from, to};
    sketch_.curves.push_back(std::move(line));
}

void Outline::Arc(int middle, int from, int to) {
    document::SketchCurve arc;
    arc.id = sketch_.nextId++;
    arc.kind = SketchCurveKind::Arc;
    arc.points = {middle, from, to};
    sketch_.curves.push_back(std::move(arc));
}

Outline& Outline::Rectangle(Vec2 middle, double width, double height, double radius) {
    const double u = 0.5 * width;
    const double v = 0.5 * height;
    if (radius <= kSame) {
        return Polygon({{middle.u - u, middle.v - v}, {middle.u + u, middle.v - v}, {middle.u + u, middle.v + v}, {middle.u - u, middle.v + v}});
    }
    const double iu = u - radius;
    const double iv = v - radius;
    // Counter-clockwise from the lower side. Each corner has the point where its arc starts, where it ends, and its middle.
    struct Corner {
        Vec2 start, end, middle;
    };
    const Corner corners[] = {{{iu, -v}, {u, -iv}, {iu, -iv}}, {{u, iv}, {iu, v}, {iu, iv}}, {{-iu, v}, {-u, iv}, {-iu, iv}}, {{-u, -iv}, {-iu, -v}, {-iu, -iv}}};
    const auto at = [&](Vec2 p) { return Point({middle.u + p.u, middle.v + p.v}); };
    int first = 0;
    int last = 0;
    for (const auto& corner : corners) {
        const int start = at(corner.start);
        const int end = at(corner.end);
        Arc(at(corner.middle), start, end);
        if (last != 0) {
            Line(last, start);
        } else {
            first = start;
        }
        last = end;
    }
    Line(last, first);
    return *this;
}

Outline& Outline::Circle(Vec2 middle, double diameter) {
    document::SketchCurve circle;
    circle.kind = SketchCurveKind::Circle;
    circle.points = {Point(middle)};
    circle.radius = 0.5 * diameter;
    circle.id = sketch_.nextId++;
    sketch_.curves.push_back(std::move(circle));
    return *this;
}

Outline& Outline::Polygon(const std::vector<Vec2>& corners) {
    std::vector<int> ids;
    for (const auto& corner : corners) {
        ids.push_back(Point(corner));
    }
    for (std::size_t i = 0; i < ids.size(); ++i) {
        Line(ids[i], ids[(i + 1) % ids.size()]);
    }
    return *this;
}

Outline& Outline::RingPiece(double inner, double outer, double fromDeg, double toDeg) {
    const auto at = [this](double radius, double degrees) {
        const double angle = degrees * std::numbers::pi / 180.0;
        return Point({radius * std::cos(angle), radius * std::sin(angle)});
    };
    const int middle = Point({});
    const int innerStart = at(inner, fromDeg);
    const int innerEnd = at(inner, toDeg);
    const int outerStart = at(outer, fromDeg);
    const int outerEnd = at(outer, toDeg);
    Arc(middle, innerStart, innerEnd);
    Arc(middle, outerStart, outerEnd);
    Line(innerStart, outerStart);
    Line(innerEnd, outerEnd);
    return *this;
}

Outline& Outline::HollowCorner(Vec2 corner, double radius) {
    const int first = Point(corner);
    const int right = Point({corner.u + radius, corner.v});
    const int up = Point({corner.u, corner.v + radius});
    Line(first, right);
    Arc(Point({corner.u + radius, corner.v + radius}), up, right);
    Line(up, first);
    return *this;
}

Outline& Outline::Dot(Vec2 at) {
    Point(at);
    return *this;
}

Outline& Outline::Closed(const std::vector<kernel::ProfileCurve>& curves) {
    std::vector<int> starts;
    for (const auto& curve : curves) {
        starts.push_back(Point(curve.points.front()));
    }
    for (std::size_t i = 0; i < curves.size(); ++i) {
        document::SketchCurve added;
        added.kind = curves[i].kind;
        added.points.push_back(starts[i]);
        for (std::size_t p = 1; p + 1 < curves[i].points.size(); ++p) {
            added.points.push_back(Point(curves[i].points[p]));
        }
        added.points.push_back(starts[(i + 1) % starts.size()]);
        added.id = sketch_.nextId++;
        sketch_.curves.push_back(std::move(added));
    }
    return *this;
}

} // namespace spark3d::trade
