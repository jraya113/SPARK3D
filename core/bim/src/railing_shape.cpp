#include "part_shape.hpp"
#include "special_shapes.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::bim {

namespace {

constexpr double kGlass = 0.012; // Two panes of 6 mm

/// A line in space with the mitered corners of a rail around it
class Path {
public:
    explicit Path(const std::vector<Vec3>& points) : points_(points) {
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            const double length = std::hypot(points[i + 1].x - points[i].x, points[i + 1].y - points[i].y);
            ways_.push_back({(points[i + 1].x - points[i].x) / length, (points[i + 1].y - points[i].y) / length});
            lengths_.push_back(length);
        }
    }

    [[nodiscard]] std::size_t Pieces() const { return ways_.size(); }
    [[nodiscard]] double LengthOf(std::size_t piece) const { return lengths_[piece]; }

    /// A bar with four sides all along the line, between two heights above it
    void AddRail(ElementMesh& mesh, double width, double low, double high) const {
        const auto first = static_cast<std::uint32_t>(mesh.points.size());
        for (std::size_t i = 0; i < points_.size(); ++i) {
            const Point2& before = ways_[i == 0 ? 0 : i - 1];
            const Point2& after = ways_[std::min(i, ways_.size() - 1)];
            const double one = 1.0 + before.x * after.x + before.y * after.y;
            const Point2 left{-(before.y + after.y) / one * width * 0.5, (before.x + after.x) / one * width * 0.5};
            const Vec3& p = points_[i];
            mesh.points.insert(mesh.points.end(), {{p.x - left.x, p.y - left.y, p.z + low}, {p.x + left.x, p.y + left.y, p.z + low},
                                                   {p.x + left.x, p.y + left.y, p.z + high}, {p.x - left.x, p.y - left.y, p.z + high}});
        }
        const auto last = first + static_cast<std::uint32_t>(4 * (points_.size() - 1));
        mesh.triangles.insert(mesh.triangles.end(), {{first, first + 2, first + 1}, {first, first + 3, first + 2}, {last, last + 1, last + 2}, {last, last + 2, last + 3}});
        for (std::uint32_t at = first; at < last; at += 4) {
            for (std::uint32_t i = 0; i < 4; ++i) {
                const std::uint32_t next = (i + 1) % 4;
                mesh.triangles.push_back({at + i, at + next, at + next + 4});
                mesh.triangles.push_back({at + i, at + next + 4, at + i + 4});
            }
        }
    }

    /// An upright bar. Its ends have the slope of the line.
    void AddBar(ElementMesh& mesh, std::size_t piece, double along, double width, double low, double high) const {
        const Vec3& a = points_[piece];
        const Point2& way = ways_[piece];
        const double slope = (points_[piece + 1].z - a.z) / lengths_[piece];
        const auto first = static_cast<std::uint32_t>(mesh.points.size());
        const double half = width * 0.5;
        for (const double height : {low, high}) {
            for (const auto& [u, v] : {std::pair{-half, -half}, std::pair{half, -half}, std::pair{half, half}, std::pair{-half, half}}) {
                const double at = along + u;
                mesh.points.push_back({a.x + way.x * at - way.y * v, a.y + way.y * at + way.x * v, a.z + slope * at + height});
            }
        }
        mesh.triangles.insert(mesh.triangles.end(), {{first, first + 2, first + 1}, {first, first + 3, first + 2}, {first + 4, first + 5, first + 6}, {first + 4, first + 6, first + 7}});
        for (std::uint32_t i = 0; i < 4; ++i) {
            const std::uint32_t next = (i + 1) % 4;
            mesh.triangles.push_back({first + i, first + next, first + next + 4});
            mesh.triangles.push_back({first + i, first + next + 4, first + i + 4});
        }
    }

private:
    const std::vector<Vec3>& points_;
    std::vector<Point2> ways_;
    std::vector<double> lengths_;
};

/// How many equal parts no longer than `most` a length has
int PartsOf(double length, double most) {
    return most > 0.0 ? std::clamp(static_cast<int>(std::ceil(length / most - 1e-6)), 1, 2000) : 1;
}

void AddBox(ElementMesh& mesh, const PlanLine& line, double from, double to, double depth, double low, double high) {
    if (to - from < 1e-6 || high - low < 1e-6) {
        return;
    }
    const std::vector<std::array<double, 2>> outline{{from, -depth * 0.5}, {to, -depth * 0.5}, {to, depth * 0.5}, {from, depth * 0.5}};
    AddPushed(mesh, outline, {{0, 1, 2}, {0, 2, 3}}, {0.0, 0.0, high - low}, [&](double along, double beside) {
        const Point2 p = line.At(along, beside);
        return Vec3{p.x, p.y, low};
    });
}

/// The same without a limit
double PartsWanted(double length, double most) {
    return most > 0.0 ? std::max(1.0, std::ceil(length / most)) : 1.0;
}

} // namespace

double RailingPieces(const PartForm& form) {
    double pieces = 0.0;
    for (std::size_t i = 0; i + 1 < form.line.size(); ++i) {
        const double length = std::hypot(form.line[i + 1].x - form.line[i].x, form.line[i + 1].y - form.line[i].y);
        const double fields = PartsWanted(length, form.across);
        pieces += fields * PartsWanted(length / fields, form.up);
    }
    return pieces;
}

double GlassWallPieces(const PartForm& form) {
    const auto line = PlanLineOf(form);
    return line ? 2.0 * PartsWanted(line->length, form.across) * PartsWanted(form.height, form.up) : 0.0;
}

ElementMesh RailingShape(const PartForm& form) {
    ElementMesh mesh;
    const Path path(form.line);
    const double post = form.frame;
    const double foot = std::min(0.08, form.height * 0.2);
    const double bar = std::max(0.012, post * 0.3);
    path.AddRail(mesh, post, form.height - post, form.height);
    const bool hasBars = form.up > 0.0;
    const double lower = hasBars ? foot : (form.height - post) * 0.5;
    path.AddRail(mesh, post * 0.6, lower, lower + post * 0.6);
    for (std::size_t piece = 0; piece < path.Pieces(); ++piece) {
        const double length = path.LengthOf(piece);
        const bool isStart = piece == 0;
        const bool isEnd = piece + 1 == path.Pieces();
        const double from = isStart ? post * 0.5 : 0.0;
        const double to = length - (isEnd ? post * 0.5 : 0.0);
        const int fields = PartsOf(to - from, form.across);
        const double field = (to - from) / fields;
        for (int i = isStart ? 0 : 1; i <= fields; ++i) {
            path.AddBar(mesh, piece, from + field * i, post, 0.0, form.height - post);
        }
        const int bars = hasBars ? PartsOf(field, form.up) : 1;
        for (int i = 0; i < fields; ++i) {
            for (int j = 1; j < bars; ++j) {
                path.AddBar(mesh, piece, from + field * (i + static_cast<double>(j) / bars), bar, foot + post * 0.6, form.height - post);
            }
        }
    }
    return mesh;
}

GlassWall GlassWallOf(const PartForm& form) {
    GlassWall wall;
    const auto line = PlanLineOf(form);
    if (!line) {
        return wall;
    }
    const double frame = std::min({form.frame, line->length * 0.4, form.height * 0.4});
    const int columns = PartsOf(line->length - frame, form.across);
    const int rows = PartsOf(form.height - frame, form.up);
    const double pitch = (line->length - frame) / columns;
    const double step = (form.height - frame) / rows;
    const double bottom = form.line.front().z;
    for (int i = 0; i <= columns; ++i) {
        AddBox(wall.frames, *line, pitch * i, pitch * i + frame, form.width, bottom, bottom + form.height);
    }
    for (int i = 0; i < columns; ++i) {
        const double from = pitch * i + frame;
        const double to = pitch * (i + 1);
        for (int row = 0; row <= rows; ++row) {
            AddBox(wall.frames, *line, from, to, form.width, bottom + step * row, bottom + step * row + frame);
            if (row < rows) {
                AddBox(wall.panes, *line, from, to, std::min(kGlass, form.width), bottom + step * row + frame, bottom + step * (row + 1));
            }
        }
    }
    return wall;
}

ElementMesh CurtainWallShape(const PartForm& form) {
    GlassWall wall = GlassWallOf(form);
    ElementMesh mesh = std::move(wall.frames);
    const auto first = static_cast<std::uint32_t>(mesh.points.size());
    mesh.points.insert(mesh.points.end(), wall.panes.points.begin(), wall.panes.points.end());
    for (const auto& t : wall.panes.triangles) {
        mesh.triangles.push_back({t[0] + first, t[1] + first, t[2] + first});
    }
    return mesh;
}

} // namespace spark3d::bim
