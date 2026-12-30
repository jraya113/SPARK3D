#include "spark3d/bim_engines/profile_catalog.hpp"

#include "spark3d/generators/profiles.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <numbers>

namespace spark3d::bim_engines {

namespace {

using generators::ProfileFamily;
using kernel::ProfileCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;

constexpr double kMillimeters = 1000.0; // In a meter

double Distance(const Vec2& a, const Vec2& b) {
    return std::hypot(a.u - b.u, a.v - b.v);
}

/// The points of a curve. An arc gets one for each 22 degrees or so, a whole circle 32.
std::vector<Vec2> PointsOf(const ProfileCurve& curve) {
    if (curve.kind == SketchCurveKind::Line) {
        return curve.points;
    }
    if (curve.kind == SketchCurveKind::Circle) {
        return kernel::SampleCurve(curve, 32);
    }
    if (curve.kind != SketchCurveKind::Arc) {
        return kernel::SampleCurve(curve, 16);
    }
    const Vec2& c = curve.points[0];
    const double from = std::atan2(curve.points[1].v - c.v, curve.points[1].u - c.u);
    double way = std::atan2(curve.points[2].v - c.v, curve.points[2].u - c.u) - from;
    way += way <= 0.0 ? 2.0 * std::numbers::pi : 0.0;
    return kernel::SampleCurve(curve, std::max(2, static_cast<int>(std::ceil(way / (std::numbers::pi / 8.0) - 1e-6))));
}

/// The curves of one edge as points, each once. The curves follow each other, but some may run the other way.
std::vector<bim::Vec3> EdgeOf(const std::vector<ProfileCurve>& curves) {
    std::vector<Vec2> all;
    for (std::size_t i = 0; i < curves.size(); ++i) {
        auto points = PointsOf(curves[i]);
        if (i == 0 && curves.size() > 1) {
            const auto next = PointsOf(curves[1]);
            const double ahead = std::min(Distance(points.back(), next.front()), Distance(points.back(), next.back()));
            const double behind = std::min(Distance(points.front(), next.front()), Distance(points.front(), next.back()));
            if (behind < ahead) {
                std::reverse(points.begin(), points.end());
            }
        } else if (i > 0 && Distance(points.back(), all.back()) < Distance(points.front(), all.back())) {
            std::reverse(points.begin(), points.end());
        }
        for (const auto& p : points) {
            if (all.empty() || Distance(p, all.back()) > 1e-4) {
                all.push_back(p);
            }
        }
    }
    if (all.size() > 1 && Distance(all.front(), all.back()) < 1e-4) {
        all.pop_back();
    }
    std::vector<bim::Vec3> out;
    for (const auto& p : all) {
        out.push_back({p.u / kMillimeters, p.v / kMillimeters, 0.0});
    }
    return out;
}

std::string Plain(const std::string& text) {
    std::string out;
    for (const unsigned char c : text) {
        if (!std::isspace(c)) {
            out += static_cast<char>(std::toupper(c));
        }
    }
    return out;
}

} // namespace

const std::vector<ProfileFamilyInfo>& ProfileCatalog() {
    static const auto kAll = []() {
        std::vector<ProfileFamilyInfo> all;
        for (int i = 0; i < generators::kProfileFamilies; ++i) {
            const auto family = static_cast<ProfileFamily>(i);
            if (generators::IsExtrusion(family)) {
                continue;
            }
            auto& info = all.emplace_back(ProfileFamilyInfo{generators::ProfileFamilyName(family), i});
            for (const auto at : generators::SizesInOrder(family)) {
                info.sizes.push_back(generators::ProfileSizes(family)[at].name);
            }
        }
        return all;
    }();
    return kAll;
}

bim::SteelSection SectionOf(int family, std::size_t size) {
    if (family < 0 || family >= generators::kProfileFamilies) {
        return {};
    }
    const auto kind = static_cast<ProfileFamily>(family);
    const auto order = generators::SizesInOrder(kind);
    if (size >= order.size()) {
        return {};
    }
    const auto& found = generators::ProfileSizes(kind)[order[size]];
    const auto outline = generators::OutlineOf(kind, found);
    bim::SteelSection section{found.name, {EdgeOf(outline.outer)}};
    for (const auto& inner : outline.inner) {
        section.edges.push_back(EdgeOf(inner));
    }
    return section;
}

bim::SteelSection SectionNamed(const std::string& name) {
    const std::string wanted = Plain(name);
    for (const auto& family : ProfileCatalog()) {
        for (std::size_t i = 0; i < family.sizes.size(); ++i) {
            if (Plain(family.sizes[i]) == wanted) {
                return SectionOf(family.family, i);
            }
        }
    }
    return {};
}

} // namespace spark3d::bim_engines
