#include "sheet_development.hpp"

#include "sheet_developer.hpp"

#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/sheetmetal/sheetmetal_engine.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRep_Tool.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::sheetmetal {

using kernel::ProfileCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;

double SheetRegion::TurnOf(const gp_Pnt& point) const {
    const gp_Vec along(axis.Direction());
    const auto arm = [&](const gp_Pnt& p) {
        const gp_Vec v(axis.Location(), p);
        return v - along * v.Dot(along);
    };
    const double turn = arm(start).AngleWithRef(arm(point), along);
    // A bend never begins behind its first line, so anything far below zero went around.
    return turn < -std::numbers::pi / 720.0 ? turn + 2.0 * std::numbers::pi : turn;
}

gp_Pnt SheetRegion::Flatten(const gp_Pnt& point) const {
    if (!isBend) {
        return point.Transformed(toFlat);
    }
    const double turn = TurnOf(point);
    const gp_Pnt rolled = point.Rotated(axis, -turn).Transformed(toFlat);
    const double way = turn * neutralRadius;
    return {rolled.X() + out.X() * way, rolled.Y() + out.Y() * way, rolled.Z()};
}

gp_Trsf SheetRegion::AfterBend() const {
    gp_Trsf unroll;
    unroll.SetRotation(axis, -angle);
    gp_Trsf shift;
    shift.SetTranslation(gp_Vec(out.X(), out.Y(), 0.0) * (angle * neutralRadius));
    return shift * toFlat * unroll;
}

namespace {

Vec2 Flat(const gp_Pnt& p) {
    return {p.X(), p.Y()};
}

double Distance(const Vec2& a, const Vec2& b) {
    return std::hypot(a.u - b.u, a.v - b.v);
}

bool SamePoint(const Vec2& a, const Vec2& b) {
    return Distance(a, b) < 10.0 * kLengthTolerance;
}

/// Puts the ends of lines and splines exactly on the ends that they meet. Edges of a solid may miss
/// their corner by a little where a slanted cut goes through a bend.
void CloseGaps(std::vector<ProfileCurve>& curves) {
    constexpr double kLargestGap = 1.0e-4;
    const auto canMove = [](const ProfileCurve& c) {
        return c.kind == SketchCurveKind::Line || c.kind == SketchCurveKind::Spline;
    };
    const auto tips = [](ProfileCurve& c) -> std::vector<Vec2*> {
        if (c.kind == SketchCurveKind::Circle || c.points.size() < 2) {
            return {};
        }
        return {c.kind == SketchCurveKind::Arc ? &c.points[1] : &c.points.front(), &c.points.back()};
    };
    for (std::size_t i = 0; i < curves.size(); ++i) {
        if (!canMove(curves[i])) {
            continue;
        }
        for (Vec2* tip : tips(curves[i])) {
            const Vec2* nearest = nullptr;
            double gap = kLargestGap;
            for (std::size_t j = 0; j < curves.size(); ++j) {
                for (const Vec2* other : i == j ? std::vector<Vec2*>{} : tips(curves[j])) {
                    if (Distance(*tip, *other) < gap) {
                        gap = Distance(*tip, *other);
                        nearest = other;
                    }
                }
            }
            if (nearest) {
                *tip = *nearest;
            }
        }
    }
}

/// Joins lines that go on in the same direction, where nothing else ends between them.
void JoinLines(std::vector<ProfileCurve>& curves) {
    const auto isLine = [](const ProfileCurve& c) { return c.kind == SketchCurveKind::Line; };
    for (std::size_t i = 0; i < curves.size(); ++i) {
        for (std::size_t j = 0; isLine(curves[i]) && j < curves.size(); ++j) {
            if (i == j || !isLine(curves[j])) {
                continue;
            }
            auto& a = curves[i].points;
            auto b = curves[j].points;
            if (SamePoint(a[0], b[0]) || SamePoint(a[0], b[1])) {
                std::swap(a[0], a[1]);
            }
            if (SamePoint(a[1], b[1])) {
                std::swap(b[0], b[1]);
            }
            if (!SamePoint(a[1], b[0])) {
                continue;
            }
            const double du = a[1].u - a[0].u;
            const double dv = a[1].v - a[0].v;
            const double eu = b[1].u - b[0].u;
            const double ev = b[1].v - b[0].v;
            const double size = std::hypot(du, dv) * std::hypot(eu, ev);
            if (du * eu + dv * ev <= 0.0 || std::abs(du * ev - dv * eu) > 1.0e-5 * size) {
                continue;
            }
            a[1] = b[1];
            curves.erase(curves.begin() + static_cast<std::ptrdiff_t>(j));
            if (j < i) {
                --i;
            }
            j = static_cast<std::size_t>(-1); // Start over with the longer line
        }
    }
}

} // namespace

gp_Vec2d AlongBend(const SheetRegion& bend) {
    return {-bend.out.Y(), bend.out.X()};
}

std::vector<int> NumberBends(const std::vector<SheetRegion>& regions) {
    std::vector<int> numbers;
    std::vector<const SheetRegion*> bends;
    for (const auto& region : regions) {
        if (!region.isBend) {
            numbers.push_back(-1);
            continue;
        }
        const auto same = std::find_if(bends.begin(), bends.end(), [&](const SheetRegion* other) {
            return other->axis.IsCoaxial(region.axis, kAngleTolerance, 0.01) &&
                   std::abs(other->angle - region.angle) < kAngleTolerance &&
                   std::abs(other->innerRadius - region.innerRadius) < kLengthTolerance;
        });
        numbers.push_back(static_cast<int>(same - bends.begin()));
        if (same == bends.end()) {
            bends.push_back(&region);
        }
    }
    return numbers;
}

std::vector<std::pair<double, double>> MiddleSpans(const SheetRegion& bend) {
    const gp_Pnt start = bend.Flatten(bend.start);
    const gp_Vec2d along = AlongBend(bend);
    const double half = 0.5 * bend.angle * bend.neutralRadius;
    const auto across = [&](const gp_Pnt& p) {
        return (p.X() - start.X()) * bend.out.X() + (p.Y() - start.Y()) * bend.out.Y() - half;
    };
    const auto position = [&](const gp_Pnt& p) {
        return (p.X() - start.X()) * along.X() + (p.Y() - start.Y()) * along.Y();
    };
    std::vector<double> crossings;
    for (TopExp_Explorer edges(bend.face, TopAbs_EDGE); edges.More(); edges.Next()) {
        const BRepAdaptor_Curve curve(TopoDS::Edge(edges.Current()));
        const int steps = curve.GetType() == GeomAbs_Line ? 1 : 32;
        gp_Pnt before;
        for (int i = 0; i <= steps; ++i) {
            const double t = curve.FirstParameter() + (curve.LastParameter() - curve.FirstParameter()) * i / steps;
            const gp_Pnt here = bend.Flatten(curve.Value(t));
            if (i > 0 && (across(before) < 0.0) != (across(here) < 0.0)) {
                const double part = across(before) / (across(before) - across(here));
                crossings.push_back(position(before) + part * (position(here) - position(before)));
            }
            before = here;
        }
    }
    std::sort(crossings.begin(), crossings.end());
    std::vector<std::pair<double, double>> spans;
    for (std::size_t i = 0; i + 1 < crossings.size(); i += 2) {
        if (crossings[i + 1] - crossings[i] > kLengthTolerance) {
            spans.emplace_back(crossings[i], crossings[i + 1]);
        }
    }
    return spans;
}

namespace {

template <typename Change>
void ForEachPoint(FlatPattern& pattern, const Change& change) {
    for (auto* curves : {&pattern.outline, &pattern.forms}) {
        for (auto& curve : *curves) {
            std::for_each(curve.points.begin(), curve.points.end(), change);
        }
    }
    for (auto& bend : pattern.bends) {
        for (auto& [a, b] : bend.lines) {
            change(a);
            change(b);
        }
    }
    for (auto& punch : pattern.punches) {
        std::for_each(punch.places.begin(), punch.places.end(), change);
    }
}

} // namespace

std::optional<ProfileCurve> FlattenEdge(const SheetRegion& region, const TopoDS_Edge& edge) {
    if (BRep_Tool::Degenerated(edge)) {
        return std::nullopt;
    }
    const BRepAdaptor_Curve curve(edge);
    const double t1 = curve.FirstParameter();
    const double t2 = curve.LastParameter();
    const auto at = [&](double part) { return Flat(region.Flatten(curve.Value(t1 + (t2 - t1) * part))); };

    ProfileCurve flat;
    const bool isCircle = curve.GetType() == GeomAbs_Circle;
    const bool acrossBend = region.isBend && isCircle &&
                            curve.Circle().Axis().IsParallel(region.axis, kAngleTolerance);
    if (curve.GetType() == GeomAbs_Line || acrossBend) {
        flat.points = {at(0.0), at(1.0)};
        return Distance(flat.points[0], flat.points[1]) > 1.0e-7 ? std::optional(flat) : std::nullopt;
    }
    if (isCircle && !region.isBend) {
        const Vec2 center = Flat(region.Flatten(curve.Circle().Location()));
        if (t2 - t1 > 2.0 * std::numbers::pi - 1.0e-6) {
            flat.kind = SketchCurveKind::Circle;
            flat.points = {center};
            flat.radius = curve.Circle().Radius();
            return flat;
        }
        flat.kind = SketchCurveKind::Arc;
        const bool ccw = curve.Circle().Axis().Direction().Transformed(region.toFlat).Z() > 0.0;
        flat.points = {center, at(ccw ? 0.0 : 1.0), at(ccw ? 1.0 : 0.0)};
        return flat;
    }
    flat.kind = SketchCurveKind::Spline;
    constexpr int kSteps = 24;
    for (int i = 0; i <= kSteps; ++i) {
        flat.points.push_back(at(static_cast<double>(i) / kSteps));
    }
    return flat;
}

kernel::Result<DevelopmentPtr> SheetMetalEngine::Develop(
    const kernel::Shape& sheet, const UnfoldOptions& options) {
    using Out = kernel::Result<DevelopmentPtr>;
    const TopoDS_Solid solid = OnlySolid(kernel::OcctShape(sheet));
    if (solid.IsNull()) {
        return Out::Failure("Only a body that is one solid piece can be unfolded");
    }
    if (options.kFactor < 0.0 || options.kFactor > 1.0) {
        return Out::Failure("The K-factor must be from 0 to 1");
    }
    return Guarded("The sheet could not be unfolded", [&] { return SheetDeveloper(solid, options).Run(); });
}

namespace {

/// The area of the sheet as well, where bends count with their neutral layer.
void AddBends(const SheetDevelopment& sheet, FlatPattern& pattern) {
    const std::vector<int> numbers = NumberBends(sheet.regions);
    for (std::size_t i = 0; i < sheet.regions.size(); ++i) {
        const auto& region = sheet.regions[i];
        pattern.areaMm2 += AreaOf(region.face) *
                           (region.isBend ? region.neutralRadius / (region.up ? region.innerRadius
                                                                              : region.innerRadius + sheet.thickness)
                                          : 1.0);
        if (!region.isBend) {
            continue;
        }
        const auto bend = static_cast<std::size_t>(numbers[i]);
        if (bend == pattern.bends.size()) {
            FlatBend row;
            row.id = "bend_" + std::to_string(bend + 1);
            row.faceIndex = region.faceIndex;
            row.angleDeg = region.angle * 180.0 / std::numbers::pi;
            row.radiusMm = region.innerRadius;
            row.kFactor = sheet.kFactor;
            row.bendAllowanceMm =
                SheetMetalEngine::ComputeBendAllowance(row.radiusMm, sheet.thickness, row.angleDeg, row.kFactor);
            row.bendDeductionMm =
                SheetMetalEngine::ComputeBendDeduction(row.radiusMm, sheet.thickness, row.angleDeg, row.kFactor);
            row.up = region.up;
            pattern.bends.push_back(std::move(row));
        }
        const Vec2 start = Flat(region.Flatten(region.start));
        const gp_Vec2d along = AlongBend(region);
        const double half = 0.5 * region.angle * region.neutralRadius;
        const auto at = [&](double s) {
            return Vec2{start.u + region.out.X() * half + along.X() * s, start.v + region.out.Y() * half + along.Y() * s};
        };
        for (const auto& [from, to] : MiddleSpans(region)) {
            pattern.bends[bend].lines.emplace_back(at(from), at(to));
        }
    }
}

/// The lines for forming
void AddMarks(const SheetDevelopment& sheet, FlatPattern& pattern) {
    pattern.lostMarks = sheet.lostMarks;
    for (std::size_t m = 0; m < sheet.marks.size(); ++m) {
        const auto& mark = sheet.marks[m];
        FlatBend row;
        row.id = mark.id;
        row.angleDeg = mark.angleDeg;
        row.radiusMm = mark.radiusMm;
        row.kFactor = sheet.kFactor;
        row.up = mark.up;
        row.isMark = true;
        for (const auto& line : sheet.placedMarks) {
            if (line.mark == static_cast<int>(m)) {
                const auto& region = sheet.regions[static_cast<std::size_t>(line.region)];
                row.lines.emplace_back(Flat(region.Flatten(line.from)), Flat(region.Flatten(line.to)));
            }
        }
        pattern.bends.push_back(std::move(row)); // Also without lines, because SheetMotion counts them too
    }
}

void AddPunches(const SheetDevelopment& sheet, FlatPattern& pattern) {
    for (std::size_t p = 0; p < sheet.punches.size(); ++p) {
        FlatPunch row{sheet.punches[p], {}};
        for (const auto& placed : sheet.placedPunches) {
            if (placed.punch == static_cast<int>(p)) {
                row.places.push_back(Flat(sheet.regions[static_cast<std::size_t>(placed.region)].Flatten(placed.at)));
            }
        }
        if (!row.places.empty()) {
            pattern.punches.push_back(std::move(row));
        }
    }
}

/// By how much to turn the pattern, so that its longest straight side goes along X
double TurnOfLongestSide(const FlatPattern& pattern) {
    double longest = 0.0;
    double turn = 0.0;
    for (const auto& curve : pattern.outline) {
        if (curve.kind != SketchCurveKind::Line) {
            continue;
        }
        const double du = curve.points[1].u - curve.points[0].u;
        const double dv = curve.points[1].v - curve.points[0].v;
        const double length = std::hypot(du, dv);
        if (length > longest * (1.0 + 1.0e-6)) {
            longest = length;
            turn = -std::atan2(dv, du);
        }
    }
    while (turn > std::numbers::pi / 2.0 - 1.0e-6) {
        turn -= std::numbers::pi;
    }
    while (turn <= -std::numbers::pi / 2.0 - 1.0e-6) {
        turn += std::numbers::pi;
    }
    return turn;
}

/// Turns the pattern, moves its corner to the origin, and keeps where it lies on the sheet.
void TurnToLongestSide(const SheetDevelopment& sheet, FlatPattern& pattern) {
    const double turn = TurnOfLongestSide(pattern);
    const double c = std::cos(turn);
    const double s = std::sin(turn);
    ForEachPoint(pattern, [&](Vec2& p) { p = {c * p.u - s * p.v, s * p.u + c * p.v}; });
    Vec2 low{std::numeric_limits<double>::max(), std::numeric_limits<double>::max()};
    Vec2 high{-low.u, -low.v};
    for (const auto& curve : pattern.outline) {
        for (const auto& p : kernel::SampleCurve(curve, 180)) {
            low = {std::min(low.u, p.u), std::min(low.v, p.v)};
            high = {std::max(high.u, p.u), std::max(high.v, p.v)};
        }
    }
    ForEachPoint(pattern, [&](Vec2& p) { p = {p.u - low.u, p.v - low.v}; });
    pattern.lengthMm = high.u - low.u;
    pattern.widthMm = high.v - low.v;
    const gp_Trsf back = sheet.regions.front().toFlat.Inverted();
    const gp_Pnt corner = gp_Pnt(c * low.u + s * low.v, c * low.v - s * low.u, 0.0).Transformed(back);
    const gp_Dir normal = gp_Dir(0.0, 0.0, 1.0).Transformed(back);
    const gp_Dir x = gp_Dir(c, -s, 0.0).Transformed(back);
    pattern.place = {{corner.X(), corner.Y(), corner.Z()}, {normal.X(), normal.Y(), normal.Z()}, {x.X(), x.Y(), x.Z()}};
}

} // namespace

kernel::Result<FlatPattern> SheetMetalEngine::MakeFlatPattern(const DevelopmentPtr& development) {
    using Out = kernel::Result<FlatPattern>;
    if (!development) {
        return Out::Failure("There is nothing to unfold");
    }
    const SheetDevelopment& sheet = *development;
    return Guarded("The flat pattern could not be made", [&] {
        FlatPattern pattern;
        pattern.thicknessMm = sheet.thickness;
        pattern.outline = sheet.outline;
        pattern.forms = sheet.forms;
        CloseGaps(pattern.outline);
        JoinLines(pattern.outline);

        AddBends(sheet, pattern);
        AddMarks(sheet, pattern);
        AddPunches(sheet, pattern);

        // Pieces that land on each other cross in the outline or enclose less than their own area.
        const auto faces = kernel::MakeProfileFaces(pattern.outline, kernel::Plane3{});
        if (!faces) {
            return Out::Failure("The outline of the flat pattern is not closed: " + faces.error);
        }
        const double enclosed = AreaOf(kernel::OcctShape(faces.value));
        const int pieces = SubShapes(kernel::OcctShape(faces.value), TopAbs_FACE).Extent();
        if (pieces != 1 || enclosed < pattern.areaMm2 * (1.0 - 2.0e-3)) {
            return Out::Failure("Parts of the sheet would lie on each other when it is unfolded");
        }
        pattern.areaMm2 = enclosed;

        TurnToLongestSide(sheet, pattern);
        return Out::Success(std::move(pattern));
    });
}

} // namespace spark3d::sheetmetal
