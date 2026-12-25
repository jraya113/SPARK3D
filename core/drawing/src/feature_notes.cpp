#include "spark3d/drawing/feature_notes.hpp"

#include "spark3d/drawing/dimensions.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr double kInch = 25.4;
constexpr double kSame = 1.0e-3; // mm

struct UnifiedSize {
    double diameter; // Inches
    std::string_view name;
    double coarse; // Threads per inch
    double fine;
};

// ASME B1.1
constexpr std::array kUnified{
    UnifiedSize{0.086, "#2", 56, 64}, UnifiedSize{0.112, "#4", 40, 48}, UnifiedSize{0.125, "#5", 40, 44}, UnifiedSize{0.138, "#6", 32, 40},
    UnifiedSize{0.164, "#8", 32, 36}, UnifiedSize{0.190, "#10", 24, 32}, UnifiedSize{0.250, "1/4", 20, 28}, UnifiedSize{0.3125, "5/16", 18, 24},
    UnifiedSize{0.375, "3/8", 16, 24}, UnifiedSize{0.4375, "7/16", 14, 20}, UnifiedSize{0.500, "1/2", 13, 20}, UnifiedSize{0.5625, "9/16", 12, 18},
    UnifiedSize{0.625, "5/8", 11, 18}, UnifiedSize{0.750, "3/4", 10, 16}, UnifiedSize{0.875, "7/8", 9, 14}, UnifiedSize{1.000, "1", 8, 12},
    UnifiedSize{1.125, "1 1/8", 7, 12}, UnifiedSize{1.250, "1 1/4", 7, 12}, UnifiedSize{1.375, "1 3/8", 6, 12}, UnifiedSize{1.500, "1 1/2", 6, 12}};

/// The outside of the thread. A tap drill leaves one pitch, and the exact core a little more.
struct Outside {
    double least;
    double most;
};

Outside OutsideOf(double faceDiameter, bool isHole, const ModelThread& thread) {
    const double slack = 0.05 * thread.pitch;
    return isHole ? Outside{faceDiameter + thread.pitch - slack, faceDiameter + 1.0825 * thread.pitch + slack}
                           : Outside{faceDiameter - slack, faceDiameter + slack};
}

std::string DepthText(double depth, const std::string& number, DimensionStandard standard) {
    if (depth <= 0.0) {
        return standard == DimensionStandard::Asme ? "" : " THRU";
    }
    return standard == DimensionStandard::Asme ? " \u21a7" + number : " x " + number + " DEEP";
}

} // namespace

std::string ThreadName(double faceDiameter, bool isHole, const ModelThread& thread) {
    const auto [least, most] = OutsideOf(faceDiameter, isHole, thread);
    const std::string left = (thread.tolerance.empty() ? "" : "-" + thread.tolerance) + (thread.leftHanded ? thread.unified ? " LH" : "-LH" : "");
    if (thread.unified) {
        const double count = kInch / thread.pitch;
        const auto size = std::find_if(kUnified.begin(), kUnified.end(), [&, low = least, high = most](const UnifiedSize& each) {
            return each.diameter * kInch >= low && each.diameter * kInch <= high;
        });
        const std::string number = NumberText(count, 2);
        if (size == kUnified.end()) {
            return LengthNumber(0.5 * (least + most), kInch, 2, DimensionStandard::Asme) + "-" + number + " UN" + left;
        }
        const char* series = std::abs(count - size->coarse) < 0.05 ? " UNC" : std::abs(count - size->fine) < 0.05 ? " UNF" : " UN";
        return std::string(size->name) + "-" + number + series + left;
    }
    double outside = 0.5 * (least + most);
    for (const double step : {1.0, 0.5, 0.1}) { // The roundest size that fits
        const double round = std::ceil(least / step - 1.0e-6) * step;
        if (round <= most + 1.0e-6) {
            outside = round;
            break;
        }
    }
    return "M" + NumberText(outside, 2) + "x" + NumberText(thread.pitch, 2) + left;
}

std::vector<std::string> HoleTexts(const Hole& hole, double unit, DimensionStandard standard) {
    const auto number = [&](double value) { return LengthNumber(value, unit, 2, standard); };
    const bool isAsme = standard == DimensionStandard::Asme;
    std::vector<std::string> out;
    if (isAsme) { // With the signs for a depth, a counterbore and a countersink
        out.push_back("Ø" + number(hole.diameter) + (hole.depth > 0.0 ? " \u21a7" + number(hole.depth) : " THRU"));
        if (hole.boreDiameter > 0.0) {
            out.push_back("\u2334Ø" + number(hole.boreDiameter) + " \u21a7" + number(hole.boreDepth));
        }
        if (hole.sinkDiameter > 0.0) {
            out.push_back("\u2335Ø" + number(hole.sinkDiameter));
        }
    } else {
        out.push_back("Ø" + number(hole.diameter) + (hole.depth > 0.0 ? " x " + number(hole.depth) + " DEEP" : " THRU"));
        if (hole.boreDiameter > 0.0) {
            out.push_back("C'BORE Ø" + number(hole.boreDiameter) + " x " + number(hole.boreDepth));
        }
        if (hole.sinkDiameter > 0.0) {
            out.push_back("C'SINK Ø" + number(hole.sinkDiameter));
        }
    }
    if (!hole.thread.empty()) {
        out.push_back(hole.thread + DepthText(hole.threadDepth, number(hole.threadDepth), standard));
    }
    return out;
}

std::optional<std::string> HoleNoteText(const ViewGeometry& geometry, const Anchor& circle, double unit, DimensionStandard standard) {
    const SourceEdge* edge = geometry.Find(circle.body, circle.edge);
    if (!edge || (edge->kind != SourceEdge::Kind::Circle && edge->kind != SourceEdge::Kind::SideCircle)) {
        return std::nullopt;
    }
    if (edge->kind == SourceEdge::Kind::Circle) {
        const auto hole = std::find_if(geometry.holes.begin(), geometry.holes.end(), [&](const Hole& each) {
            const double widest = std::max({each.diameter, each.boreDiameter, each.sinkDiameter});
            return Distance(each.at, edge->center) < 2.0 * kSame && 2.0 * edge->radius <= widest + 2.0 * kSame;
        });
        if (hole != geometry.holes.end()) {
            std::string text = hole->count > 1 ? std::to_string(hole->count) + (standard == DimensionStandard::Asme ? "X " : "x ") : std::string();
            const auto lines = HoleTexts(*hole, unit, standard);
            for (std::size_t i = 0; i < lines.size(); ++i) {
                text += (i == 0 ? "" : "\n") + lines[i];
            }
            return text;
        }
    }
    const auto thread = std::find_if(geometry.threads.begin(), geometry.threads.end(), [&](const ViewThread& each) {
        const Vec2 way = Sub(edge->center, each.at);
        const double beside = each.along ? std::abs(Cross(*each.along, way)) : Length(way);
        return beside < 2.0 * kSame && std::abs(each.diameter - 2.0 * edge->radius) < 2.0 * kSame && each.body == circle.body;
    });
    if (thread == geometry.threads.end()) {
        return std::nullopt;
    }
    return thread->name + (thread->length > 0.0 && standard == DimensionStandard::Asme ? " X " : thread->length > 0.0 ? " x " : "") +
           (thread->length > 0.0 ? LengthNumber(thread->length, unit, 2, standard) : std::string());
}

std::optional<std::string> ChamferNoteText(const ViewGeometry& geometry, const Anchor& slanted, const Anchor& other, double unit,
                                           DimensionStandard standard, bool withCount) {
    const SourceEdge* edge = geometry.Find(slanted.body, slanted.edge);
    const SourceEdge* base = geometry.Find(other.body, other.edge);
    if (!edge || !base || edge->kind != SourceEdge::Kind::Line || base->kind != SourceEdge::Kind::Line) {
        return std::nullopt;
    }
    const Vec2 way = Sub(edge->end, edge->start);
    const Vec2 along = Unit(Sub(base->end, base->start));
    const double length = std::abs(Dot(way, along));
    const double rise = std::abs(Cross(way, along));
    if (length < kSame || rise < kSame) {
        return std::nullopt; // Parallel or at a right angle
    }
    // Equal ones in this view share the note. In a section, one chamfer around a round part shows on both sides.
    std::vector<const SourceEdge*> equal{edge};
    for (const auto& each : geometry.edges) {
        const Vec2 run = Sub(each.end, each.start);
        const bool isSame = each.visible && each.kind == SourceEdge::Kind::Line && std::abs(std::abs(Dot(run, along)) - length) < kSame &&
                            std::abs(std::abs(Cross(run, along)) - rise) < kSame && !IsSeam(geometry, each);
        if (isSame && geometry.cuts.empty() &&
            std::none_of(equal.begin(), equal.end(), [&](const SourceEdge* other) { return Distance(other->middle, each.middle) < kSame; })) {
            equal.push_back(&each);
        }
    }
    const std::string count = equal.size() < 2 || !withCount ? "" : std::to_string(equal.size()) + (standard == DimensionStandard::Asme ? "X " : "x ");
    return count + LengthNumber(length, unit, 2, standard) + (standard == DimensionStandard::Asme ? " X " : " x ") +
           NumberText(std::atan2(rise, length) * 180.0 / kPi, 1) + "°";
}

std::string BendText(const FlatBend& bend, double unit, DimensionStandard standard) {
    return (bend.up ? "UP " : "DOWN ") + NumberText(bend.angle, 1) + "° R" + LengthNumber(bend.radius, unit, 2, standard);
}

std::optional<std::string> BendNoteText(const ViewGeometry& geometry, const Anchor& line, double unit, DimensionStandard standard) {
    // The pieces of a bend line are called "<bend> 1/2" and so on.
    const auto space = line.edge.rfind(' ');
    const auto bend = std::find_if(geometry.bends.begin(), geometry.bends.end(), [&](const FlatBend& each) { return space != std::string::npos && each.id == line.edge.substr(0, space); });
    return bend == geometry.bends.end() || !geometry.Find(line.body, line.edge) ? std::nullopt : std::optional(BendText(*bend, unit, standard));
}

std::optional<std::string> PunchNoteText(const ViewGeometry& geometry, const Anchor& anchor, double unit, DimensionStandard standard) {
    const SourceEdge* edge = geometry.Find(anchor.body, anchor.edge);
    if (!edge || BendNoteText(geometry, anchor, unit, standard)) {
        return std::nullopt;
    }
    const FlatPunch* best = nullptr;
    double closest = 1.0e300;
    for (const auto& punch : geometry.punches) {
        for (const auto& place : punch.places) {
            const double far = Distance(edge->middle, place);
            const bool isInside = std::max({far, Distance(edge->start, place), Distance(edge->end, place)}) < punch.reach + 0.05;
            if (isInside && far < closest) {
                closest = far;
                best = &punch;
            }
        }
    }
    if (!best) {
        return std::nullopt;
    }
    const bool isAsme = standard == DimensionStandard::Asme;
    const auto number = [&](double value) { return LengthNumber(value, unit, 2, standard); };
    const std::string count = best->places.size() > 1 ? std::to_string(best->places.size()) + (isAsme ? "X " : "x ") : std::string();
    const std::string sides = number(best->length) + (isAsme ? " X " : " x ") + number(best->width);
    switch (best->kind) {
    case FlatPunch::Kind::Round: return count + "Ø" + number(best->length);
    case FlatPunch::Kind::Rectangle: return count + sides;
    case FlatPunch::Kind::Slot: return count + "SLOT " + sides;
    case FlatPunch::Kind::Dimple: return count + "DIMPLE Ø" + number(best->length) + (best->up ? " UP " : " DOWN ") + number(best->height);
    case FlatPunch::Kind::Outline: break;
    }
    return count + best->id;
}

std::optional<std::string> TextOf(const Note& note, const ViewGeometry& geometry, double unit, DimensionStandard standard) {
    std::optional<std::string> measured;
    if (note.kind == NoteKind::Hole && !note.anchors.empty()) {
        measured = HoleNoteText(geometry, note.anchors[0], unit, standard);
    } else if (note.kind == NoteKind::Chamfer && note.anchors.size() > 1) {
        const bool isFirst = note.text.starts_with(kMeasuredText); // Words before it may say already how many there are.
        measured = ChamferNoteText(geometry, note.anchors[0], note.anchors[1], unit, standard, isFirst);
    } else if (note.kind == NoteKind::Bend && !note.anchors.empty()) {
        measured = BendNoteText(geometry, note.anchors[0], unit, standard);
    } else if (note.kind == NoteKind::Punch && !note.anchors.empty()) {
        measured = PunchNoteText(geometry, note.anchors[0], unit, standard);
    } else if (note.kind == NoteKind::Text) {
        return note.text;
    }
    if (!measured) {
        return std::nullopt;
    }
    std::string text = note.text;
    const std::string_view mark = kMeasuredText;
    for (auto at = text.find(mark); at != std::string::npos; at = text.find(mark, at + measured->size())) {
        text.replace(at, mark.size(), *measured);
    }
    return text;
}

std::optional<Vec2> TipOf(const Note& note, const ViewGeometry& geometry, const Vec2& text) {
    const SourceEdge* edge = note.anchors.empty() ? nullptr : geometry.Find(note.anchors[0].body, note.anchors[0].edge);
    if (!edge) {
        return std::nullopt;
    }
    if (edge->kind == SourceEdge::Kind::Circle) { // The arrow points at the middle and ends at the rim.
        const Vec2 rim = Add(edge->center, Mul(Unit(Sub(text, edge->center)), edge->radius));
        return edge->sweep > 2.0 * kPi - 1.0e-6 ? rim : NearestOn(*edge, rim);
    }
    if (edge->kind == SourceEdge::Kind::SideCircle) {
        return Distance(edge->low, text) < Distance(edge->high, text) ? edge->low : edge->high;
    }
    return edge->middle;
}

} // namespace spark3d::drawing
