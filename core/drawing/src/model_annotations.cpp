#include "spark3d/drawing/model_annotations.hpp"

#include "glyphs.hpp"
#include "painter.hpp"
#include "vec.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace spark3d::drawing {

using namespace detail;

namespace {

constexpr double kFlat = 1.0e-4; // Sine of the angle that still counts as none

/// How a place on the model looks on the sheet. Nothing when the view cannot show it for a size.
std::optional<AnchorPlace> PlaceInView(const View& view, const ModelPlace& place) {
    const Vec3 toward = TowardViewer(view.frame);
    const Vec2 at = Project(view.frame, place.point);
    const double lean = Dot(place.direction, toward);
    const auto point = [&](const Vec2& p) {
        return AnchorPlace{AnchorPlace::Kind::Point, ToSheet(view, p), ToSheet(view, p), place.radius * view.scale};
    };
    if (place.kind == ModelPlace::Kind::Point || (place.kind == ModelPlace::Kind::Line && std::abs(lean) > 1.0 - kFlat)) {
        return point(at);
    }
    Vec2 along = Unit(Project(view.frame, place.direction));
    if (place.kind == ModelPlace::Kind::Plane) {
        if (std::abs(lean) > kFlat) {
            return std::nullopt; // Only a plane that is seen from its edge has a place.
        }
        along = Left(along);
    }
    double low = std::numeric_limits<double>::max();
    double high = std::numeric_limits<double>::lowest();
    for (const auto& p : place.outline) {
        const double reach = Dot(Sub(Project(view.frame, p), at), along);
        low = std::min(low, reach);
        high = std::max(high, reach);
    }
    if (high - low < 1.0e-6) {
        if (place.radius <= 0.0) {
            return point(at);
        }
        high = low + 1.0e-3; // A circle seen from the side
    }
    return AnchorPlace{AnchorPlace::Kind::Line, ToSheet(view, Add(at, Mul(along, low))), ToSheet(view, Add(at, Mul(along, high))),
                       place.radius * view.scale};
}

/// The place on `places` that is nearest to `at`, all on the sheet.
Vec2 NearestPlace(const std::vector<AnchorPlace>& places, const Vec2& at) {
    Vec2 best = places.front().from;
    for (const auto& place : places) {
        const Vec2 near = Closest(at, place.from, place.to);
        if (Distance(near, at) < Distance(best, at)) {
            best = near;
        }
    }
    return best;
}

/// `textScale` turns lengths on the sheet into the size that they have next to a text of the usual height.
bool DrawModelSize(Painter& paint, const View& view, const ModelAnnotation& annotation, const ModelSize& size, double textScale) {
    std::vector<AnchorPlace> places;
    for (const auto& place : size.places) {
        const auto shown = PlaceInView(view, place);
        if (!shown) {
            return false;
        }
        places.push_back(*shown);
    }
    Dimension text = size.text;
    const bool isRound = text.kind == DimensionKind::Radius || text.kind == DimensionKind::Diameter;
    if (places.size() != (isRound ? 1U : 2U)) {
        return false;
    }
    // The text keeps its distance from the part in relation to its height, whatever the scale of the view.
    // Leaders start inside the part, so in an enlarged view they stay as long as on the model, or the text would lie on the part.
    const Vec2 wanted = ToSheet(view, Project(view.frame, annotation.at));
    const Vec2 near = NearestPlace(places, wanted);
    const Vec2 at = Add(near, Mul(Sub(wanted, near), isRound ? std::max(1.0, textScale) : textScale));
    if (isRound && places[0].kind == AnchorPlace::Kind::Line) {
        // Seen from the side, the size goes across the round face at the end that is nearer to the text.
        const auto& axis = places[0];
        const Vec2 along = Unit(Sub(axis.to, axis.from));
        const Vec2 end = Distance(axis.from, at) < Distance(axis.to, at) ? axis.from : axis.to;
        const Vec2 across = Mul(Left(along), axis.radius);
        const bool whole = text.kind == DimensionKind::Diameter;
        const Vec2 low = whole ? Sub(end, across) : end;
        const Vec2 high = Add(end, across);
        text.kind = DimensionKind::Aligned;
        places = {{AnchorPlace::Kind::Point, low, low, 0.0}, {AnchorPlace::Kind::Point, high, high, 0.0}};
    }
    double value = size.value;
    if (text.kind == DimensionKind::Angle) {
        const auto angle = AngleAt(places[0], places[1], at);
        if (!angle) {
            return false;
        }
        value = *angle;
    }
    if (text.kind == DimensionKind::Aligned) {
        const auto isLine = [](const AnchorPlace& place) { return place.kind == AnchorPlace::Kind::Line; };
        if (std::none_of(places.begin(), places.end(), isLine) && Distance(places[0].from, places[1].from) < 1.0e-6) {
            return false; // One lies behind the other.
        }
    }
    DrawSize(paint, text, value, places, at);
    return true;
}

bool Draw(Painter& paint, const View& view, const ModelAnnotation& annotation) {
    const double textScale = kTextHeight / (annotation.textHeight * view.scale);
    if (const auto* size = std::get_if<ModelSize>(&annotation.content)) {
        return DrawModelSize(paint, view, annotation, *size, textScale);
    }
    const Vec2 tip = ToSheet(view, Project(view.frame, annotation.tip));
    const Vec2 wanted = ToSheet(view, Project(view.frame, annotation.at));
    const Vec2 at = Add(tip, Mul(Sub(wanted, tip), std::max(1.0, textScale)));
    if (const auto* sign = std::get_if<Sign>(&annotation.content)) {
        DrawSign(paint, tip, at, *sign, annotation.unit, annotation.standard);
        if (!annotation.count.empty()) {
            paint.Text(annotation.count, {at.u, at.v + 1.4 * kTextHeight}, kTextHeight);
        }
    } else {
        const auto& text = std::get<std::string>(annotation.content);
        DrawText(paint, annotation.standard == DimensionStandard::Asme ? WithSigns(text) : text, kTextHeight, at, tip);
    }
    return true;
}

} // namespace

Frame ReadableFrame(const Frame& frame, const Vec3& eye, const Vec3& up, const Frame& before) {
    constexpr double kUndecided = 0.05;
    const Vec3 toEye = Unit(eye);
    const Vec3 toRight = Unit(Cross(up, toEye));
    const Vec3 top = Cross(toEye, toRight);
    const double facing = Dot(TowardViewer(frame), toEye);
    const bool wasBehind = Dot(TowardViewer(before), TowardViewer(frame)) < 0.0;
    const bool isBehind = std::abs(facing) < kUndecided ? wasBehind : facing < 0.0;
    Frame out{isBehind ? Mul(frame.right, -1.0) : frame.right, frame.up};
    // A text that runs up the screen is read from the right, as on a drawing.
    const double reads = Dot(out.right, toRight) + 0.5 * Dot(out.right, top);
    const bool stays = std::abs(reads) < kUndecided && isBehind == wasBehind;
    if (stays ? Dot(before.up, frame.up) < 0.0 : reads < 0.0) {
        out = {Mul(out.right, -1.0), Mul(out.up, -1.0)};
    }
    return out;
}

SheetGraphics DrawAnnotation(const ModelAnnotation& annotation) {
    SheetGraphics out;
    View plane;
    plane.frame = annotation.frame;
    plane.scale = kTextHeight / annotation.textHeight;
    Painter paint(out, annotation.id);
    if (!Draw(paint, plane, annotation)) {
        out.lost.push_back(annotation.id);
    }
    return out;
}

std::optional<double> ShownValue(const ModelAnnotation& annotation) {
    const auto* size = std::get_if<ModelSize>(&annotation.content);
    if (!size || size->places.empty()) {
        return std::nullopt;
    }
    View plane;
    plane.frame = annotation.frame;
    std::vector<AnchorPlace> places;
    for (const auto& place : size->places) {
        const auto shown = PlaceInView(plane, place);
        if (!shown) {
            return std::nullopt;
        }
        places.push_back(*shown);
    }
    const auto kind = size->text.kind;
    if (kind == DimensionKind::Radius || kind == DimensionKind::Diameter) {
        // Between the two directions, a circle is an ellipse.
        const double lean = std::abs(Dot(size->places[0].direction, TowardViewer(plane.frame)));
        const bool square = size->places[0].kind == ModelPlace::Kind::Point || lean < kFlat || lean > 1.0 - kFlat;
        return square ? std::optional(places[0].radius * (kind == DimensionKind::Diameter ? 2.0 : 1.0)) : std::nullopt;
    }
    if (places.size() != 2) {
        return std::nullopt;
    }
    if (kind == DimensionKind::Angle) {
        return AngleAt(places[0], places[1], Project(plane.frame, annotation.at));
    }
    const auto isLine = [](const AnchorPlace& place) { return place.kind == AnchorPlace::Kind::Line; };
    if (isLine(places[0]) && isLine(places[1]) &&
        std::abs(Cross(Unit(Sub(places[0].to, places[0].from)), Unit(Sub(places[1].to, places[1].from)))) > kFlat) {
        return std::nullopt;
    }
    const Vec2 way = Sub(places[1].from, places[0].from);
    if (isLine(places[0]) || isLine(places[1])) {
        const auto& line = isLine(places[0]) ? places[0] : places[1];
        return std::abs(Cross(Unit(Sub(line.to, line.from)), way));
    }
    return Length(way);
}

bool FacesView(const ModelAnnotation& annotation, const View& view) {
    return !view.pictorial && view.kind != ViewKind::Detail &&
           Dot(TowardViewer(annotation.frame), TowardViewer(view.frame)) > 1.0 - kFlat;
}

void DrawAnnotations(const std::vector<ModelAnnotation>& annotations, const View& view, DimensionStandard standard, SheetGraphics& out) {
    Painter paint(out, view.id);
    for (auto annotation : annotations) {
        if (!annotation.isListedOnly && FacesView(annotation, view)) {
            annotation.standard = standard;
            if (auto* size = std::get_if<ModelSize>(&annotation.content)) {
                size->text.standard = standard;
            }
            Draw(paint, view, annotation);
        }
    }
}

} // namespace spark3d::drawing
