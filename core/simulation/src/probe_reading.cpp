#include "spark3d/simulation/probe_reading.hpp"

#include "vec.hpp"

#include <algorithm>
#include <limits>

namespace spark3d::simulation {

using kernel::Vec3;

namespace {

/// The shares of the corners a, b and c in the point of their triangle that is closest to p.
std::array<double, 3> ClosestInTriangle(const Vec3& p, const Vec3& a, const Vec3& b, const Vec3& c) {
    const Vec3 ab = Minus(b, a);
    const Vec3 ac = Minus(c, a);
    const Vec3 ap = Minus(p, a);
    const double d1 = Dot(ab, ap);
    const double d2 = Dot(ac, ap);
    if (d1 <= 0.0 && d2 <= 0.0) {
        return {1.0, 0.0, 0.0};
    }
    const Vec3 bp = Minus(p, b);
    const double d3 = Dot(ab, bp);
    const double d4 = Dot(ac, bp);
    if (d3 >= 0.0 && d4 <= d3) {
        return {0.0, 1.0, 0.0};
    }
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0) {
        const double t = d1 / (d1 - d3);
        return {1.0 - t, t, 0.0};
    }
    const Vec3 cp = Minus(p, c);
    const double d5 = Dot(ab, cp);
    const double d6 = Dot(ac, cp);
    if (d6 >= 0.0 && d5 <= d6) {
        return {0.0, 0.0, 1.0};
    }
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0) {
        const double t = d2 / (d2 - d6);
        return {1.0 - t, 0.0, t};
    }
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0.0 && d4 >= d3 && d5 >= d6) {
        const double t = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        return {0.0, 1.0 - t, t};
    }
    const double sum = va + vb + vc;
    return {va / sum, vb / sum, vc / sum};
}

} // namespace

std::optional<SurfacePlace> ClosestOnSurface(const StudyResult& result, std::string_view bodyId, const Vec3& point) {
    const auto& mesh = result.mesh;
    std::size_t begin = 0;
    std::size_t end = mesh.faces.size();
    if (!bodyId.empty() && result.parts.size() > 1) {
        const auto part = std::ranges::find(result.parts, bodyId, &MeshPart::bodyId);
        if (part == result.parts.end()) {
            return std::nullopt;
        }
        begin = part->faces.begin;
        end = std::min(end, part->faces.end);
    } else if (!bodyId.empty() && bodyId != result.study.bodyId) {
        return std::nullopt;
    }
    std::optional<SurfacePlace> best;
    double shortest = std::numeric_limits<double>::max();
    for (std::size_t f = begin; f < end; ++f) {
        for (const auto& t : mesh.faces[f].triangles) {
            // The nodes in the middle of the edges make four flat triangles of the curved one.
            for (const auto& corners : {std::array{t[0], t[3], t[5]}, std::array{t[3], t[1], t[4]}, std::array{t[5], t[4], t[2]}, std::array{t[3], t[4], t[5]}}) {
                const auto node = [&](std::size_t i) { return mesh.nodes[static_cast<std::size_t>(corners[i])]; };
                const auto weights = ClosestInTriangle(point, node(0), node(1), node(2));
                const Vec3 at = Plus(Plus(Times(node(0), weights[0]), Times(node(1), weights[1])), Times(node(2), weights[2]));
                if (const double distance = Length(Minus(at, point)); distance < shortest) {
                    shortest = distance;
                    best = SurfacePlace{corners, weights, at, distance};
                }
            }
        }
    }
    return best;
}

double ValueAt(const std::vector<double>& values, const SurfacePlace& place) {
    double sum = 0.0;
    for (std::size_t i = 0; i < 3; ++i) {
        sum += place.weights[i] * values.at(static_cast<std::size_t>(place.nodes[i]));
    }
    return sum;
}

std::optional<double> ReadProbe(const StudyResult& result, std::size_t step, Quantity quantity, const Probe& probe) {
    if (step >= result.steps.size()) {
        return std::nullopt;
    }
    const auto values = ValuesOf(result, step, quantity);
    const auto place = values.empty() ? std::nullopt : ClosestOnSurface(result, probe.bodyId, probe.at);
    return place ? std::optional(ValueAt(values, *place)) : std::nullopt;
}

} // namespace spark3d::simulation
