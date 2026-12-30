#include "wall_tops.hpp"

#include "part_shape.hpp"
#include "spark3d/bim/stairs.hpp"
#include "special_shapes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>

namespace spark3d::bim {

namespace {

using Triangle = std::array<Vec3, 3>;

/// A straight line from height `a` + `b` times the way along the wall
struct Rise {
    double a = 0.0;
    double b = 0.0;
    [[nodiscard]] double At(double x) const { return a + b * x; }
};

double Turn(const Vec3& a, const Vec3& b, const Point2& p) {
    return (b.x - a.x) * (p.y - a.y) - (b.y - a.y) * (p.x - a.x);
}

/// The height of the plane of a triangle over a point, or nothing when the point is not over the triangle
std::optional<double> HeightOver(const Triangle& t, const Point2& p, bool anywhere) {
    const double area = Turn(t[0], t[1], {t[2].x, t[2].y});
    if (std::abs(area) < 1e-9) {
        return std::nullopt;
    }
    const double u = Turn(t[1], t[2], p) / area;
    const double v = Turn(t[2], t[0], p) / area;
    const double w = 1.0 - u - v;
    if (!anywhere && std::min({u, v, w}) < -1e-9) {
        return std::nullopt;
    }
    return u * t[0].z + v * t[1].z + w * t[2].z;
}

/// The edge of one wall under a roof
class Edge {
public:
    Edge(const PlanLine& line, const std::vector<Triangle>& roof, double half, double top) : line_(line), roof_(roof), half_(half), top_(top) {}

    std::vector<Point2> Run(double from, double to) const {
        std::vector<double> stops{from, to};
        for (const double side : {-half_, half_}) {
            AddCrossings(stops, side, from, to);
        }
        std::sort(stops.begin(), stops.end());
        std::vector<Point2> out;
        for (std::size_t i = 0; i + 1 < stops.size(); ++i) {
            if (stops[i + 1] - stops[i] > 1e-6) {
                AddPiece(out, stops[i], stops[i + 1]);
            }
        }
        return out;
    }

private:
    void AddCrossings(std::vector<double>& stops, double side, double from, double to) const {
        for (const auto& t : roof_) {
            for (std::size_t i = 0; i < 3; ++i) {
                const Point2 a{t[i].x, t[i].y};
                const Point2 b{t[(i + 1) % 3].x, t[(i + 1) % 3].y};
                const double before = line_.Beside(a) - side;
                const double after = line_.Beside(b) - side;
                if ((before > 0.0) == (after > 0.0)) {
                    continue;
                }
                const double x = line_.Along(a) + (line_.Along(b) - line_.Along(a)) * before / (before - after);
                if (x > from && x < to) {
                    stops.push_back(x);
                }
            }
        }
    }

    /// The lower side of the roof between two stops. Nothing where there is no roof.
    [[nodiscard]] std::optional<Rise> RiseOf(double from, double to, double side) const {
        const Point2 middle = line_.At((from + to) * 0.5, side);
        const auto over = std::find_if(roof_.begin(), roof_.end(), [&](const Triangle& t) { return HeightOver(t, middle, false).has_value(); });
        if (over == roof_.end()) {
            return std::nullopt;
        }
        const double a = *HeightOver(*over, line_.At(from, side), true);
        const double b = *HeightOver(*over, line_.At(to, side), true);
        const double slope = (b - a) / (to - from);
        return Rise{a - slope * from, slope};
    }

    void AddPiece(std::vector<Point2>& out, double from, double to) const {
        const auto right = RiseOf(from, to, -half_);
        const auto left = RiseOf(from, to, half_);
        const Rise straight{top_, 0.0};
        const Rise one = right ? *right : left ? *left : straight;
        const Rise two = left ? *left : one;
        AddPoint(out, {from, std::min(one.At(from), two.At(from))});
        if ((one.At(from) - two.At(from)) * (one.At(to) - two.At(to)) < -1e-12) {
            const double x = (two.a - one.a) / (one.b - two.b);
            AddPoint(out, {x, one.At(x)});
        }
        AddPoint(out, {to, std::min(one.At(to), two.At(to))});
    }

    /// A jump becomes a very steep piece, so that the edge stays one line.
    static void AddPoint(std::vector<Point2>& out, Point2 p) {
        if (!out.empty() && p.x - out.back().x < 1e-6) {
            if (std::abs(p.y - out.back().y) < 1e-6) {
                return;
            }
            p.x = out.back().x + 1e-3;
        }
        out.push_back(p);
    }

    const PlanLine& line_;
    const std::vector<Triangle>& roof_;
    double half_ = 0.0;
    double top_ = 0.0;
};

} // namespace

std::map<std::size_t, std::vector<Point2>> TopsUnderRoofs(const std::vector<IfcElement>& elements) {
    std::map<std::size_t, std::vector<Point2>> out;
    std::unordered_map<std::string, std::vector<Triangle>> roofs;
    for (std::size_t i = 0; i < elements.size(); ++i) {
        const IfcElement& wall = elements[i];
        const auto named = wall.type == IfcElementType::Wall && wall.form ? wall.properties.find(kTopRoof) : wall.properties.end();
        const auto line = named != wall.properties.end() ? PlanLineOf(*wall.form) : std::nullopt;
        if (!line || wall.form->footprint.empty()) {
            continue;
        }
        const auto [roof, isNew] = roofs.try_emplace(named->second);
        if (isNew) {
            const auto found = std::find_if(elements.begin(), elements.end(), [&](const IfcElement& each) { return each.globalId == named->second && each.type == IfcElementType::Roof; });
            if (found != elements.end() && found->form) {
                roof->second = UndersideOf(*found->form);
            }
        }
        if (roof->second.empty()) {
            continue;
        }
        double from = 0.0;
        double to = line->length;
        for (const auto& p : wall.form->footprint.front()) {
            from = std::min(from, line->Along({p.x, p.y}));
            to = std::max(to, line->Along({p.x, p.y}));
        }
        const double top = BottomOf(wall.type, *wall.form) + wall.form->height;
        out.emplace(i, Edge(*line, roof->second, wall.form->width * 0.5, top).Run(from, to));
    }
    return out;
}

void FollowStairs(std::vector<IfcElement>& elements) {
    std::unordered_map<std::string, const PartForm*> climbs;
    for (const auto& each : elements) {
        if ((each.type == IfcElementType::Stair || each.type == IfcElementType::Ramp) && each.form) {
            climbs.emplace(each.globalId, &*each.form);
        }
    }
    if (climbs.empty()) {
        return;
    }
    for (auto& each : elements) {
        const auto side = each.type == IfcElementType::Railing && each.form ? each.properties.find(kStairSide) : each.properties.end();
        const auto stair = side != each.properties.end() ? climbs.find(each.hostGlobalId) : climbs.end();
        if (stair == climbs.end()) {
            continue;
        }
        if (auto line = RailingLine(*stair->second, side->second == "Left", each.form->frame * 0.5); line.size() >= 2) {
            each.form->line = std::move(line);
        }
    }
}

} // namespace spark3d::bim
