#include "spark3d/bim/steel_sections.hpp"

#include "polygon.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <utility>

namespace spark3d::bim {

namespace {

constexpr double kNear = 1e-6;

struct Box {
    double lowX = 1e300;
    double highX = -1e300;
    double lowY = 1e300;
    double highY = -1e300;

    void Add(const Vec3& p) {
        lowX = std::min(lowX, p.x);
        highX = std::max(highX, p.x);
        lowY = std::min(lowY, p.y);
        highY = std::max(highY, p.y);
    }
};

Box BoxOf(const std::vector<std::vector<Vec3>>& edges) {
    Box box;
    for (const auto& loop : edges) {
        std::for_each(loop.begin(), loop.end(), [&](const Vec3& p) { box.Add(p); });
    }
    return box;
}

Loop FlatLoop(const std::vector<Vec3>& loop) {
    Loop out;
    std::transform(loop.begin(), loop.end(), std::back_inserter(out), [](const Vec3& p) { return Point2{p.x, p.y}; });
    return out;
}

double LengthOf(const std::vector<Vec3>& loop) {
    double sum = 0.0;
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const Vec3& next = loop[(i + 1) % loop.size()];
        sum += std::hypot(next.x - loop[i].x, next.y - loop[i].y);
    }
    return sum;
}

double FilledArea(const std::vector<std::vector<Vec3>>& edges) {
    double area = 0.0;
    for (std::size_t i = 0; i < edges.size(); ++i) {
        area += std::abs(AreaOf(FlatLoop(edges[i]))) * (i == 0 ? 1.0 : -1.0);
    }
    return area;
}

/// Estimates of the usual kinds: a tube, a solid bar, or thin walls such as those of an I
double TorsionOf(const std::vector<std::vector<Vec3>>& edges, double area, double polar) {
    const double around = LengthOf(edges.front());
    if (edges.size() == 2) {
        const double whole = std::abs(AreaOf(FlatLoop(edges.front())));
        const double middle = whole - area * 0.5;
        const double way = (around + LengthOf(edges.back())) * 0.5;
        return 4.0 * middle * middle * area / (way * way);
    }
    const double roundness = 4.0 * std::numbers::pi * area / (around * around);
    if (edges.size() == 1 && roundness > 0.4) {
        return std::pow(area, 4) / (40.0 * polar);
    }
    double all = 0.0;
    for (const auto& loop : edges) {
        all += LengthOf(loop);
    }
    const double thickness = 2.0 * area / all;
    return area * thickness * thickness / 3.0;
}

} // namespace

std::string ProblemOf(const SteelSection& section) {
    std::size_t points = 0;
    for (const auto& loop : section.edges) {
        points += loop.size();
        if (loop.size() < 3 || std::abs(AreaOf(FlatLoop(loop))) < 1e-8) {
            return "The section has an edge without an area.";
        }
    }
    const auto size = SizeOf(section);
    if (section.edges.empty() || points > 1000 || !(FilledArea(section.edges) > 1e-8) || !(size[0] < 10.0 && size[1] < 10.0)) {
        return "The section has no usable edges.";
    }
    return {};
}

std::array<double, 2> SizeOf(const SteelSection& section) {
    if (section.edges.empty()) {
        return {0.0, 0.0};
    }
    const Box box = BoxOf(section.edges);
    return {box.highX - box.lowX, box.highY - box.lowY};
}

double SectionValues::Least() const {
    const double middle = (iy + iz) * 0.5;
    return middle - std::hypot((iy - iz) * 0.5, iyz);
}

SectionValues ValuesOf(const std::vector<std::vector<Vec3>>& edges) {
    SectionValues out;
    double sy = 0.0;
    double sz = 0.0;
    for (std::size_t k = 0; k < edges.size(); ++k) {
        const auto& loop = edges[k];
        const double sign = (AreaOf(FlatLoop(loop)) > 0.0) == (k == 0) ? 1.0 : -1.0; // Holes take away.
        for (std::size_t i = 0; i < loop.size(); ++i) {
            const Vec3& a = loop[i];
            const Vec3& b = loop[(i + 1) % loop.size()];
            const double cross = (a.x * b.y - b.x * a.y) * sign;
            out.area += cross / 2.0;
            sy += (a.x + b.x) * cross / 6.0;
            sz += (a.y + b.y) * cross / 6.0;
            out.iy += (a.y * a.y + a.y * b.y + b.y * b.y) * cross / 12.0;
            out.iz += (a.x * a.x + a.x * b.x + b.x * b.x) * cross / 12.0;
            out.iyz += (a.x * b.y + 2.0 * a.x * a.y + 2.0 * b.x * b.y + b.x * a.y) * cross / 24.0;
        }
    }
    if (!(out.area > 0.0)) {
        return {};
    }
    out.centerY = sy / out.area;
    out.centerZ = sz / out.area;
    out.iy -= out.area * out.centerZ * out.centerZ;
    out.iz -= out.area * out.centerY * out.centerY;
    out.iyz -= out.area * out.centerY * out.centerZ;
    const Box box = BoxOf(edges);
    out.wy = out.iy / std::max(box.highY - out.centerZ, out.centerZ - box.lowY);
    out.wz = out.iz / std::max(box.highX - out.centerY, out.centerY - box.lowX);
    out.torsion = TorsionOf(edges, out.area, out.iy + out.iz);
    return out;
}

SectionValues RectangleValues(double width, double height) {
    const double w = width * 0.5;
    const double h = height * 0.5;
    return ValuesOf({{{-w, -h, 0.0}, {w, -h, 0.0}, {w, h, 0.0}, {-w, h, 0.0}}});
}

std::vector<std::vector<Vec3>> Turned(std::vector<std::vector<Vec3>> edges, double degrees) {
    const double quarters = degrees / 90.0;
    const bool isExact = std::abs(quarters - std::round(quarters)) < 1e-9;
    const double angle = degrees * std::numbers::pi / 180.0;
    const double c = isExact ? std::round(std::cos(angle)) : std::cos(angle);
    const double s = isExact ? std::round(std::sin(angle)) : std::sin(angle);
    for (auto& loop : edges) {
        for (auto& p : loop) {
            p = {c * p.x - s * p.y, s * p.x + c * p.y, p.z};
        }
    }
    return edges;
}

void SetSection(PartForm& form, const SteelSection& section, double turn, double width, double height) {
    form.section = section;
    form.turn = section.IsEmpty() ? 0.0 : std::remainder(turn, 360.0);
    std::vector<std::vector<Vec3>> edges{{{-width / 2, -height / 2, 0.0}, {width / 2, -height / 2, 0.0}, {width / 2, height / 2, 0.0}, {-width / 2, height / 2, 0.0}}};
    if (!section.IsEmpty()) {
        edges = Turned(section.edges, form.turn);
    }
    const Box box = BoxOf(edges);
    if (!form.line.empty()) {
        const double before = form.height;
        form.width = box.highX - box.lowX;
        form.height = box.highY - box.lowY;
        for (auto& p : form.line) {
            p.z += (before - form.height) * 0.5;
        }
        return;
    }
    if (form.outline.empty() || form.outline.front().empty()) {
        return;
    }
    const Box old = BoxOf(form.outline);
    const double bottom = form.outline.front().front().z;
    for (auto& loop : edges) {
        for (auto& p : loop) {
            p = {p.x + (old.lowX + old.highX - box.lowX - box.highX) * 0.5, p.y + (old.lowY + old.highY - box.lowY - box.highY) * 0.5, bottom};
        }
    }
    form.outline = std::move(edges);
}

bool HasItsSection(const PartForm& form) {
    if (!form.line.empty()) {
        const Box box = BoxOf(Turned(form.section.edges, form.turn));
        return std::abs(box.highX - box.lowX - form.width) < kNear && std::abs(box.highY - box.lowY - form.height) < kNear;
    }
    const bool isAlike = std::equal(form.outline.begin(), form.outline.end(), form.section.edges.begin(), form.section.edges.end(),
                                    [](const auto& a, const auto& b) { return a.size() == b.size() && std::abs(LengthOf(a) - LengthOf(b)) < 1e-5; });
    return isAlike && std::abs(FilledArea(form.outline) - FilledArea(form.section.edges)) < 1e-7;
}

SectionFrame FrameOf(const PartForm& form) {
    const Vec3& a = form.line.front();
    const Vec3& b = form.line.back();
    SectionFrame out;
    out.start = a;
    out.length = std::hypot(b.x - a.x, b.y - a.y, b.z - a.z);
    if (out.length < 1e-9) {
        return out;
    }
    const Vec3 way{(b.x - a.x) / out.length, (b.y - a.y) / out.length, (b.z - a.z) / out.length};
    const double flat = std::hypot(way.x, way.y);
    const Vec3 side = flat > 1e-6 ? Vec3{-way.y / flat, way.x / flat, 0.0} : Vec3{0.0, 1.0, 0.0};
    const Vec3 up{way.y * side.z - way.z * side.y, way.z * side.x - way.x * side.z, way.x * side.y - way.y * side.x};
    const double angle = form.turn * std::numbers::pi / 180.0;
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    out.along = way;
    out.side = {side.x * c + up.x * s, side.y * c + up.y * s, side.z * c + up.z * s};
    out.up = {up.x * c - side.x * s, up.y * c - side.y * s, up.z * c - side.z * s};
    // The middle of its box lies on the line, also after a turn that is no quarter.
    const Box box = form.section.IsEmpty() ? Box{0.0, 0.0, 0.0, 0.0} : BoxOf(Turned(form.section.edges, form.turn));
    const double u = (box.lowX + box.highX) * 0.5;
    const double v = (box.lowY + box.highY) * 0.5;
    out.start = {a.x - side.x * u - up.x * v, a.y - side.y * u - up.y * v, a.z - side.z * u - up.z * v};
    return out;
}

ElementMesh SectionShape(const PartForm& beam) {
    const SectionFrame at = FrameOf(beam);
    std::vector<Loop> loops;
    for (const auto& edge : beam.section.edges) {
        loops.push_back(FlatLoop(edge));
        if ((AreaOf(loops.back()) > 0.0) != (loops.size() == 1)) {
            std::reverse(loops.back().begin(), loops.back().end());
        }
    }
    ElementMesh mesh;
    for (const double end : {0.0, at.length}) {
        for (const auto& loop : loops) {
            for (const auto& p : loop) {
                mesh.points.push_back({at.start.x + at.along.x * end + at.side.x * p.x + at.up.x * p.y, at.start.y + at.along.y * end + at.side.y * p.x + at.up.y * p.y,
                                       at.start.z + at.along.z * end + at.side.z * p.x + at.up.z * p.y});
            }
        }
    }
    const auto count = static_cast<std::uint32_t>(mesh.points.size() / 2);
    for (const auto& t : TrianglesOf(loops)) {
        mesh.triangles.push_back({t[0], t[2], t[1]});
        mesh.triangles.push_back({t[0] + count, t[1] + count, t[2] + count});
    }
    std::uint32_t first = 0;
    for (const auto& loop : loops) {
        const auto size = static_cast<std::uint32_t>(loop.size());
        for (std::uint32_t i = 0; i < size; ++i) {
            const std::uint32_t a = first + i;
            const std::uint32_t b = first + (i + 1) % size;
            mesh.triangles.push_back({a, b, b + count});
            mesh.triangles.push_back({a, b + count, a + count});
        }
        first += size;
    }
    return mesh;
}

} // namespace spark3d::bim
