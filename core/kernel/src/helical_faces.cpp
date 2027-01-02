#include "spark3d/kernel/helical_faces.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepTools.hxx>

#include <algorithm>
#include <tuple>
#include <utility>

namespace spark3d::kernel {

namespace {

constexpr int kAlong = 600; // Points on a face. Enough for 200 turns

/// A line of a surface that winds around the axis with an even rise.
struct Winding {
    double radius = 0.0, level = 0.0, rise = 0.0, first = 0.0, last = 0.0;
};

template <typename PointAt>
std::optional<Winding> WindingOf(const Frame& frame, const PointAt& pointAt) {
    Winding out;
    const gp_Pnt start = pointAt(0.0);
    const double radius = frame.Radius(start);
    std::vector<std::pair<double, double>> path; // Angle and height
    double angle = frame.Angle(start);
    for (int i = 0; i <= kAlong; ++i) {
        const gp_Pnt p = pointAt(static_cast<double>(i) / kAlong);
        if (std::abs(frame.Radius(p) - radius) > kHelixOff) {
            return std::nullopt;
        }
        angle += std::remainder(frame.Angle(p) - angle, kTurn);
        path.emplace_back(angle, frame.Height(p));
    }
    const double wound = path.back().first - path.front().first;
    if (std::abs(wound) < 0.3) {
        return std::nullopt;
    }
    out.radius = radius;
    out.rise = (path.back().second - path.front().second) / wound;
    out.level = path.front().second - out.rise * path.front().first;
    std::tie(out.first, out.last) = std::minmax(path.front().first, path.back().first);
    const bool isEven = std::all_of(path.begin(), path.end(), [&](const auto& p) { return std::abs(out.level + out.rise * p.first - p.second) <= kHelixOff; });
    return isEven && std::abs(out.rise) * kTurn > 0.01 ? std::optional(out) : std::nullopt;
}

} // namespace

std::optional<Flank> FlankOf(const TopoDS_Face& face, int index, const gp_Dir& normal, const Frame& frame) {
    const BRepAdaptor_Surface surface(face, false);
    if (surface.GetType() < GeomAbs_BezierSurface) {
        return std::nullopt;
    }
    double u0 = 0.0, u1 = 0.0, v0 = 0.0, v1 = 0.0;
    BRepTools::UVBounds(face, u0, u1, v0, v1);
    for (const bool alongU : {false, true}) {
        std::vector<Winding> lines;
        for (const double across : {0.0, 0.25, 0.5, 0.75, 1.0}) {
            const auto line = WindingOf(frame, [&](double along) {
                return surface.Value(u0 + (alongU ? along : across) * (u1 - u0), v0 + (alongU ? across : along) * (v1 - v0));
            });
            if (!line) {
                break;
            }
            lines.push_back(*line);
        }
        if (lines.size() != 5 || std::abs(lines.back().radius - lines.front().radius) < 0.02) {
            continue;
        }
        Flank out;
        out.faces = {index};
        out.rise = lines[2].rise;
        // The angle of a point may have been counted from another turn.
        for (auto& line : lines) {
            const double turns = std::round((lines[2].first - line.first) / kTurn);
            line.level -= turns * kTurn * out.rise;
        }
        out.slope = (lines.back().level - lines.front().level) / (lines.back().radius - lines.front().radius);
        out.level = lines.front().level - out.slope * lines.front().radius;
        if (std::any_of(lines.begin(), lines.end(), [&](const Winding& w) { return std::abs(out.At(w.radius) - w.level) > kHelixOff || std::abs(w.rise - out.rise) > 1.0e-3; })) {
            continue;
        }
        std::tie(out.near, out.far) = std::minmax(lines.front().radius, lines.back().radius);
        out.first = lines[2].first;
        out.last = lines[2].last;
        out.looksUp = normal.Dot(frame.axes.Direction()) > 0.0;
        return out;
    }
    return std::nullopt;
}

std::vector<Flank> JoinFlanks(const std::vector<Flank>& pieces) {
    std::vector<Flank> out;
    for (Flank piece : pieces) {
        const auto same = std::find_if(out.begin(), out.end(), [&](const Flank& f) {
            const double turns = (piece.level - f.level) / (kTurn * f.rise);
            return f.looksUp == piece.looksUp && std::abs(f.rise - piece.rise) < 1.0e-3 && std::abs(f.slope - piece.slope) < 0.01 &&
                   std::abs(turns - std::round(turns)) * kTurn * std::abs(f.rise) < 5.0 * kHelixOff;
        });
        if (same == out.end()) {
            out.push_back(std::move(piece));
            continue;
        }
        piece.Shift(std::round((piece.level - same->level) / (kTurn * same->rise)));
        same->first = std::min(same->first, piece.first);
        same->last = std::max(same->last, piece.last);
        same->near = std::min(same->near, piece.near);
        same->far = std::max(same->far, piece.far);
        same->faces.insert(same->faces.end(), piece.faces.begin(), piece.faces.end());
    }
    return out;
}

} // namespace spark3d::kernel
