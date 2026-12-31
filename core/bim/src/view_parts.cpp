#include "view_parts.hpp"

#include "part_shape.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_form.hpp"
#include "special_shapes.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::bim {

namespace {

double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

/// Pieces of a door or a window, each a box along its line
class FrameMaker {
public:
    FrameMaker(const PlanLine& line, double bottom, double height) : line_(line), bottom_(bottom), height_(height) {}

    /// From `from` to `to` along the line and from `low` to `high` above the bottom
    void Add(double from, double to, double low, double high, double thickness) {
        if (to - from < 1e-6 || high - low < 1e-6) {
            return;
        }
        const double half = thickness * 0.5;
        AddPushed(mesh_, {{from, -half}, {to, -half}, {to, half}, {from, half}}, {{0, 1, 2}, {0, 2, 3}}, {0.0, 0.0, high - low}, [&](double along, double beside) {
            const Point2 at = line_.At(along, beside);
            return Vec3{at.x, at.y, bottom_ + low};
        });
    }

    /// The two upright sides and the top, and for a window the bottom
    void AddFrame(double wide, double deep, bool hasSill) {
        const double low = hasSill ? wide : 0.0;
        Add(0.0, wide, 0.0, height_, deep);
        Add(line_.length - wide, line_.length, 0.0, height_, deep);
        Add(wide, line_.length - wide, height_ - wide, height_, deep);
        if (hasSill) {
            Add(wide, line_.length - wide, 0.0, low, deep);
        }
    }

    ElementMesh Take() { return std::move(mesh_); }

private:
    PlanLine line_;
    double bottom_ = 0.0;
    double height_ = 0.0;
    ElementMesh mesh_;
};

double SideOf(const LayerLine& line, const Point2& p) {
    return line.way.x * (p.y - line.at.y) - line.way.y * (p.x - line.at.x);
}

/// The lines of a wall that go through the sheet
std::vector<LayerLine> WallLines(const PlanLine& line, double width, const std::vector<TypeLayer>& layers, const ViewTurn& turn, double plane) {
    std::vector<LayerLine> out;
    double beside = width * 0.5;
    for (std::size_t i = 0; i <= layers.size(); ++i) {
        const Point2 p = line.At(0.0, beside);
        if (!turn.IsUpright()) {
            out.push_back({p, line.way});
        } else {
            const Vec3 start = turn.At({p.x, p.y, 0.0});
            const Point2 far = line.At(1.0, beside);
            const Vec3 end = turn.At({far.x, far.y, 0.0});
            constexpr double kAlong = 0.05; // A wall that is cut almost along its length shows no layers.
            if (std::abs(end.z - start.z) < kAlong) {
                return {};
            }
            out.push_back({{start.x + (end.x - start.x) * (plane - start.z) / (end.z - start.z), 0.0}, {0.0, 1.0}});
        }
        beside -= i < layers.size() ? layers[i].thickness : 0.0;
    }
    return out;
}

void AddSides(std::vector<ViewHold>& holds, const std::string& part, const PlanLine& line, double width) {
    const double half = width * 0.5;
    const double length = line.length;
    const auto add = [&](const char* name, double a, double b, double c, double d) { holds.push_back({part, name, line.At(a, b), line.At(c, d)}); };
    add("left", 0.0, half, length, half);
    add("right", 0.0, -half, length, -half);
    add("start", 0.0, -half, 0.0, half);
    add("end", length, -half, length, half);
    add("middle", 0.0, 0.0, length, 0.0);
    add("center", length * 0.5, -half, length * 0.5, half); // Doors and windows are often placed by it.
}

void AddBox(std::vector<ViewHold>& holds, const std::string& part, const Point2& low, const Point2& high) {
    holds.push_back({part, "left", {low.x, low.y}, {low.x, high.y}});
    holds.push_back({part, "right", {high.x, low.y}, {high.x, high.y}});
    holds.push_back({part, "bottom", {low.x, low.y}, {high.x, low.y}});
    holds.push_back({part, "top", {low.x, high.y}, {high.x, high.y}});
}

} // namespace

ViewTurn::ViewTurn(const ViewOfBuilding& view) {
    using Kind = ViewOfBuilding::Kind;
    if (view.kind == Kind::Ceiling) {
        toward_ = {0.0, 0.0, -1.0};
        isMirrored_ = true;
    } else if (view.kind != Kind::Plan) {
        const auto exact = [](double value) { return std::abs(value - std::round(value)) < 1e-12 ? std::round(value) : value; };
        const double angle = view.direction * std::numbers::pi / 180.0;
        const double x = exact(std::cos(angle));
        const double y = exact(std::sin(angle));
        right_ = {y, -x, 0.0};
        up_ = {0.0, 0.0, 1.0};
        toward_ = {-x, -y, 0.0};
        isUpright_ = true;
    }
}

Vec3 ViewTurn::At(const Vec3& p) const {
    return {Dot(p, right_), Dot(p, up_), Dot(p, toward_)};
}

Point2 ViewTurn::OnSheet(const Vec3& p) const {
    return {Dot(p, right_), Dot(p, up_)};
}

ElementMesh ViewTurn::Mesh(ElementMesh mesh) const {
    for (auto& p : mesh.points) {
        p = At(p);
    }
    if (isMirrored_) {
        for (auto& t : mesh.triangles) {
            std::swap(t[1], t[2]);
        }
    }
    return mesh;
}

ElementMesh DrawnShape(const IfcElement& part, bool isPlan) {
    constexpr double kWide = 0.06; // Of a frame
    const bool isDoor = part.type == IfcElementType::Door;
    const auto form = isDoor || part.type == IfcElementType::Window ? SimpleFormOf(part) : std::nullopt;
    if (!form) {
        return ShapeOf(part);
    }
    const auto line = PlanLineOf(*form);
    const double height = form->height;
    if (!line || !IsLevel(*form) || line->length < 4.0 * kWide || height < 4.0 * kWide) {
        return ShapeOf(part);
    }
    FrameMaker maker(*line, BottomOf(part.type, *form), height);
    const double deep = std::min(form->width, 0.08);
    maker.AddFrame(kWide, deep, !isDoor);
    if (isDoor) {
        if (!isPlan) {
            maker.Add(kWide, line->length - kWide, 0.0, height - kWide, 0.04);
        }
        return maker.Take();
    }
    // A wide window has several panes.
    constexpr double kWidest = 1.3;
    const double inside = line->length - 2.0 * kWide;
    const int panes = std::max(1, static_cast<int>(std::ceil(inside / kWidest - 1e-9)));
    for (int i = 0; i < panes; ++i) {
        const double from = kWide + inside * i / panes + (i > 0 ? kWide * 0.5 : 0.0);
        const double to = kWide + inside * (i + 1) / panes - (i + 1 < panes ? kWide * 0.5 : 0.0);
        maker.Add(from, to, kWide, height - kWide, 0.02);
        if (i > 0) {
            maker.Add(from - kWide, from, kWide, height - kWide, deep);
        }
    }
    return maker.Take();
}

std::vector<LayerLine> LayerLinesOf(const IfcElement& part, const std::vector<TypeLayer>& layers, const ViewTurn& turn, double plane) {
    if (layers.size() < 2 || !part.form) {
        return {};
    }
    if (part.type == IfcElementType::Wall) {
        const auto line = PlanLineOf(*part.form);
        return line ? WallLines(*line, part.form->width, layers, turn, plane) : std::vector<LayerLine>{};
    }
    if (!turn.IsUpright() || !part.form->slopes.empty() || part.form->outline.empty()) {
        return {};
    }
    std::vector<LayerLine> out;
    double height = part.bounds.max.z;
    for (std::size_t i = 0; i <= layers.size(); ++i) {
        out.push_back({{0.0, height}, {1.0, 0.0}});
        height -= i < layers.size() ? layers[i].thickness : 0.0;
    }
    return out;
}

std::vector<Loop> BesideLine(const std::vector<Loop>& loops, const LayerLine& line, const Point2& inside) {
    const double sign = SideOf(line, inside) >= 0.0 ? 1.0 : -1.0;
    std::vector<Loop> out;
    for (const auto& loop : loops) {
        Loop kept;
        for (std::size_t i = 0; i < loop.size(); ++i) {
            const Point2& a = loop[i];
            const Point2& b = loop[(i + 1) % loop.size()];
            const double first = sign * SideOf(line, a);
            const double last = sign * SideOf(line, b);
            if (first >= 0.0) {
                kept.push_back(a);
            }
            if ((first >= 0.0) != (last >= 0.0)) {
                const double t = first / (first - last);
                kept.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t});
            }
        }
        if (kept.size() >= 3) {
            out.push_back(std::move(kept));
        }
    }
    return out;
}

std::vector<ViewHold> HoldsOf(const IfcElement& part, const ViewTurn& turn) {
    std::vector<ViewHold> holds;
    if (!turn.IsUpright() && part.form) {
        if (const auto line = PlanLineOf(*part.form); line && part.form->line.size() == 2) {
            AddSides(holds, part.globalId, *line, part.form->width);
            return holds;
        }
        if (!part.form->outline.empty()) {
            const auto& outer = part.form->outline.front();
            for (std::size_t i = 0; i < outer.size(); ++i) {
                holds.push_back({part.globalId, "edge " + std::to_string(i + 1), turn.OnSheet(outer[i]), turn.OnSheet(outer[(i + 1) % outer.size()])});
            }
            return holds;
        }
    }
    const ElementMesh mesh = ShapeOf(part);
    if (mesh.points.empty()) {
        return holds;
    }
    Point2 low = turn.OnSheet(mesh.points.front());
    Point2 high = low;
    for (const auto& p : mesh.points) {
        const Point2 at = turn.OnSheet(p);
        low = {std::min(low.x, at.x), std::min(low.y, at.y)};
        high = {std::max(high.x, at.x), std::max(high.y, at.y)};
    }
    AddBox(holds, part.globalId, low, high);
    return holds;
}

} // namespace spark3d::bim
