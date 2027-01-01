#include "connect_parts.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <TopExp_Explorer.hxx>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

// Whether the solid reaches every face and stays clear of the obstacles.
namespace spark3d::connect::connecting {

namespace {

kernel::Triangles TrianglesOf(const TopoDS_Shape& shape) {
    const auto mesh = kernel::MeshFromShape(kernel::FromOcctShape(shape), 0.0);
    return mesh ? mesh.value : kernel::Triangles{};
}

void AddSamples(Samples& out, const kernel::Triangles& mesh) {
    if (mesh.points.empty()) {
        return;
    }
    Vec3 low = mesh.points.front(), high = low;
    for (const auto& p : mesh.points) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    out.chord = std::max(out.chord, 5.0e-4 * Length(high - low));
    const double step = 0.03 * Length(high - low);
    out.points.insert(out.points.end(), mesh.points.begin(), mesh.points.end());
    for (const auto& corners : mesh.corners) {
        const Vec3 &a = mesh.points[corners[0]], &b = mesh.points[corners[1]], &c = mesh.points[corners[2]];
        const int parts = std::min(12, static_cast<int>(std::max({Length(b - a), Length(c - b), Length(a - c)}) / step) + 1);
        for (int i = 0; i <= parts; ++i) {
            for (int j = 0; i + j <= parts; ++j) {
                if (parts > 1 && (i % parts != 0 || j % parts != 0)) {
                    out.points.push_back(a + (b - a) * (static_cast<double>(i) / parts) + (c - a) * (static_cast<double>(j) / parts));
                }
            }
        }
    }
}

/// The points on the parts of a shape, without those within the round parts that the feet start in. These
/// are cut away in any case.
/// Within a round part that a foot starts in
bool IsHidden(const Vec3& p, const std::vector<const Terminal*>& round, double spare) {
    return std::any_of(round.begin(), round.end(), [&](const Terminal* t) {
        const Vec3 from = p - t->center;
        return std::abs(Dot(from, t->xDir)) < 0.5 * t->height + spare && Length(Across(from, t->xDir)) < t->depth + spare;
    });
}

} // namespace

Samples SamplesOf(const std::vector<TopoDS_Shape>& parts, const Plan& plan) {
    Samples all;
    kernel::Triangles whole;
    for (const auto& part : parts) {
        const auto mesh = TrianglesOf(part);
        AddSamples(all, mesh);
        const auto first = static_cast<std::uint32_t>(whole.points.size());
        whole.points.insert(whole.points.end(), mesh.points.begin(), mesh.points.end());
        for (const auto& corners : mesh.corners) {
            whole.corners.push_back({corners[0] + first, corners[1] + first, corners[2] + first});
        }
    }
    Samples out;
    out.chord = all.chord;
    out.field = std::make_shared<const meshedit::DistanceField>(whole);
    for (const auto& t : plan.terminals) {
        if (t.depth > 0.0) {
            out.round.push_back(&t);
        }
    }
    for (const auto& p : all.points) {
        if (!IsHidden(p, out.round, all.chord)) {
            out.points.push_back(p);
        }
    }
    return out;
}

bool Reaches(const Samples& samples, const Solid& body, double distance) {
    const Vec3 &low = body.field->Low(), &high = body.field->High();
    const double spare = samples.chord + body.chord;
    for (const auto& p : samples.points) {
        if (p.x < low.x - distance || p.y < low.y - distance || p.z < low.z - distance || p.x > high.x + distance || p.y > high.y + distance ||
            p.z > high.z + distance) {
            continue;
        }
        if (distance > 0.0 && body.field->NearestTo(p, distance).distance < distance - spare) {
            return true;
        }
        if (body.field->NearestTo(p, 2.0 * spare).distance > spare && body.field->Winding(p) > 0.5) {
            return true;
        }
    }
    // A body can also lie within the shape, where no point of the shape is.
    for (const auto& p : body.points) {
        if (!IsHidden(p, samples.round, spare) && samples.field->NearestTo(p, 2.0 * spare + distance).distance > spare + distance && samples.field->Winding(p) > 0.5) {
            return true;
        }
    }
    return false;
}

TopoDS_Shape LargestSolid(const TopoDS_Shape& shape) {
    TopoDS_Shape largest;
    double most = 0.0;
    for (TopExp_Explorer it(shape, TopAbs_SOLID); !shape.IsNull() && it.More(); it.Next()) {
        if (const double volume = VolumeOf(it.Current()); volume > most) {
            most = volume;
            largest = it.Current();
        }
    }
    return largest;
}

} // namespace spark3d::connect::connecting
