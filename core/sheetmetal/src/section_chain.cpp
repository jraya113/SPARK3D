#include "section_chain.hpp"

#include <algorithm>
#include <numbers>
#include <utility>

namespace spark3d::sheetmetal {

namespace {

using kernel::ProfileCurve;
using kernel::SketchCurveKind;

gp_Pnt2d Point(const kernel::Vec2& p) {
    return {p.u, p.v};
}

} // namespace

kernel::Result<std::vector<Piece>> Chain(const std::vector<ProfileCurve>& curves, bool closed) {
    using Out = kernel::Result<std::vector<Piece>>;
    std::vector<Piece> open;
    for (const auto& curve : curves) {
        if (curve.kind == SketchCurveKind::Line) {
            open.push_back({Point(curve.points[0]), Point(curve.points[1]), {}, 0.0});
        } else if (curve.kind == SketchCurveKind::Arc) {
            Piece arc{Point(curve.points[1]), Point(curve.points[2]), Point(curve.points[0]), 0.0};
            const double turn = gp_Vec2d(arc.center, arc.from).Angle(gp_Vec2d(arc.center, arc.to));
            arc.turn = turn > 0.0 ? turn : turn + 2.0 * std::numbers::pi;
            open.push_back(arc);
        } else if (curve.kind == SketchCurveKind::Circle && closed && curves.size() == 1) {
            const gp_Pnt2d center = Point(curve.points[0]);
            const gp_Pnt2d start = center.Translated(gp_Vec2d(curve.radius, 0.0));
            return Out::Success({{start, start, center, 2.0 * std::numbers::pi}});
        } else {
            return Out::Failure(closed ? "The section can only have lines and arcs, or be one circle"
                                       : "The section can only have lines and arcs");
        }
    }
    std::erase_if(open, [](const Piece& p) { return p.Length() < kLengthTolerance; });
    if (open.empty()) {
        return Out::Failure("The sketch has no lines or arcs");
    }
    std::vector<Piece> chain{open.back()};
    open.pop_back();
    while (!open.empty()) {
        bool found = false;
        for (std::size_t i = 0; i < open.size() && !found; ++i) {
            for (const Piece& next : {open[i], open[i].Reversed()}) {
                if (next.from.Distance(chain.back().to) < kLengthTolerance) {
                    chain.push_back(next);
                    found = true;
                } else if (next.to.Distance(chain.front().from) < kLengthTolerance) {
                    chain.insert(chain.begin(), next);
                    found = true;
                }
                if (found) {
                    open.erase(open.begin() + static_cast<std::ptrdiff_t>(i));
                    break;
                }
            }
        }
        if (!found) {
            return Out::Failure(closed ? "The lines and arcs must join end to end in one closed section"
                                       : "The lines and arcs must join end to end in one open section");
        }
    }
    const bool meets = chain.size() > 1 && chain.front().from.Distance(chain.back().to) < kLengthTolerance;
    if (closed && !meets) {
        return Out::Failure("The section is open. Close it in the sketch");
    }
    if (!closed && meets) {
        return Out::Failure("The section is closed. Leave a gap, so that the sheet can be unfolded");
    }
    // As drawn: the first curve of the sketch runs from its start to its end.
    const auto& first = curves.front();
    const gp_Pnt2d start = Point(first.kind == SketchCurveKind::Arc ? first.points[1] : first.points[0]);
    const gp_Pnt2d end = Point(first.kind == SketchCurveKind::Arc ? first.points[2] : first.points[1]);
    const bool reversed = std::any_of(chain.begin(), chain.end(), [&](const Piece& p) {
        return p.from.Distance(end) < kLengthTolerance && p.to.Distance(start) < kLengthTolerance;
    });
    if (reversed) {
        std::reverse(chain.begin(), chain.end());
        std::transform(chain.begin(), chain.end(), chain.begin(), [](const Piece& p) { return p.Reversed(); });
    }
    return Out::Success(std::move(chain));
}

} // namespace spark3d::sheetmetal
