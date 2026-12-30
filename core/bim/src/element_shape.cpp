#include "spark3d/bim/element_shape.hpp"

#include "spark3d/bim/part_form.hpp"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>

namespace spark3d::bim {

namespace {

void AddBox(ElementMesh& mesh, const Aabb3& box) {
    const auto first = static_cast<std::uint32_t>(mesh.points.size());
    for (int corner = 0; corner < 8; ++corner) {
        mesh.points.push_back({(corner & 1) != 0 ? box.max.x : box.min.x,
                               (corner & 2) != 0 ? box.max.y : box.min.y,
                               (corner & 4) != 0 ? box.max.z : box.min.z});
    }
    static constexpr std::array<std::array<std::uint32_t, 3>, 12> kSides{{
        {0, 2, 3}, {0, 3, 1}, // Bottom
        {4, 5, 7}, {4, 7, 6}, // Top
        {0, 1, 5}, {0, 5, 4}, // Front
        {3, 2, 6}, {3, 6, 7}, // Back
        {2, 0, 4}, {2, 4, 6}, // Left
        {1, 3, 7}, {1, 7, 5}, // Right
    }};
    for (const auto& side : kSides) {
        mesh.triangles.push_back({first + side[0], first + side[1], first + side[2]});
    }
}

int StepsOf(const IfcElement& element) {
    int steps = 12;
    if (const auto found = element.properties.find("StepCount"); found != element.properties.end()) {
        try {
            steps = std::stoi(found->second);
        } catch (const std::exception&) {
            steps = 12;
        }
    }
    return std::clamp(steps, 2, 30);
}

/// Treads between two side beams, all within the bounds
ElementMesh StairShape(const Aabb3& box, int steps) {
    ElementMesh mesh;
    const double beam = std::min(0.08, box.SizeY() * 0.1);
    const double run = box.SizeX() / steps;
    const double rise = box.SizeZ() / steps;
    for (int i = 0; i < steps; ++i) {
        const bool landing = steps >= 8 && i == steps / 2;
        const double top = box.min.z + (i + 1) * rise;
        const double bottom = std::max(box.min.z, top - rise * (landing ? 2.2 : 1.6));
        const double from = box.min.x + i * run;
        AddBox(mesh, {{from, box.min.y + beam, bottom}, {from + run, box.max.y - beam, top}});
    }
    constexpr int kPieces = 6;
    for (int i = 0; i < kPieces; ++i) {
        const double from = static_cast<double>(i) / kPieces;
        const double to = static_cast<double>(i + 1) / kPieces;
        const double bottom = std::max(box.min.z, box.min.z + box.SizeZ() * from - 0.18);
        const double top = box.min.z + box.SizeZ() * to;
        const double left = box.min.x + box.SizeX() * from;
        const double right = box.min.x + box.SizeX() * to;
        AddBox(mesh, {{left, box.min.y, bottom}, {right, box.min.y + beam, top}});
        AddBox(mesh, {{left, box.max.y - beam, bottom}, {right, box.max.y, top}});
    }
    return mesh;
}

ElementMesh GableShape(const Aabb3& box) {
    const double middle = (box.min.y + box.max.y) * 0.5;
    ElementMesh mesh;
    mesh.points = {{box.min.x, box.min.y, box.min.z}, {box.max.x, box.min.y, box.min.z}, {box.max.x, box.max.y, box.min.z},
                   {box.min.x, box.max.y, box.min.z}, {box.min.x, middle, box.max.z}, {box.max.x, middle, box.max.z}};
    mesh.triangles = {{0, 1, 5}, {0, 5, 4}, {2, 3, 4}, {2, 4, 5}, {3, 0, 4}, {1, 2, 5}, {0, 3, 2}, {0, 2, 1}};
    return mesh;
}

bool IsGableRoof(const IfcElement& element) {
    const auto style = element.properties.find("RoofStyle");
    return element.type == IfcElementType::Roof && style != element.properties.end() && style->second == "Gable";
}

double VolumeOf(const ElementMesh& mesh) {
    double six = 0.0;
    for (const auto& t : mesh.triangles) {
        const Vec3& a = mesh.points[t[0]];
        const Vec3& b = mesh.points[t[1]];
        const Vec3& c = mesh.points[t[2]];
        six += a.x * (b.y * c.z - b.z * c.y) + a.y * (b.z * c.x - b.x * c.z) + a.z * (b.x * c.y - b.y * c.x);
    }
    return six / 6.0;
}

double Along(const Vec3& p, int axis) {
    return axis == 0 ? p.x : axis == 1 ? p.y : p.z;
}

/// Keeps the part of the polygon where `side` times the coordinate is at least `side` times `limit`
std::vector<Vec3> CutPolygon(const std::vector<Vec3>& polygon, int axis, double limit, double side) {
    std::vector<Vec3> kept;
    for (std::size_t i = 0; i < polygon.size(); ++i) {
        const Vec3& a = polygon[i];
        const Vec3& b = polygon[(i + 1) % polygon.size()];
        const double before = side * (Along(a, axis) - limit);
        const double after = side * (Along(b, axis) - limit);
        if (before >= 0.0) {
            kept.push_back(a);
        }
        if ((before >= 0.0) != (after >= 0.0)) {
            const double t = before / (before - after);
            kept.push_back({a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t});
        }
    }
    return kept;
}

} // namespace

void SetShape(IfcElement& element, ElementMesh mesh) {
    if (mesh.triangles.empty()) {
        return;
    }
    if (!std::all_of(mesh.points.begin(), mesh.points.end(), [](const Vec3& p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); })) {
        return;
    }
    // Only the points that the triangles use, so that a stray one does not make the bounds larger
    const Vec3& start = mesh.points[mesh.triangles.front()[0]];
    Aabb3 box{start, start};
    for (const auto& triangle : mesh.triangles) {
        for (const auto corner : triangle) {
            const Vec3& p = mesh.points[corner];
            box.min = {std::min(box.min.x, p.x), std::min(box.min.y, p.y), std::min(box.min.z, p.z)};
            box.max = {std::max(box.max.x, p.x), std::max(box.max.y, p.y), std::max(box.max.z, p.z)};
        }
    }
    const auto part = [](double value, double from, double size) { return size > 0.0 ? (value - from) / size : 0.0; };
    for (auto& p : mesh.points) {
        p = {part(p.x, box.min.x, box.SizeX()), part(p.y, box.min.y, box.SizeY()), part(p.z, box.min.z, box.SizeZ())};
    }
    if (VolumeOf(mesh) < 0.0) {
        for (auto& triangle : mesh.triangles) {
            std::swap(triangle[1], triangle[2]);
        }
    }
    element.bounds = box;
    element.shape = std::make_shared<const ElementMesh>(std::move(mesh));
}

void MirrorShape(IfcElement& element, bool frontToBack) {
    MirrorForm(element, frontToBack);
    if (!element.shape) {
        return;
    }
    ElementMesh mesh = *element.shape;
    for (auto& p : mesh.points) {
        (frontToBack ? p.y : p.x) = 1.0 - (frontToBack ? p.y : p.x);
    }
    for (auto& triangle : mesh.triangles) {
        std::swap(triangle[1], triangle[2]);
    }
    element.shape = std::make_shared<const ElementMesh>(std::move(mesh));
}

ElementMesh ShapeOf(const IfcElement& element) {
    const Aabb3& box = element.bounds;
    if (element.shape) {
        ElementMesh mesh = *element.shape;
        for (auto& p : mesh.points) {
            p = {box.min.x + p.x * box.SizeX(), box.min.y + p.y * box.SizeY(), box.min.z + p.z * box.SizeZ()};
        }
        return mesh;
    }
    if (element.type == IfcElementType::Stair) {
        return StairShape(box, StepsOf(element));
    }
    if (IsGableRoof(element)) {
        return GableShape(box);
    }
    ElementMesh mesh;
    AddBox(mesh, box);
    return mesh;
}

bool IsPlainBox(const IfcElement& element) {
    return !element.shape && element.type != IfcElementType::Stair && !IsGableRoof(element);
}

double SolidVolume(const IfcElement& element) {
    return IsPlainBox(element) ? element.bounds.Volume() : std::abs(VolumeOf(ShapeOf(element)));
}

ElementMesh BoxWithOpenings(const Aabb3& wall, const std::vector<Aabb3>& openings) {
    const bool alongX = wall.SizeX() >= wall.SizeY();
    const int length = alongX ? 0 : 1;
    const int thickness = alongX ? 1 : 0;
    // A grid through all sides of the openings, so that neighboring faces share their corners
    const auto cuts = [&](int axis) {
        const double low = Along(wall.min, axis);
        const double high = Along(wall.max, axis);
        std::vector<double> at{low, high};
        for (const auto& each : openings) {
            at.push_back(std::clamp(Along(each.min, axis), low, high));
            at.push_back(std::clamp(Along(each.max, axis), low, high));
        }
        std::sort(at.begin(), at.end());
        std::vector<double> out;
        for (const double value : at) {
            if (out.empty() || value - out.back() > 1e-6) {
                out.push_back(value);
            }
        }
        return out;
    };
    const auto us = cuts(length);
    const auto zs = cuts(2);
    const int columns = static_cast<int>(us.size()) - 1;
    const int rows = static_cast<int>(zs.size()) - 1;
    const auto isSolid = [&](int column, int row) {
        if (column < 0 || row < 0 || column >= columns || row >= rows) {
            return false;
        }
        const double u = (us[static_cast<std::size_t>(column)] + us[static_cast<std::size_t>(column) + 1]) * 0.5;
        const double z = (zs[static_cast<std::size_t>(row)] + zs[static_cast<std::size_t>(row) + 1]) * 0.5;
        return std::none_of(openings.begin(), openings.end(), [&](const Aabb3& each) {
            return u > Along(each.min, length) && u < Along(each.max, length) && z > each.min.z && z < each.max.z &&
                   Along(each.min, thickness) < Along(wall.max, thickness) && Along(each.max, thickness) > Along(wall.min, thickness);
        });
    };
    ElementMesh mesh;
    // Corners as seen from outside of a wall along X. Along Y the axes trade places, which turns every face around.
    const auto addFace = [&](std::array<Vec3, 4> corners) {
        if (!alongX) {
            for (auto& p : corners) {
                std::swap(p.x, p.y);
            }
            std::swap(corners[1], corners[3]);
        }
        const auto first = static_cast<std::uint32_t>(mesh.points.size());
        mesh.points.insert(mesh.points.end(), corners.begin(), corners.end());
        mesh.triangles.push_back({first, first + 1, first + 2});
        mesh.triangles.push_back({first, first + 2, first + 3});
    };
    const double v0 = Along(wall.min, thickness);
    const double v1 = Along(wall.max, thickness);
    for (int column = 0; column < columns; ++column) {
        for (int row = 0; row < rows; ++row) {
            if (!isSolid(column, row)) {
                continue;
            }
            const double u0 = us[static_cast<std::size_t>(column)];
            const double u1 = us[static_cast<std::size_t>(column) + 1];
            const double z0 = zs[static_cast<std::size_t>(row)];
            const double z1 = zs[static_cast<std::size_t>(row) + 1];
            addFace({{{u0, v0, z0}, {u1, v0, z0}, {u1, v0, z1}, {u0, v0, z1}}});
            addFace({{{u1, v1, z0}, {u0, v1, z0}, {u0, v1, z1}, {u1, v1, z1}}});
            if (!isSolid(column - 1, row)) {
                addFace({{{u0, v1, z0}, {u0, v0, z0}, {u0, v0, z1}, {u0, v1, z1}}});
            }
            if (!isSolid(column + 1, row)) {
                addFace({{{u1, v0, z0}, {u1, v1, z0}, {u1, v1, z1}, {u1, v0, z1}}});
            }
            if (!isSolid(column, row - 1)) {
                addFace({{{u0, v0, z0}, {u0, v1, z0}, {u1, v1, z0}, {u1, v0, z0}}});
            }
            if (!isSolid(column, row + 1)) {
                addFace({{{u0, v0, z1}, {u1, v0, z1}, {u1, v1, z1}, {u0, v1, z1}}});
            }
        }
    }
    return mesh;
}

ElementMesh ClipShape(const ElementMesh& mesh, const Aabb3& box) {
    ElementMesh out;
    for (const auto& triangle : mesh.triangles) {
        std::vector<Vec3> polygon{mesh.points[triangle[0]], mesh.points[triangle[1]], mesh.points[triangle[2]]};
        for (int axis = 0; axis < 3 && !polygon.empty(); ++axis) {
            polygon = CutPolygon(polygon, axis, Along(box.min, axis), 1.0);
            polygon = CutPolygon(polygon, axis, Along(box.max, axis), -1.0);
        }
        const auto first = static_cast<std::uint32_t>(out.points.size());
        for (std::uint32_t i = 1; i + 1 < polygon.size(); ++i) {
            out.triangles.push_back({first, first + i, first + i + 1});
        }
        if (polygon.size() >= 3) {
            out.points.insert(out.points.end(), polygon.begin(), polygon.end());
        }
    }
    return out;
}

} // namespace spark3d::bim
