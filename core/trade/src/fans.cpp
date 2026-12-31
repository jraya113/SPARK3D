// Guards and openings for fans in the usual sizes, and fan wheels.
#include "answers.hpp"
#include "vectors.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <numbers>

namespace spark3d::trade {

using kernel::Plane3;
using kernel::ProfileCurve;
using kernel::SketchCurveKind;
using kernel::Vec2;

namespace {

/// The frame of a fan and how far apart its screws are
struct FanSize {
    double frame, screws, hole;
};
constexpr std::array kFans{FanSize{40, 32, 3.4},    FanSize{50, 40, 4.5},   FanSize{60, 50, 4.5},     FanSize{70, 60, 4.5},   FanSize{80, 71.5, 4.5},
                           FanSize{92, 82.5, 4.5}, FanSize{120, 105, 4.5}, FanSize{140, 124.5, 4.5}, FanSize{200, 154, 4.5}};

/// From an answer such as "120 mm"
const FanSize& SizeOf(const std::string& answer) {
    const double frame = std::strtod(answer.c_str(), nullptr);
    const auto found = std::find_if(kFans.begin(), kFans.end(), [&](const auto& fan) { return fan.frame == frame; });
    if (found == kFans.end()) {
        throw TradeError("There is no usual fan of " + answer);
    }
    return *found;
}

double Degrees(double radians) { return radians * 180.0 / std::numbers::pi; }

void Screws(Outline& out, const FanSize& fan, Vec2 middle) {
    for (const double u : {-0.5, 0.5}) {
        for (const double v : {-0.5, 0.5}) {
            out.Circle({middle.u + u * fan.screws, middle.v + v * fan.screws}, fan.hole);
        }
    }
}

/// The gaps of a grille around the origin: rings of the width `bar`, on four spokes, around a disc
void Gaps(Outline& out, double opening, double gap, double bar) {
    constexpr int kSpokes = 4;
    const double outside = 0.5 * opening;
    const double disc = 0.2 * outside;
    const int rings = std::max(1, static_cast<int>(std::lround((outside - disc) / (gap + bar))));
    const double step = (outside - disc) / rings;
    if (step - bar < 1.0) {
        throw TradeError("The bars leave no gap for the air. Make them thinner, or the gaps wider");
    }
    for (int i = 0; i < rings; ++i) {
        const double inner = disc + i * step;
        const double outer = i + 1 == rings ? outside : inner + step - bar;
        const double half = Degrees(std::asin(std::min(0.9 * std::sin(std::numbers::pi / kSpokes), 0.5 * bar / inner)));
        for (int spoke = 0; spoke < kSpokes; ++spoke) {
            const double from = 45.0 + spoke * 360.0 / kSpokes;
            out.RingPiece(inner, outer, from + half, from + 360.0 / kSpokes - half);
        }
    }
}

/// The share of the opening that the air can use
double FreeShare(double opening, double gap, double bar) {
    Outline out;
    Gaps(out, opening, gap, bar);
    double area = 0.0;
    const auto& sketch = out.Sketch();
    const auto at = [&](int id) { return std::find_if(sketch.points.begin(), sketch.points.end(), [&](const auto& p) { return p.id == id; })->at; };
    for (std::size_t i = 0; i + 1 < sketch.curves.size(); i += 4) { // Each piece is an inner arc, an outer arc and two lines.
        const Vec2 a = at(sketch.curves[i].points[1]);
        const Vec2 b = at(sketch.curves[i].points[2]);
        const double inner = std::hypot(a.u, a.v);
        const Vec2 c = at(sketch.curves[i + 1].points[1]);
        const double outer = std::hypot(c.u, c.v);
        const double angle = std::acos(std::clamp((a.u * b.u + a.v * b.v) / (inner * inner), -1.0, 1.0));
        area += 0.5 * angle * (outer * outer - inner * inner);
    }
    return area / (0.25 * std::numbers::pi * opening * opening);
}

std::string Percent(double share) { return std::to_string(std::lround(100.0 * share)) + " %"; }

struct Wheel {
    std::string kind;
    double radius, hub, height, pitch, bore;
    int blades;
};

/// A blade is cut open at a distance from the axis. The outline has the shape of a thin wing.
Outline Wing(double chord, double thick, double angle) {
    const auto at = [&](double along, double up) {
        const double u = (0.5 - along) * chord; // The round edge goes first.
        return Vec2{u * std::cos(angle) - up * std::sin(angle), u * std::sin(angle) + up * std::cos(angle)};
    };
    const double bend = 0.05 * chord;
    ProfileCurve top{SketchCurveKind::Spline, {}, 0.0};
    ProfileCurve bottom = top;
    const std::array<double, 5> places{0.0, 0.12, 0.35, 0.7, 1.0};
    const std::array<double, 5> thickness{0.0, 0.7, 1.0, 0.65, 0.0};
    const std::array<double, 5> arch{0.0, 0.42, 0.91, 0.84, 0.0};
    for (std::size_t i = 0; i < places.size(); ++i) {
        top.points.push_back(at(places[i], bend * arch[i] + 0.5 * thick * thickness[i]));
    }
    for (std::size_t i = places.size(); i-- > 0;) {
        bottom.points.push_back(at(places[i], bend * arch[i] - 0.5 * thick * thickness[i]));
    }
    return Outline().Closed({top, bottom});
}

std::string AddWing(PartMaker& maker, const std::string& hub, const Wheel& w) {
    const bool isPropeller = w.kind == "Propeller";
    std::vector<std::pair<Plane3, Outline>> sections;
    for (const double share : {0.0, 0.35, 0.7, 1.0}) {
        const double inside = 0.6 * w.hub; // Begins in the hub
        const double radius = inside + share * (w.radius - inside);
        const double angle = std::atan(w.pitch / (2.0 * std::numbers::pi * radius));
        double chord = isPropeller ? w.radius * (0.16 + 0.35 * share * (1.0 - share) - 0.06 * share) : 0.75 * 2.0 * std::numbers::pi * radius / w.blades;
        chord = std::min({chord, 0.9 * w.radius, 0.9 * w.height / std::sin(angle)});
        const double thick = std::max(0.09 * chord, 1.0);
        sections.push_back({{{radius, 0.0, 0.5 * w.height}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}}, Wing(chord, thick, angle)});
    }
    return maker.AddLoft("Blade", hub, sections);
}

/// Blades that lean back stand on a disc and throw the air outwards.
void AddCurvedBlade(PartMaker& maker, const std::string& body, const Wheel& w, double disc) {
    constexpr double kThick = 1.6;
    constexpr double kLean = 50.0; // Degrees that a blade turns back on its way out
    const double from = 1.15 * w.hub;
    ProfileCurve front{SketchCurveKind::Spline, {}, 0.0};
    ProfileCurve back = front;
    for (int i = 0; i <= 4; ++i) {
        const double share = i / 4.0;
        const double radius = from + share * (0.98 * w.radius - from);
        const double angle = -kLean * std::numbers::pi / 180.0 * share;
        const double half = 0.5 * kThick / radius;
        front.points.push_back({radius * std::cos(angle - half), radius * std::sin(angle - half)});
        back.points.insert(back.points.begin(), {radius * std::cos(angle + half), radius * std::sin(angle + half)});
    }
    const ProfileCurve tip{SketchCurveKind::Line, {front.points.back(), back.points.front()}, 0.0};
    const ProfileCurve root{SketchCurveKind::Line, {back.points.back(), front.points.front()}, 0.0};
    maker.Add("Blade", body, LevelAt(disc), Outline().Closed({front, tip, back, root}), w.height - disc);
}

void MakeWheel(PartMaker& maker, const Wheel& w) {
    std::string body;
    std::string blade;
    if (w.kind == "Impeller") {
        const double disc = std::max(2.0, 0.02 * w.radius);
        body = maker.Extrude("Disc", LevelAt(0.0), Outline().Circle({}, 2.0 * w.radius), disc);
        maker.Add("Hub", body, LevelAt(disc), Outline().Circle({}, 2.0 * w.hub), w.height - disc);
        AddCurvedBlade(maker, body, w, disc);
        blade = maker.Session().ListFeatures().back().id;
    } else {
        body = maker.Extrude("Hub", LevelAt(0.0), Outline().Circle({}, 2.0 * w.hub), w.height);
        blade = AddWing(maker, body, w);
    }
    maker.Repeat("Blades", body, blade, w.blades);
    maker.Cut("Shaft hole", body, LevelAt(0.0), Outline().Circle({}, w.bore), w.height);
}

} // namespace

Design FanGuard(const Answers& answers, const ICommandSession& /*session*/) {
    const FanSize fan = SizeOf(answers.Text("size"));
    const double thick = answers.Number("thickness");
    const double gap = answers.Number("gap");
    const double bar = answers.Number("bar");
    const double opening = fan.frame - 3.0;
    const double share = FreeShare(opening, gap, bar);
    Part part;
    part.name = "Fan guard " + Mm(fan.frame);
    part.material = "PLA";
    part.appearance = "plastic_black";
    part.color = {0.16, 0.17, 0.18};
    part.make = [=](PartMaker& maker) {
        const auto body = maker.Extrude("Plate", LevelAt(0.0), Outline().Rectangle({}, fan.frame, fan.frame, 0.5 * (fan.frame - fan.screws)), thick);
        Outline holes;
        Gaps(holes, opening, gap, bar);
        maker.Cut("Grille", body, LevelAt(0.0), holes, thick);
        Outline screws;
        Screws(screws, fan, {});
        maker.Cut("Screw holes", body, LevelAt(0.0), screws, thick);
    };
    const std::string name = part.name;
    DesignMaker maker(name);
    maker.Place(std::move(part), name, LevelAt(0.0, 0.5 * fan.frame, 0.5 * fan.frame));
    return maker.Take("The air can use " + Percent(share) + " of the opening.");
}

Design FanOpening(const Answers& answers, const ICommandSession& session) {
    const FanSize fan = SizeOf(answers.Text("size"));
    const auto face = FlatFaceOf(session, answers.Face("face"));
    const double depth = answers.Number("depth");
    const bool hasGrille = answers.Yes("grille");
    const double gap = answers.Number("gap");
    const double bar = answers.Number("bar");
    const double right = answers.Number("right");
    const double up = answers.Number("up");
    if (std::abs(right) + 0.5 * fan.frame > 0.5 * face.width + 1.0e-6 || std::abs(up) + 0.5 * fan.frame > 0.5 * face.height + 1.0e-6) {
        throw TradeError("A fan of " + Mm(fan.frame) + " mm does not fit there. The face is " + Mm(face.width) + " x " + Mm(face.height) + " mm");
    }
    const double opening = fan.frame - 3.0;
    const double share = hasGrille ? FreeShare(opening, gap, bar) : 1.0;
    // Into the body. Its second direction runs the other way then.
    Plane3 into = face.plane;
    into.origin = into.origin + face.plane.xDir * right + Cross(face.plane.normal, face.plane.xDir) * up;
    into.normal = face.plane.normal * -1.0;
    Design design;
    design.name = "Fan opening " + Mm(fan.frame);
    design.isInPlace = true;
    design.change = [=](PartMaker& maker, const std::vector<std::string>& /*bodies*/) {
        Outline air;
        if (hasGrille) {
            Gaps(air, opening, gap, bar);
        } else {
            air.Circle({}, opening);
        }
        maker.Cut("Fan opening", face.body, into, air, depth);
        Outline screws;
        Screws(screws, fan, {});
        maker.Cut("Fan screws", face.body, into, screws, depth);
    };
    design.note = "The air can use " + Percent(share) + " of the opening. In a Cooling study, pick its wall as the place of the fan.";
    return design;
}

Design FanWheel(const Answers& answers, const ICommandSession& /*session*/) {
    const Wheel w{answers.Text("type"),         0.5 * answers.Number("diameter"), 0.5 * answers.Number("hub"), answers.Number("height"),
                  answers.Number("pitch"), answers.Number("bore"),           answers.Count("blades")};
    if (w.hub > 0.7 * w.radius) {
        throw TradeError("The hub leaves no room for the blades");
    }
    if (w.bore > 2.0 * w.hub - 2.0) {
        throw TradeError("The hole for the shaft is too large for the hub");
    }
    if (w.kind == "Impeller" && w.height < 5.0) {
        throw TradeError("An impeller is at least 5 mm high");
    }
    Part part;
    part.name = w.kind + " " + Mm(2.0 * w.radius);
    part.material = "PLA";
    part.appearance = "plastic_gray";
    part.color = {0.50, 0.55, 0.60};
    part.make = [w](PartMaker& maker) { MakeWheel(maker, w); };
    const std::string name = part.name;
    DesignMaker maker(name);
    maker.Place(std::move(part), name, LevelAt(0.0, w.radius, w.radius));
    return maker.Take(w.kind == "Impeller" ? "It turns against the lean of its blades." : "It turns to the left, seen from above, and blows down.");
}

} // namespace spark3d::trade
