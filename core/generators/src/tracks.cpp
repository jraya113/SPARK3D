#include "spark3d/generators/tracks.hpp"

#include "drive_outlines.hpp"
#include "spark3d/generators/keyways.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/outline_solids.hpp"
#include "spark3d/kernel/shape_groups.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::generators {

namespace {

using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::Result;
using kernel::Shape;
using kernel::Vec2;
using Made = Result<Shape>;

constexpr double kPi = std::numbers::pi;
constexpr double kLeastWall = 0.4; // Around a pin
constexpr double kBehind = 0.1;    // Between a link and the rim that carries it
constexpr int kMostLinks = 400;

/// Sizes of a link that follow from the spec. A link lies along X between its pins at 0 and at the pitch. The pins run
/// along Z, and its outer side points to +Y. In the middle is a window, through which the teeth of the wheels reach.
struct LinkSizes {
    double radius = 0.0; // Of the round ends
    double start = 0.0;  // Where its plate begins, so that the next link can turn
    double end = 0.0;
    double window = 0.0; // Half widths from here on
    double inner = 0.0;  // The arms at the first pin lie between the window and this
    double outer = 0.0;  // and those at the second pin from this to the side
    double side = 0.0;
};

LinkSizes SizesOf(const TrackSpec& s) {
    LinkSizes z;
    z.radius = 0.5 * s.thickness;
    z.start = z.radius + s.play;
    z.end = s.pitch - z.start;
    z.window = 0.5 * s.window;
    z.side = 0.5 * s.width;
    const double arm = 0.5 * (z.side - z.window - s.play);
    z.inner = z.window + arm;
    z.outer = z.inner + s.play;
    return z;
}

/// How far the middle of a link lies from the axis of a wheel.
double MiddleRadius(const TrackSpec& s, int teeth) { return ChainRadius(s.pitch, teeth) * std::cos(kPi / teeth); }
double TipRadius(const TrackSpec& s, int teeth) { return MiddleRadius(s, teeth) + 0.5 * s.thickness - s.play; }
double RimRadius(const TrackSpec& s, int teeth) { return MiddleRadius(s, teeth) - 0.5 * s.thickness - kBehind; }

std::string Problem(const TrackSpec& s) {
    if (s.pitch < 2.0 || s.pitch > 1000.0) {
        return "The links must be 2 to 1000 mm long";
    }
    if (s.teeth < 6 || s.matingTeeth < 6 || s.teeth > 120 || s.matingTeeth > 120) {
        return "The wheels need 6 to 120 teeth";
    }
    if (s.play <= 0.0 || s.pin <= 0.0 || s.window <= 0.0) {
        return "The pin, its play and the opening for the teeth need a size";
    }
    if (s.thickness < s.pin + s.play + 2.0 * kLeastWall) {
        return "The links are too thin for their pins";
    }
    const auto z = SizesOf(s);
    if (z.end - z.start < 0.2 * s.pitch) {
        return "The links are too thick for their length. Make them longer or thinner";
    }
    if (z.inner - z.window < 2.0 * kLeastWall) {
        return "The track is too narrow for the opening for the teeth";
    }
    if (0.5 * s.window <= 2.0 * s.play) {
        return "The opening is too narrow for the teeth";
    }
    if (s.pad != TrackPad::None && s.padHeight <= 0.0) {
        return "The pads need a height";
    }
    return {};
}

/// The closed line on which the pins lie: around both wheels, and straight between them.
class PinLine {
public:
    PinLine(double r1, double r2, double distance)
        : r1_(r1),
          r2_(r2),
          distance_(distance),
          lean_(std::acos((r1 - r2) / distance)),
          span_(distance * std::sin(lean_)) {}

    [[nodiscard]] double Length() const { return 2.0 * (r2_ * lean_ + r1_ * (kPi - lean_) + span_); }

    struct Place {
        Vec2 at{};
        double angle = 0.0; // Of the outer side
        int wheel = 0;      // 1 or 2, and 0 between them
    };
    /// `s` starts at the far end of the second wheel and runs counter-clockwise.
    [[nodiscard]] Place At(double s) const {
        s = std::fmod(s, Length());
        const double around2 = r2_ * lean_;
        const double around1 = 2.0 * r1_ * (kPi - lean_);
        const auto place = [](double x, double radius, double angle, double along, int wheel) {
            const Vec2 n = Polar(1.0, angle);
            return Place{{x + radius * n.u - along * n.v, radius * n.v + along * n.u}, angle, wheel};
        };
        if (s < around2) {
            return place(distance_, r2_, s / r2_, 0.0, 2);
        }
        s -= around2;
        if (s < span_) {
            return place(distance_, r2_, lean_, s, 0);
        }
        s -= span_;
        if (s < around1) {
            return place(0.0, r1_, lean_ + s / r1_, 0.0, 1);
        }
        s -= around1;
        if (s < span_) {
            return place(0.0, r1_, -lean_, s, 0);
        }
        return place(distance_, r2_, -lean_ + (s - span_) / r2_, 0.0, 2);
    }

    /// Where the next pin lies, which is `pitch` away as a straight line.
    [[nodiscard]] double Next(double s, double pitch) const {
        const Vec2 from = At(s).at;
        double low = s + 0.9 * pitch;
        double high = s + 1.1 * pitch; // Around a wheel with 6 teeth, the way is 5 % longer than the line.
        for (int i = 0; i < 50; ++i) {
            const double middle = 0.5 * (low + high);
            const Vec2 to = At(middle).at;
            (std::hypot(to.u - from.u, to.v - from.v) < pitch ? low : high) = middle;
        }
        return 0.5 * (low + high);
    }

private:
    double r1_, r2_, distance_, lean_, span_;
};

struct Layout {
    double distance = 0.0;
    std::vector<PinLine::Place> pins;
};

/// How many links go once around, with parts of a link.
double LinksAround(const PinLine& line, double pitch) {
    const double whole = line.Length();
    double at = 0.0;
    for (int i = 0; i <= kMostLinks; ++i) {
        const double next = line.Next(at, pitch);
        if (next >= whole) {
            return i + (whole - at) / (next - at);
        }
        at = next;
    }
    return kMostLinks + 1.0;
}

/// Changes the distance, so that whole links close the track.
Result<Layout> Plan(const TrackSpec& s) {
    using Out = Result<Layout>;
    if (auto problem = Problem(s); !problem.empty()) {
        return Out::Failure(std::move(problem));
    }
    const double r1 = ChainRadius(s.pitch, s.teeth);
    const double r2 = ChainRadius(s.pitch, s.matingTeeth);
    const double closest = TipRadius(s, s.teeth) + TipRadius(s, s.matingTeeth) + 1.0;
    if (s.centerDistance < closest) {
        return Out::Failure("The wheels are too close together. Their distance must be at least " +
                            std::to_string(static_cast<int>(std::ceil(closest))) + " mm");
    }
    const auto links = [&](double distance) { return LinksAround(PinLine(r1, r2, distance), s.pitch); };
    const double fewest = std::ceil(links(closest));
    const double wanted = std::max(fewest, std::round(links(s.centerDistance)));
    if (wanted > kMostLinks) {
        return Out::Failure("The track would have more than " + std::to_string(kMostLinks) + " links");
    }
    double low = closest;
    double high = s.centerDistance + 2.0 * s.pitch;
    for (int i = 0; i < 50; ++i) {
        const double middle = 0.5 * (low + high);
        (links(middle) < wanted ? low : high) = middle;
    }
    Layout layout;
    layout.distance = 0.5 * (low + high);
    const PinLine line(r1, r2, layout.distance);
    double at = 0.0;
    for (int i = 0; i < static_cast<int>(wanted); ++i) {
        layout.pins.push_back(line.At(at));
        at = line.Next(at, s.pitch);
    }
    return Out::Success(std::move(layout));
}

/// The pad seen from outside, along the track and across it.
std::vector<Vec2> PadOutline(const TrackSpec& s, const LinkSizes& z) {
    const double length = z.end - z.start;
    if (s.pad == TrackPad::Chevron) {
        const double bar = 0.45 * length;
        return {{z.start, -z.side}, {z.start + bar, -z.side}, {z.end, 0.0}, {z.start + bar, z.side}, {z.start, z.side}, {z.end - bar, 0.0}};
    }
    const double half = s.pad == TrackPad::Bar ? 0.2 * length : 0.5 * length;
    const double middle = 0.5 * s.pitch;
    return {{middle - half, -z.side}, {middle + half, -z.side}, {middle + half, z.side}, {middle - half, z.side}};
}

Made Cylinder(double diameter, double x, double half) {
    return KernelAdapter::MakeCylinder(0.5 * diameter, 2.0 * half, {{x, 0, -half}, {0, 0, 1}});
}

/// A link as LinkSizes describes it.
Made Link(const TrackSpec& s) {
    const auto z = SizesOf(s);
    const double r = z.radius;
    std::vector<Shape> pieces;
    std::string error;
    const auto add = [&](const Made& piece) {
        if (piece) {
            pieces.push_back(piece.value);
        } else {
            error = piece.error;
        }
    };
    const auto slab = [&](const Loop& outline, double from, double to) {
        const auto flat = kernel::ExtrudeOutline(outline.curves, to - from);
        for (const double bottom : {from, -to}) {
            add(flat ? kernel::TranslateShape(flat.value, {0, 0, bottom}) : flat);
        }
    };
    Loop first; // The arms at the first pin
    first.To({0.0, -r});
    first.To({z.end, -r});
    first.To({z.end, r});
    first.To({0.0, r});
    first.Around({}, {0.0, -r}, true);
    Loop second;
    second.To({z.start, -r});
    second.To({s.pitch, -r});
    second.Around({s.pitch, 0.0}, {s.pitch, r}, true);
    second.To({z.start, r});
    second.Close();
    Loop between;
    for (const Vec2& corner : {Vec2{z.start, -r}, Vec2{z.end, -r}, Vec2{z.end, r}, Vec2{z.start, r}}) {
        between.To(corner);
    }
    between.Close();
    add(Cylinder(s.thickness, 0.0, z.window));
    slab(first, z.window, z.inner);
    slab(between, z.inner, z.outer);
    slab(second, z.outer, z.side);
    if (s.pad != TrackPad::None) {
        const auto face = KernelAdapter::MakePolygonFace(PadOutline(s, z), {{0, r, 0}, {0, 1, 0}, {1, 0, 0}});
        add(face ? kernel::ExtrudeFaces(face.value, {0, s.padHeight, 0}) : face);
    }
    if (!error.empty()) {
        return Made::Failure(error);
    }
    auto link = kernel::UniteSolids(pieces);
    for (const double x : {0.0, s.pitch}) {
        const auto drill = Cylinder(s.pin + s.play, x, z.side + 1.0);
        link = link && drill ? KernelAdapter::Boolean(link.value, drill.value, BooleanOp::Cut) : (link ? drill : link);
    }
    return link;
}

/// The last parts that were made. The panel asks for the same ones for its preview and for its OK.
class LastParts {
public:
    struct Key {
        TrackSpec spec;
        int part = 0; // 0 is the track, 1 and 2 are the wheels
        GearBody body;

        bool operator==(const Key&) const = default;
    };

    template <typename Make>
    Made Get(const Key& key, const Make& make) {
        if (const auto known = Find(key)) {
            return Made::Success(*known);
        }
        auto made = make();
        if (made) {
            const std::scoped_lock lock(busy_);
            parts_.insert(parts_.begin(), {key, made.value});
            parts_.resize(std::min(parts_.size(), kMost));
        }
        return made;
    }

private:
    static constexpr std::size_t kMost = 6; // Two vehicles

    std::optional<Shape> Find(const Key& key) {
        const std::scoped_lock lock(busy_);
        const auto at = std::ranges::find(parts_, key, &std::pair<Key, Shape>::first);
        return at == parts_.end() ? std::nullopt : std::optional(at->second);
    }

    std::mutex busy_;
    std::vector<std::pair<Key, Shape>> parts_;
};

LastParts& Last() {
    static LastParts last;
    return last;
}

Made Wheel(const TrackSpec& spec, bool second, const GearBody& body) {
    const auto plan = Plan(spec);
    if (!plan) {
        return Made::Failure(plan.error);
    }
    const int teeth = second ? spec.matingTeeth : spec.teeth;
    const auto& pins = plan.value.pins;
    const auto seated = std::find_if(pins.begin(), pins.end(), [&](const auto& pin) { return pin.wheel == (second ? 2 : 1); });
    const auto outline = SprocketOutline(spec.pitch, spec.thickness, teeth, TipRadius(spec, teeth), seated == pins.end() ? 0.0 : seated->angle);
    if (!outline) {
        return Made::Failure("The wheels need more teeth or thicker links");
    }
    const double rim = RimRadius(spec, teeth);
    if (body.bore < 0.0 || 0.5 * body.bore >= rim - 1.0) {
        return Made::Failure("The bore is too wide for the wheel");
    }
    const double tooth = spec.window - 2.0 * spec.play;
    const double half = 0.5 * spec.width;
    const auto flat = kernel::ExtrudeOutline(outline.value, tooth);
    const auto disc = flat ? kernel::TranslateShape(flat.value, {0, 0, -0.5 * tooth}) : flat;
    const auto drum = Cylinder(2.0 * rim, 0.0, half);
    if (!disc || !drum) {
        return disc ? drum : disc;
    }
    std::vector<Shape> pieces{drum.value, disc.value};
    double top = half;
    if (body.hubDiameter > 0.0 && body.hubLength > 0.0) {
        top += body.hubLength;
        const auto hub = KernelAdapter::MakeCylinder(0.5 * body.hubDiameter, top, {{0, 0, 0}, {0, 0, 1}});
        if (!hub) {
            return hub;
        }
        pieces.push_back(hub.value);
    }
    auto wheel = kernel::UniteSolids(pieces);
    if (wheel && body.bore > 0.0) {
        const auto drill = Cylinder(body.bore, 0.0, top + 1.0);
        wheel = drill ? KernelAdapter::Boolean(wheel.value, drill.value, BooleanOp::Cut) : drill;
        if (wheel && body.keyway) {
            wheel = CutHubKeyway(wheel.value, body.bore, -half - 1.0, top + 1.0);
        }
    }
    return wheel && second ? kernel::TranslateShape(wheel.value, {plan.value.distance, 0, 0}) : wheel;
}

Made Track(const TrackSpec& spec) {
    const auto plan = Plan(spec);
    if (!plan) {
        return Made::Failure(plan.error);
    }
    const auto link = Link(spec);
    const auto pin = Cylinder(spec.pin, 0.0, 0.5 * spec.width);
    if (!link || !pin) {
        return link ? pin : link;
    }
    const auto& pins = plan.value.pins;
    std::vector<Shape> parts;
    for (std::size_t i = 0; i < pins.size(); ++i) {
        // The pins run counter-clockwise. Seen back along them, the outer side is at the left.
        const Vec2 to = pins[i].at;
        const Vec2 from = pins[(i + 1) % pins.size()].at;
        for (const auto* part : {&link.value, &pin.value}) {
            const auto placed = kernel::PlaceCopy(*part, {{from.u, from.v, 0}, {0, 0, 1}, {to.u - from.u, to.v - from.v, 0}});
            if (!placed) {
                return placed;
            }
            parts.push_back(placed.value);
        }
    }
    return kernel::GroupCopies(parts);
}

} // namespace

Result<TrackFacts> DescribeTrack(const TrackSpec& spec) {
    const auto plan = Plan(spec);
    if (!plan) {
        return Result<TrackFacts>::Failure(plan.error);
    }
    const double pad = spec.pad == TrackPad::None ? 0.0 : spec.padHeight;
    TrackFacts facts;
    facts.diameter = 2.0 * ChainRadius(spec.pitch, spec.teeth);
    facts.matingDiameter = 2.0 * ChainRadius(spec.pitch, spec.matingTeeth);
    facts.driveDiameter = spec.teeth * spec.pitch / kPi;
    facts.height = std::max(facts.diameter, facts.matingDiameter) + spec.thickness + 2.0 * pad;
    facts.centerDistance = plan.value.distance;
    const double rise = 0.5 * (facts.diameter - facts.matingDiameter);
    facts.groundLength = std::sqrt(facts.centerDistance * facts.centerDistance - rise * rise);
    facts.links = static_cast<int>(plan.value.pins.size());
    facts.length = facts.links * spec.pitch;
    return Result<TrackFacts>::Success(facts);
}

Result<Shape> MakeTrackWheel(const TrackSpec& spec, bool second, const GearBody& body) {
    return Last().Get({spec, second ? 2 : 1, body}, [&]() { return Wheel(spec, second, body); });
}

Result<Shape> MakeTrack(const TrackSpec& spec) {
    return Last().Get({spec, 0, {}}, [&]() { return Track(spec); });
}

Result<Shape> MakeTrackLink(const TrackSpec& spec) {
    if (const auto problem = Problem(spec); !problem.empty()) {
        return Made::Failure(problem);
    }
    const auto link = Link(spec);
    return link ? kernel::PlaceOnFrame(link.value, {{0, 0, 0.5 * spec.thickness}, {0, -1, 0}, {1, 0, 0}}) : link;
}

Result<Shape> MakeTrackPin(const TrackSpec& spec) {
    if (const auto problem = Problem(spec); !problem.empty()) {
        return Made::Failure(problem);
    }
    return KernelAdapter::MakeCylinder(0.5 * spec.pin, spec.width, {{-spec.thickness - spec.pin, -0.5 * spec.width, 0.5 * spec.pin}, {0, 1, 0}});
}

} // namespace spark3d::generators
