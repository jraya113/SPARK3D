#include "spark3d/generators/drives.hpp"

#include "spark3d/generators/keyways.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/outline_solids.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/kernel/sketch_profile.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <span>

namespace spark3d::generators {

namespace {

using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::ProfileCurve;
using kernel::Result;
using kernel::Shape;
using kernel::SketchCurveKind;
using kernel::Vec2;
using kernel::Vec3;
using Made = Result<Shape>;

constexpr double kPi = std::numbers::pi;
constexpr double kDegree = kPi / 180.0;
constexpr double kSame = 1.0e-6;

/// Belts after ISO 4184, grooves after ISO 4183 with the depth for narrow belts.
struct VSize {
    const char* name;
    double top;        // Of the belt
    double height;
    double datum;      // Width of the groove on the datum diameter
    double above;      // From there to the rim
    double below;      // and to the bottom
    double spacing;
    double edge;       // From the middle of the last groove to the side
    double steepUpTo;  // Up to this diameter the groove has 34 degrees, above it 38
    double least;      // Datum diameter
};
constexpr std::array kVBelts{
    VSize{"SPZ", 9.7, 8.0, 8.5, 2.0, 9.0, 12.0, 8.0, 80.0, 63.0},
    VSize{"SPA", 12.7, 10.0, 11.0, 2.75, 11.0, 15.0, 10.0, 118.0, 90.0},
    VSize{"SPB", 16.3, 13.0, 14.0, 3.5, 14.0, 19.0, 12.5, 190.0, 140.0},
    VSize{"SPC", 22.0, 18.0, 19.0, 4.8, 19.0, 25.5, 17.0, 315.0, 224.0},
    VSize{"Z (10)", 10.0, 6.0, 8.5, 2.0, 9.0, 12.0, 8.0, 80.0, 50.0},
    VSize{"A (13)", 13.0, 8.0, 11.0, 2.75, 11.0, 15.0, 10.0, 118.0, 75.0},
    VSize{"B (17)", 17.0, 11.0, 14.0, 3.5, 14.0, 19.0, 12.5, 190.0, 125.0},
    VSize{"C (22)", 22.0, 14.0, 19.0, 4.8, 19.0, 25.5, 17.0, 315.0, 200.0},
};
/// The lengths of narrow V-belts are preferred numbers.
constexpr std::array kBeltLengths{400.0, 450.0, 500.0, 560.0, 630.0, 710.0, 800.0, 900.0, 1000.0, 1120.0, 1250.0, 1400.0,
                                  1600.0, 1800.0, 2000.0, 2240.0, 2500.0, 2800.0, 3150.0, 3550.0, 4000.0, 4500.0, 5000.0, 5600.0,
                                  6300.0, 7100.0, 8000.0, 9000.0, 10000.0, 11200.0, 12500.0};

/// Toothed belts with trapezoids of 40 degrees, DIN 7721.
struct TSize {
    const char* name;
    double pitch;
    double height;    // Of the whole belt
    double tooth;     // Height of a tooth
    double root;      // Width of a tooth where it starts
    double line;      // From the pitch line down to where the teeth start
    int least;        // Teeth of the smallest pulley
};
constexpr std::array kTimingBelts{
    TSize{"T2.5", 2.5, 1.3, 0.7, 1.5, 0.27, 10},
    TSize{"T5", 5.0, 2.2, 1.2, 2.65, 0.42, 10},
    TSize{"T10", 10.0, 4.5, 2.5, 5.3, 0.93, 12},
    TSize{"T20", 20.0, 8.0, 5.0, 10.15, 1.42, 15},
};

/// Roller chains, ISO 606.
struct CSize {
    const char* name;
    double pitch;
    double inner;      // Width between the inner plates
    double roller;
    double pin;
    double plate;      // Height of the plates
    double sheet;      // and their thickness
    double strand;     // From one strand to the next
    double load;       // kN that one strand holds
};
constexpr std::array kChains{
    CSize{"06B", 9.525, 5.72, 6.35, 3.28, 8.26, 1.3, 10.24, 8.9},
    CSize{"08B", 12.7, 7.75, 8.51, 4.45, 11.81, 1.6, 13.92, 17.8},
    CSize{"10B", 15.875, 9.65, 10.16, 5.08, 14.73, 1.7, 16.59, 22.2},
    CSize{"12B", 19.05, 11.68, 12.07, 5.72, 16.13, 1.85, 19.46, 28.9},
    CSize{"16B", 25.4, 17.02, 15.88, 8.28, 21.08, 3.6, 31.88, 60.0},
    CSize{"20B", 31.75, 19.56, 19.05, 10.19, 26.42, 4.0, 36.45, 95.0},
    CSize{"24B", 38.1, 25.4, 25.4, 14.63, 33.4, 5.4, 48.36, 160.0},
    CSize{"08A (40)", 12.7, 7.85, 7.92, 3.98, 12.07, 1.5, 14.38, 13.9},
    CSize{"10A (50)", 15.875, 9.4, 10.16, 5.09, 15.09, 2.03, 18.11, 21.8},
    CSize{"12A (60)", 19.05, 12.57, 11.91, 5.96, 18.1, 2.42, 22.78, 31.3},
    CSize{"16A (80)", 25.4, 15.75, 15.88, 7.94, 24.13, 3.25, 29.29, 55.6},
    CSize{"20A (100)", 31.75, 18.9, 19.05, 9.54, 30.17, 4.0, 35.76, 87.0},
    CSize{"24A (120)", 38.1, 25.22, 22.23, 11.11, 36.2, 4.8, 45.44, 125.0},
};

template <class Rows> std::vector<std::string> NamesOf(const Rows& rows) {
    std::vector<std::string> out;
    for (const auto& row : rows) {
        out.emplace_back(row.name);
    }
    return out;
}

const VSize& VOf(const DriveSpec& s) { return kVBelts[static_cast<std::size_t>(s.size)]; }
const TSize& TOf(const DriveSpec& s) { return kTimingBelts[static_cast<std::size_t>(s.size)]; }
const CSize& COf(const DriveSpec& s) { return kChains[static_cast<std::size_t>(s.size)]; }

/// The way of the belt, counted in steps: teeth, links, or mm for a V-belt.
struct Path {
    double step = 1.0;
    double r1 = 0.0, r2 = 0.0; // Pitch radii
    double n1 = 0.0, n2 = 0.0; // Steps once around each wheel
    double distance = 0.0;

    /// The angle of the upper belt's outer side.
    [[nodiscard]] double Lean() const { return std::acos((r1 - r2) / distance); }
    [[nodiscard]] double Span() const { return distance * std::sin(Lean()); }
    [[nodiscard]] double Steps() const {
        const double lean = Lean();
        return n2 * lean / kPi + n1 * (kPi - lean) / kPi + 2.0 * Span() / step;
    }

    struct Place {
        Vec2 at{};
        double angle = 0.0; // Of the outer side
        int piece = 0;      // 0 around the second wheel, 1 above, 2 around the first wheel, 3 below
    };
    /// `s` starts where the belt meets the second wheel from below, and runs counter-clockwise.
    [[nodiscard]] Place At(double s, double out = 0.0) const {
        const double lean = Lean();
        const double around2 = n2 * lean / kPi;
        const double around1 = n1 * (kPi - lean) / kPi;
        const double span = Span() / step;
        const double total = around1 + around2 + 2.0 * span;
        s = std::fmod(std::fmod(s, total) + total, total);
        const auto straight = [&](double angle, const Vec2& center, double radius, double along, int piece) {
            const Vec2 n{std::cos(angle), std::sin(angle)};
            return Place{{center.u + (radius + out) * n.u - along * n.v, center.v + (radius + out) * n.v + along * n.u}, angle, piece};
        };
        if (s < around2) {
            return straight(-lean + s / n2 * 2.0 * kPi, {distance, 0.0}, r2, 0.0, 0);
        }
        s -= around2;
        if (s < span) {
            return straight(lean, {distance, 0.0}, r2, s * step, 1);
        }
        s -= span;
        if (s < around1) {
            return straight(lean + s / n1 * 2.0 * kPi, {}, r1, 0.0, 2);
        }
        s -= around1;
        return straight(2.0 * kPi - lean, {}, r1, s * step, 3);
    }
};

std::string Problem(const DriveSpec& s) {
    const auto& names = DriveSizes(s.kind);
    if (s.size < 0 || s.size >= static_cast<int>(names.size())) {
        return "There is no belt or chain of this size";
    }
    if (s.strands < 1 || s.strands > (s.kind == DriveKind::Chain ? 3 : 12)) {
        return s.kind == DriveKind::Chain ? "A chain has 1 to 3 strands" : "A drive can have 1 to 12 belts";
    }
    if (s.kind == DriveKind::VBelt) {
        const double least = 2.0 * VOf(s).below + 4.0;
        if (s.diameter < least || s.matingDiameter < least) {
            return "The pulley is too small for its groove";
        }
        if (s.diameter > 5000.0 || s.matingDiameter > 5000.0) {
            return "The pulley is too large";
        }
    } else if (s.teeth < 6 || s.matingTeeth < 6 || s.teeth > 400 || s.matingTeeth > 400) {
        return "The wheels need 6 to 400 teeth";
    }
    if (s.kind == DriveKind::TimingBelt && s.width <= 0.0) {
        return "The belt needs a width";
    }
    return {};
}

double ChainRadius(double pitch, int teeth) { return 0.5 * pitch / std::sin(kPi / teeth); }

double Addendum(const CSize& c, int teeth) { // Of the pitch circle, the middle of what ISO 606 allows
    const double most = 1.25 * c.pitch - c.roller;
    const double least = c.pitch * (1.0 - 1.6 / teeth) - c.roller;
    return 0.25 * (most + least);
}

double OuterRadius(const DriveSpec& s, bool second, double radius) {
    switch (s.kind) {
    case DriveKind::VBelt: return radius + VOf(s).above;
    case DriveKind::TimingBelt: return radius - TOf(s).line;
    case DriveKind::Chain: break;
    }
    return radius + Addendum(COf(s), second ? s.matingTeeth : s.teeth);
}

Result<Path> Plan(const DriveSpec& s) {
    using Out = Result<Path>;
    if (auto problem = Problem(s); !problem.empty()) {
        return Out::Failure(problem);
    }
    Path path;
    if (s.kind == DriveKind::VBelt) {
        path.r1 = 0.5 * s.diameter;
        path.r2 = 0.5 * s.matingDiameter;
        path.n1 = 2.0 * kPi * path.r1;
        path.n2 = 2.0 * kPi * path.r2;
    } else {
        path.n1 = s.teeth;
        path.n2 = s.matingTeeth;
        if (s.kind == DriveKind::TimingBelt) {
            path.step = TOf(s).pitch;
            path.r1 = path.step * s.teeth / (2.0 * kPi);
            path.r2 = path.step * s.matingTeeth / (2.0 * kPi);
        } else {
            path.step = COf(s).pitch;
            path.r1 = ChainRadius(path.step, s.teeth);
            path.r2 = ChainRadius(path.step, s.matingTeeth);
        }
    }
    path.distance = s.centerDistance;
    const double closest = OuterRadius(s, false, path.r1) + OuterRadius(s, true, path.r2) + 0.5;
    if (path.distance <= closest) {
        return Out::Failure("The wheels are too close together. Their distance must be more than " +
                            std::to_string(static_cast<int>(std::ceil(closest))) + " mm");
    }
    if (path.distance > 20000.0) {
        return Out::Failure("The wheels are too far apart");
    }
    const double steps = path.Steps();
    double wanted = steps;
    if (s.kind == DriveKind::VBelt) {
        if (s.standardLength) {
            Path near = path;
            near.distance = closest;
            const double least = near.Steps();
            wanted = 0.0;
            for (const double length : kBeltLengths) {
                if (length > least && (wanted == 0.0 || std::abs(length - steps) < std::abs(wanted - steps))) {
                    wanted = length;
                }
            }
            if (wanted == 0.0) {
                return Out::Failure("The belt would be longer than any standard one");
            }
        }
    } else {
        // Only whole teeth can close, and only an even number of links without an odd one between them.
        const double unit = s.kind == DriveKind::Chain && s.standardLength ? 2.0 : 1.0;
        wanted = unit * std::round(steps / unit);
        Path near = path;
        near.distance = closest;
        while (wanted <= near.Steps()) {
            wanted += unit;
        }
        if (wanted > 2000.0) {
            return Out::Failure("The belt or chain would have more than 2000 teeth or links");
        }
    }
    double low = closest;
    double high = std::max(2.0 * path.distance, closest + wanted * path.step);
    for (int i = 0; i < 80; ++i) {
        path.distance = 0.5 * (low + high);
        (path.Steps() < wanted ? low : high) = path.distance;
    }
    return Out::Success(path);
}

int Rounds(const DriveSpec& s, const Path& path) { return s.kind == DriveKind::VBelt ? 0 : static_cast<int>(std::lround(path.Steps())); }

double ChainPlateWidth(const CSize& c) { return c.pitch <= 12.7 + kSame ? 0.93 * c.inner : 0.95 * c.inner; }

double WheelWidth(const DriveSpec& s, bool second) {
    switch (s.kind) {
    case DriveKind::VBelt: return (s.strands - 1) * VOf(s).spacing + 2.0 * VOf(s).edge;
    case DriveKind::TimingBelt: {
        const double play = std::max(1.0, 0.1 * s.width);
        return s.width + play + (s.flanges && !second ? 2.0 * std::max(1.0, 0.2 * TOf(s).pitch) : 0.0);
    }
    case DriveKind::Chain: break;
    }
    return (s.strands - 1) * COf(s).strand + ChainPlateWidth(COf(s));
}

// --- Outlines ---

class Loop {
public:
    void To(const Vec2& to) {
        if (started_ && std::hypot(to.u - at_.u, to.v - at_.v) > kSame) {
            curves.push_back({SketchCurveKind::Line, {at_, to}, 0.0});
        }
        first_ = started_ ? first_ : to;
        started_ = true;
        at_ = to;
    }
    /// An arc around `center`, counter-clockwise or clockwise.
    void Around(const Vec2& center, const Vec2& to, bool left) {
        curves.push_back({SketchCurveKind::Arc, left ? std::vector<Vec2>{center, at_, to} : std::vector<Vec2>{center, to, at_}, 0.0});
        at_ = to;
    }
    void Close() { To(first_); }
    std::vector<ProfileCurve> curves;

private:
    Vec2 first_{}, at_{};
    bool started_ = false;
};

Vec2 Polar(double radius, double angle) { return {radius * std::cos(angle), radius * std::sin(angle)}; }

/// Moves a solid that starts at Z = 0 so that its middle is there.
Made Centered(const Made& shape, double height) { return shape ? kernel::TranslateShape(shape.value, {0, 0, -0.5 * height}) : shape; }

Made Disc(double radius, double from, double to) { return KernelAdapter::MakeCylinder(radius, to - from, {{0, 0, from}, {0, 0, 1}}); }

Made VPulley(const DriveSpec& s, double datumDiameter) {
    const auto& v = VOf(s);
    const double slope = std::tan((datumDiameter <= v.steepUpTo ? 17.0 : 19.0) * kDegree);
    const double rim = 0.5 * datumDiameter + v.above;
    const double bottom = 0.5 * datumDiameter - v.below;
    const double top = 0.5 * v.datum + v.above * slope;
    const double floor = 0.5 * v.datum - v.below * slope;
    const double half = 0.5 * WheelWidth(s, false);
    std::vector<Vec2> corners{{0.0, -half}, {rim, -half}};
    for (int i = 0; i < s.strands; ++i) {
        const double middle = (i - 0.5 * (s.strands - 1)) * v.spacing;
        corners.insert(corners.end(), {{rim, middle - top}, {bottom, middle - floor}, {bottom, middle + floor}, {rim, middle + top}});
    }
    corners.insert(corners.end(), {{rim, half}, {0.0, half}});
    return kernel::TurnPolygon(corners);
}

/// The first gap lies at the angle `turn`.
Made ToothedPulley(const DriveSpec& s, bool second, double turn) {
    const auto& t = TOf(s);
    const int teeth = second ? s.matingTeeth : s.teeth;
    const double outer = t.pitch * teeth / (2.0 * kPi) - t.line;
    const double play = 0.05 * t.pitch;
    const double depth = 1.1 * t.tooth;
    const double floor = 0.5 * t.root - t.tooth * std::tan(20.0 * kDegree) + 0.5 * play;
    const double half = std::asin((0.5 * t.root + 0.5 * play) / outer);
    const double inner = outer - depth;
    if (half * 2.0 >= 2.0 * kPi / teeth || inner <= 0.0) {
        return Made::Failure("The pulley has too few teeth");
    }
    const double low = std::asin(std::min(0.9, floor / inner));
    Loop loop;
    loop.To(Polar(outer, turn - half));
    for (int i = 0; i < teeth; ++i) {
        const double middle = turn + i * 2.0 * kPi / teeth;
        const double next = middle + 2.0 * kPi / teeth;
        loop.To(Polar(inner, middle - low));
        loop.To(Polar(inner, middle + low));
        loop.To(Polar(outer, middle + half));
        loop.Around({}, Polar(outer, next - half), true);
    }
    const double height = WheelWidth(s, true);
    auto wheel = Centered(kernel::ExtrudeOutline(loop.curves, height), height);
    if (!wheel || !s.flanges || second) {
        return wheel;
    }
    const double side = 0.5 * WheelWidth(s, false);
    const double rim = outer + t.height;
    const auto above = Disc(rim, 0.5 * height, side);
    const auto below = Disc(rim, -side, -0.5 * height);
    return above && below ? kernel::UniteSolids({wheel.value, above.value, below.value}) : above;
}

/// The first gap lies at the angle `turn`. Tooth form of ISO 606.
Made Sprocket(const DriveSpec& s, bool second, double turn) {
    const auto& c = COf(s);
    const int teeth = second ? s.matingTeeth : s.teeth;
    const double radius = ChainRadius(c.pitch, teeth);
    const double tip = OuterRadius(s, second, radius);
    const double seat = 0.505 * c.roller + 0.034 * std::cbrt(c.roller);
    const double open = 0.5 * (130.0 - 90.0 / teeth) * kDegree; // Half the angle in which a roller lies
    const double flank = 0.12 * c.roller * (teeth + 2);
    const double tooth = kPi / teeth;
    // Around the roller at (radius, 0): the seat ends here, and the flank bends the other way.
    const Vec2 roller{radius, 0.0};
    const Vec2 way{-std::cos(open), std::sin(open)};
    const Vec2 end{roller.u + seat * way.u, roller.v + seat * way.v};
    const Vec2 center{roller.u + (seat + flank) * way.u, roller.v + (seat + flank) * way.v};
    // Along the flank until the tip circle or the middle of the tooth
    const double from = std::atan2(end.v - center.v, end.u - center.u);
    double at = from;
    Vec2 top = end;
    for (int i = 1; i <= 4000; ++i) {
        const double angle = from + i * 0.5 * kPi / 4000.0;
        const Vec2 p{center.u + flank * std::cos(angle), center.v + flank * std::sin(angle)};
        if (std::hypot(p.u, p.v) > tip || std::atan2(p.v, p.u) > tooth - 1.0e-4) {
            break;
        }
        at = angle;
        top = p;
    }
    if (at == from) {
        return Made::Failure("The sprocket has too few teeth");
    }
    const auto turned = [&](const Vec2& p, double angle) {
        return Vec2{p.u * std::cos(angle) - p.v * std::sin(angle), p.u * std::sin(angle) + p.v * std::cos(angle)};
    };
    const auto mirrored = [](const Vec2& p) { return Vec2{p.u, -p.v}; };
    Loop loop;
    loop.To(turned(mirrored(top), turn));
    for (int i = 0; i < teeth; ++i) {
        const double angle = turn + 2.0 * i * tooth;
        loop.Around(turned(mirrored(center), angle), turned(mirrored(end), angle), true);
        loop.Around(turned(roller, angle), turned(end, angle), false);
        loop.Around(turned(center, angle), turned(top, angle), true);
        loop.To(turned(mirrored(top), angle + 2.0 * tooth));
    }
    const double height = ChainPlateWidth(c);
    const auto disc = Centered(kernel::ExtrudeOutline(loop.curves, height), height);
    if (!disc || s.strands == 1) {
        return disc;
    }
    std::vector<Shape> discs;
    for (int i = 0; i < s.strands; ++i) {
        const auto moved = kernel::TranslateShape(disc.value, {0, 0, (i - 0.5 * (s.strands - 1)) * c.strand});
        if (!moved) {
            return moved;
        }
        discs.push_back(moved.value);
    }
    const double groove = radius * std::cos(tooth) - 0.525 * c.plate - 1.0; // Free of the plates
    const auto core = groove > 1.0 ? Disc(groove, -0.5 * WheelWidth(s, second), 0.5 * WheelWidth(s, second))
                                   : Made::Failure("The sprocket is too small for so many strands");
    if (!core) {
        return core;
    }
    discs.push_back(core.value);
    return kernel::UniteSolids(discs);
}

// --- Belts and chains ---

/// A loop that follows the path at two distances from the pitch line. `wide` and `narrow` are half the widths of
/// its outer and inner side.
Made Band(const Path& path, double inside, double outside, double narrow, double wide) {
    const double lean = path.Lean();
    std::vector<Shape> pieces;
    /// The section of the band, looking along it, where the outer side points at `angle`.
    const auto section = [&](double x, double radius, double angle) {
        const Vec2 n{std::cos(angle), std::sin(angle)};
        return KernelAdapter::MakePolygonFace({{radius - inside, -narrow}, {radius + outside, -wide}, {radius + outside, wide}, {radius - inside, narrow}},
                                              {{x, 0, 0}, {n.v, -n.u, 0}, {n.u, n.v, 0}});
    };
    const auto turn = [&](double radius, double x, double from, double sweep) {
        const auto face = section(x, radius, from);
        return face ? KernelAdapter::Revolve(face.value, {{x, 0, 0}, {0, 0, 1}}, sweep) : face;
    };
    const auto run = [&](double angle) {
        const auto face = section(path.distance, path.r2, angle);
        const double way = angle > 0.0 ? path.Span() : -path.Span();
        return face ? kernel::ExtrudeFaces(face.value, {-std::sin(angle) * way, std::cos(angle) * way, 0.0}) : face;
    };
    for (const auto& piece : {turn(path.r2, path.distance, -lean, 2.0 * lean), run(lean), turn(path.r1, 0.0, lean, 2.0 * (kPi - lean)), run(-lean)}) {
        if (!piece) {
            return piece;
        }
        pieces.push_back(piece.value);
    }
    return kernel::UniteSolids(pieces);
}

Made ToothedBelt(const DriveSpec& s, const Path& path, int teeth) {
    const auto& t = TOf(s);
    const double back = t.height - t.tooth - t.line; // Outside the pitch line
    const auto band = Band(path, t.line, back, 0.5 * s.width, 0.5 * s.width);
    if (!band || s.simple) {
        return band;
    }
    // The inner side with its teeth, as a plate that is taken out of a full one.
    const auto side = [&](double at, double out) { return path.At(at, out); };
    const double root = 0.5 * t.root / t.pitch;
    const double tip = root - t.tooth * std::tan(20.0 * kDegree) / t.pitch;
    Loop inner;
    inner.To(side(-root, -t.line).at);
    for (int i = 0; i < teeth; ++i) {
        inner.To(side(i - tip, -t.line - t.tooth).at);
        inner.To(side(i + tip, -t.line - t.tooth).at);
        const auto from = side(i + root, -t.line);
        const auto to = side(i + 1 - root, -t.line);
        inner.To(from.at);
        if (from.piece == to.piece && from.piece % 2 == 0) {
            inner.Around({from.piece == 0 ? path.distance : 0.0, 0.0}, to.at, true);
        } else {
            for (int k = 1; k <= 4; ++k) { // From straight to round, or straight anyway
                inner.To(side(i + root + k * (1.0 - 2.0 * root) / 4.0, -t.line).at);
            }
        }
    }
    inner.Close();
    Loop outer;
    const double lean = path.Lean();
    const Vec2 second{path.distance, 0.0};
    const auto on = [&](const Vec2& c, double r, double angle) { return Vec2{c.u + (r + back) * std::cos(angle), c.v + (r + back) * std::sin(angle)}; };
    outer.To(on(second, path.r2, -lean));
    outer.Around(second, on(second, path.r2, lean), true);
    outer.To(on({}, path.r1, lean));
    outer.Around({}, on({}, path.r1, -lean), true);
    outer.Close();
    const auto full = kernel::ExtrudeOutline(outer.curves, s.width);
    const auto hole = kernel::ExtrudeOutline(inner.curves, s.width + 2.0);
    if (!full || !hole) {
        return full ? hole : full;
    }
    const auto lowered = kernel::TranslateShape(hole.value, {0, 0, -1});
    return lowered ? Centered(KernelAdapter::Boolean(full.value, lowered.value, BooleanOp::Cut), s.width) : lowered;
}

/// A plate of a chain along X with a hole at both ends, from Z = 0 upwards.
Made ChainPlate(double pitch, double height, double hole, double sheet) {
    const double r = 0.5 * height;
    Loop loop;
    loop.To({0.0, -r});
    loop.To({pitch, -r});
    loop.Around({pitch, 0.0}, {pitch, r}, true);
    loop.To({0.0, r});
    loop.Around({}, {0.0, -r}, true);
    auto plate = kernel::ExtrudeOutline(loop.curves, sheet);
    for (const double x : {0.0, pitch}) {
        const auto drill = KernelAdapter::MakeCylinder(0.5 * hole, sheet + 2.0, {{x, 0, -1}, {0, 0, 1}});
        plate = plate && drill ? KernelAdapter::Boolean(plate.value, drill.value, BooleanOp::Cut) : (plate ? drill : plate);
    }
    return plate;
}

Made RollerChain(const DriveSpec& s, const Path& path, int links) {
    const auto& c = COf(s);
    if (s.simple) {
        return Band(path, 0.5 * c.plate, 0.5 * c.plate, 0.5 * WheelWidth(s, false) + 2.2 * c.sheet, 0.5 * WheelWidth(s, false) + 2.2 * c.sheet);
    }
    const double gap = 0.05 * c.sheet;
    const auto plate = ChainPlate(c.pitch, c.plate, c.pin, c.sheet);
    const auto full = KernelAdapter::MakeCylinder(0.5 * c.roller, c.inner - 2.0 * gap, {{0, 0, -0.5 * c.inner + gap}, {0, 0, 1}});
    const auto bore = KernelAdapter::MakeCylinder(0.5 * c.pin, c.inner + 2.0, {{0, 0, -0.5 * c.inner - 1.0}, {0, 0, 1}});
    if (!plate || !full || !bore) {
        return !plate ? plate : !full ? full : bore;
    }
    const auto roller = KernelAdapter::Boolean(full.value, bore.value, BooleanOp::Cut);
    const double half = 0.5 * c.inner + 2.0 * c.sheet + 2.0 * gap + 0.5 * (s.strands - 1) * c.strand + 0.4 * c.sheet;
    const auto pin = KernelAdapter::MakeCylinder(0.5 * c.pin - 0.01, 2.0 * half, {{0, 0, -half}, {0, 0, 1}});
    if (!roller || !pin) {
        return !roller ? roller : pin;
    }
    std::vector<Shape> parts;
    std::string error;
    const auto put = [&](const Shape& shape, const Vec2& at, double angle, double z) {
        const auto placed = kernel::PlaceOnFrame(shape, {{at.u, at.v, z}, {0, 0, 1}, {std::cos(angle), std::sin(angle), 0.0}});
        if (placed) {
            parts.push_back(placed.value);
        } else {
            error = placed.error;
        }
    };
    for (int i = 0; i < links && error.empty(); ++i) {
        const Vec2 at = path.At(i).at;
        const Vec2 next = path.At(i + 1).at;
        const double angle = std::atan2(next.v - at.v, next.u - at.u);
        put(pin.value, at, 0.0, 0.0);
        const double level = 0.5 * c.inner + (i % 2 == 0 ? 0.0 : c.sheet + gap);
        for (int strand = 0; strand < s.strands; ++strand) {
            const double z = (strand - 0.5 * (s.strands - 1)) * c.strand;
            put(roller.value, at, 0.0, z);
            put(plate.value, at, angle, z + level);
            put(plate.value, at, angle, z - level - c.sheet);
        }
    }
    return error.empty() ? kernel::MakeCompound(parts) : Made::Failure(error);
}

} // namespace

const std::vector<std::string>& DriveSizes(DriveKind kind) {
    static const auto v = NamesOf(kVBelts);
    static const auto t = NamesOf(kTimingBelts);
    static const auto c = NamesOf(kChains);
    return kind == DriveKind::VBelt ? v : kind == DriveKind::TimingBelt ? t : c;
}

Result<DriveFacts> DescribeDrive(const DriveSpec& spec) {
    const auto path = Plan(spec);
    if (!path) {
        return Result<DriveFacts>::Failure(path.error);
    }
    const auto& p = path.value;
    DriveFacts facts;
    facts.diameter = 2.0 * p.r1;
    facts.matingDiameter = 2.0 * p.r2;
    facts.outerDiameter = 2.0 * OuterRadius(spec, false, p.r1);
    facts.matingOuterDiameter = 2.0 * OuterRadius(spec, true, p.r2);
    facts.centerDistance = p.distance;
    facts.length = p.Steps() * p.step;
    facts.pitches = Rounds(spec, p);
    facts.ratio = p.n2 / p.n1;
    facts.wrap = 2.0 * std::min(p.Lean(), kPi - p.Lean()) / kDegree;
    facts.wheelWidth = WheelWidth(spec, false);
    const double smaller = std::min(facts.diameter, facts.matingDiameter);
    const int fewest = std::min(spec.teeth, spec.matingTeeth);
    switch (spec.kind) {
    case DriveKind::VBelt:
        if (smaller < VOf(spec).least) {
            facts.note = "The standard asks for a pulley of at least " + std::to_string(static_cast<int>(VOf(spec).least)) + " mm for this belt.";
        }
        break;
    case DriveKind::TimingBelt:
        if (fewest < TOf(spec).least) {
            facts.note = "This belt bends well around pulleys with at least " + std::to_string(TOf(spec).least) + " teeth.";
        }
        break;
    case DriveKind::Chain:
        facts.breakingLoad = 1000.0 * COf(spec).load * spec.strands;
        if (fewest < 17) {
            facts.note = "With fewer than 17 teeth the chain runs roughly.";
        }
        break;
    }
    if (facts.wrap < 120.0 && facts.note.empty()) {
        facts.note = "The belt or chain touches the small wheel on less than 120 degrees. Move the wheels apart.";
    }
    return Result<DriveFacts>::Success(std::move(facts));
}

Result<Shape> MakeDriveWheel(const DriveSpec& spec, bool second, const GearBody& body) {
    const auto plan = Plan(spec);
    if (!plan) {
        return Made::Failure(plan.error);
    }
    const auto& path = plan.value;
    // Where a tooth or roller of the belt lies on this wheel
    const double around = path.n2 * path.Lean() / kPi + path.Span() / path.step; // Up to the first wheel
    const double first = second ? 0.0 : std::ceil(around + kSame);
    const double turn = path.At(first).angle;
    auto wheel = spec.kind == DriveKind::VBelt      ? VPulley(spec, second ? spec.matingDiameter : spec.diameter)
                 : spec.kind == DriveKind::TimingBelt ? ToothedPulley(spec, second, turn)
                                                      : Sprocket(spec, second, turn);
    if (!wheel) {
        return wheel;
    }
    const double half = 0.5 * WheelWidth(spec, second);
    double top = half;
    if (body.hubDiameter > 0.0 && body.hubLength > 0.0) {
        top += body.hubLength;
        const auto hub = Disc(0.5 * body.hubDiameter, 0.0, top);
        wheel = hub ? kernel::UniteSolids({wheel.value, hub.value}) : hub;
    }
    const double radius = second ? path.r2 : path.r1;
    const double depth = spec.kind == DriveKind::VBelt ? VOf(spec).below : spec.kind == DriveKind::TimingBelt ? 2.0 * TOf(spec).tooth : COf(spec).roller;
    if (body.bore < 0.0 || 0.5 * body.bore >= radius - depth) {
        return Made::Failure("The bore is too wide for the wheel");
    }
    if (wheel && body.bore > 0.0) {
        const auto drill = Disc(0.5 * body.bore, -half - 1.0, top + 1.0);
        wheel = drill ? KernelAdapter::Boolean(wheel.value, drill.value, BooleanOp::Cut) : drill;
        if (wheel && body.keyway) {
            wheel = CutHubKeyway(wheel.value, body.bore, -half - 1.0, top + 1.0);
        }
    }
    return wheel && second ? kernel::TranslateShape(wheel.value, {path.distance, 0, 0}) : wheel;
}

Result<Shape> MakeBeltOrChain(const DriveSpec& spec) {
    const auto plan = Plan(spec);
    if (!plan) {
        return Made::Failure(plan.error);
    }
    const auto& path = plan.value;
    const int count = Rounds(spec, path);
    if (spec.kind == DriveKind::TimingBelt) {
        return ToothedBelt(spec, path, count);
    }
    if (spec.kind == DriveKind::Chain) {
        return RollerChain(spec, path, count);
    }
    const auto& v = VOf(spec);
    // The sides of a belt have 40 degrees, and it is as wide as the groove on the datum diameter.
    const double slope = std::tan(20.0 * kDegree);
    const double outside = 0.5 * (v.top - v.datum) / slope;
    const double inside = v.height - outside;
    const auto belt = Band(path, inside, outside, 0.5 * v.datum - inside * slope, 0.5 * v.top);
    if (!belt || spec.strands == 1) {
        return belt;
    }
    std::vector<Shape> belts;
    for (int i = 0; i < spec.strands; ++i) {
        const auto moved = kernel::TranslateShape(belt.value, {0, 0, (i - 0.5 * (spec.strands - 1)) * v.spacing});
        if (!moved) {
            return moved;
        }
        belts.push_back(moved.value);
    }
    return kernel::MakeCompound(belts);
}

} // namespace spark3d::generators
