#include "spark3d/mbd/annotations.hpp"

#include "math.hpp"
#include "shown_size.hpp"
#include "size_places.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/mbd/hole_callout.hpp"
#include "spark3d/mbd/welds.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <set>

namespace spark3d::mbd {

using namespace math;

drawing::ModelAnnotation SizeToDraw(const Annotation& annotation, const Size& size, const PartFeatures& part) {
    drawing::ModelAnnotation out;
    out.id = annotation.id;
    out.frame = annotation.frame;
    out.tip = TipOf(annotation, part);
    out.at = Add(out.tip, annotation.offset);
    drawing::ModelSize shown;
    shown.places = PlacesOf(annotation, size.kind, part);
    auto& text = shown.text;
    text.prefix = CountText(OnEqualHoles(annotation, part)) + size.prefix;
    text.suffix = size.suffix;
    text.decimals = size.decimals;
    text.unit = part.Unit();
    const Feature* feature = annotation.on.empty() ? nullptr : part.Find(annotation.on[0]);
    const bool ball = feature && feature->shape == Feature::Shape::Sphere;
    switch (size.kind) {
    case SizeKind::Distance:
        text.kind = drawing::DimensionKind::Aligned;
        break;
    case SizeKind::Diameter:
        text.kind = drawing::DimensionKind::Diameter;
        text.prefix += ball ? "S\u00d8" : "\u00d8";
        break;
    case SizeKind::Radius:
        text.kind = drawing::DimensionKind::Radius;
        text.prefix += ball ? "SR" : "R";
        break;
    case SizeKind::Angle:
        text.kind = drawing::DimensionKind::Angle;
        text.suffix = "\u00b0" + text.suffix;
        break;
    }
    if (size.kind == SizeKind::Angle && feature && annotation.on.size() == 1 && shown.places.size() == 2) {
        // Beside a cone, its two sides make the other angle. So the text goes in front of its open end.
        const Vec3 open = Unit(Add(shown.places[0].direction, shown.places[1].direction));
        const Vec3 from = Sub(out.at, feature->tip);
        if (const double reach = Length(from); Dot(from, open) < reach * std::cos(feature->halfAngle)) {
            out.at = Add(feature->tip, Mul(open, reach));
        }
    }
    out.content = std::move(shown);
    return out;
}

namespace {

/// A size that is written with an arrow, because it has several lines, or because no line in its plane can show it.
void WriteOut(drawing::ModelAnnotation& shown, const drawing::Hole* hole, double unit, drawing::DimensionStandard standard) {
    const auto& drawn = std::get<drawing::ModelSize>(shown.content);
    auto text = drawn.text;
    std::vector<std::string> lines;
    if (hole) {
        lines = HoleLines(*hole, unit, standard);
        text.suffix = lines.front() + text.suffix;
        lines.erase(lines.begin());
    }
    std::string all = drawing::DimensionText(text, drawn.value);
    if (text.basic) {
        all = "[" + all + "]";
    }
    for (const auto& line : lines) {
        all += "\n" + line;
    }
    shown.standard = standard;
    shown.unit = unit;
    shown.content = std::move(all);
}

} // namespace

const Annotation* AnnotationSet::Find(int id) const {
    const auto it = std::find_if(items.begin(), items.end(), [id](const auto& item) { return item.id == id; });
    return it == items.end() ? nullptr : &*it;
}

Annotation* AnnotationSet::Find(int id) {
    return const_cast<Annotation*>(std::as_const(*this).Find(id));
}

std::string NextDatumLetter(const AnnotationSet& set) {
    std::set<std::string> used;
    for (const auto& item : set.items) {
        const auto* sign = std::get_if<drawing::Sign>(&item.content);
        if (const auto* datum = sign ? std::get_if<drawing::Datum>(sign) : nullptr) {
            used.insert(datum->letter);
        }
    }
    for (int i = 0;; ++i) {
        const std::string name = drawing::LetterAt(i);
        if (!used.contains(name)) {
            return name;
        }
    }
}

double SuggestTextHeight(const kernel::BoundingBox& box) {
    const double size = Length(Sub(box.max, box.min));
    double best = 3.5;
    double closest = std::numeric_limits<double>::max();
    for (const double height : {0.18, 0.25, 0.35, 0.5, 0.7, 1.0, 1.4, 2.0, 2.5, 3.5, 5.0, 7.0, 10.0, 14.0, 20.0, 35.0, 50.0, 70.0, 100.0, 200.0, 350.0}) {
        const double off = std::abs(std::log(height / (std::max(size, 1.0) / 40.0)));
        if (off < closest) {
            closest = off;
            best = height;
        }
    }
    return best;
}

Vec3 TipOf(const Annotation& annotation, const PartFeatures& part) {
    if (annotation.solid && annotation.solid->middle) {
        return *annotation.solid->middle;
    }
    if (annotation.on.empty()) {
        return annotation.tip;
    }
    const Vec3 tip = part.Nearest(annotation.on[0], annotation.tip);
    // The text of a distance stays in the middle.
    return annotation.on.size() == 2 ? Mul(Add(tip, part.Nearest(annotation.on[1], tip)), 0.5) : tip;
}

std::optional<double> Nominal(const Annotation& annotation, const PartFeatures& part) {
    const auto* size = std::get_if<Size>(&annotation.content);
    if (!size) {
        return std::nullopt;
    }
    if (const auto* cone = size->kind == SizeKind::Angle && annotation.on.size() == 1 ? part.Find(annotation.on[0]) : nullptr) {
        return cone->shape == Feature::Shape::Cone ? std::optional(2.0 * cone->halfAngle * 180.0 / kPi) : std::nullopt;
    }
    const auto places = PlacesOf(annotation, size->kind, part);
    if (places.empty()) {
        return std::nullopt;
    }
    switch (size->kind) {
    case SizeKind::Diameter:
    case SizeKind::Radius:
        if (places[0].radius <= 0.0) {
            return std::nullopt;
        }
        return places[0].radius * (size->kind == SizeKind::Diameter ? 2.0 : 1.0);
    case SizeKind::Distance:
        return DistanceBetween(places[0], places[1]);
    case SizeKind::Angle: {
        const auto angle = AngleBetween(places[0], places[1]);
        // The text can stand in the larger one of the two angles.
        return angle ? drawing::ShownValue(SizeToDraw(annotation, *size, part)).value_or(*angle) : angle;
    }
    }
    return std::nullopt;
}

std::string GeneralNote(const AnnotationSet& set, double unit) {
    if (set.general != GeneralTolerance::ByDecimals) {
        return GeneralToleranceText(set.general);
    }
    std::string out;
    const auto add = [&out](const std::string& what, const std::string& value) { out += (out.empty() ? "" : "; ") + what + " \u00b1" + value; };
    const bool isInch = unit > 1.0;
    const bool isAsme = set.standard == drawing::DimensionStandard::Asme;
    for (std::size_t i = 0; i < set.byDecimals.lengths.size(); ++i) {
        const double value = set.byDecimals.lengths[i];
        if (value > 0.0) {
            const std::string digits = i == 0 ? "" : "." + std::string(i, 'X');
            const std::string text = drawing::NumberText(value / unit, 5);
            add((isInch && i > 0 ? "" : "X") + digits, isInch && isAsme ? text.substr(text.starts_with("0.") ? 1 : 0) : text);
        }
    }
    if (set.byDecimals.angle > 0.0) {
        add("ANGLES", drawing::NumberText(set.byDecimals.angle, 3) + "\u00b0");
    }
    return out;
}

std::optional<Limits> LimitsOf(const Size& size, double nominal, const AnnotationSet& set, double unit) {
    switch (size.tolerance) {
    case SizeTolerance::General: {
        const auto general = set.general;
        auto off = size.kind == SizeKind::Angle ? GeneralAngle(general, 10.0) : GeneralLength(general, nominal);
        if (general == GeneralTolerance::ByDecimals) {
            const std::string number = drawing::LengthNumber(nominal, unit, size.decimals, set.standard);
            const auto point = number.find('.');
            const std::size_t digits = point == std::string::npos ? 0 : number.size() - point - 1;
            const auto& lengths = set.byDecimals.lengths;
            const double value = size.kind == SizeKind::Angle ? set.byDecimals.angle : digits < lengths.size() ? lengths[digits] : 0.0;
            off = value > 0.0 ? std::optional(value) : std::nullopt;
        }
        return off ? std::optional(Limits{*off, -*off}) : std::nullopt;
    }
    case SizeTolerance::Symmetric:
        return Limits{size.upper, -size.upper};
    case SizeTolerance::Deviation:
    case SizeTolerance::Limits:
        return Limits{size.upper, size.lower};
    case SizeTolerance::Fit: {
        const auto limits = FitLimits(size.fit, nominal);
        return limits ? std::optional(limits.value) : std::nullopt;
    }
    case SizeTolerance::Exact:
    case SizeTolerance::Reference:
        break;
    }
    return std::nullopt;
}

namespace {

/// A sign or a note
drawing::ModelAnnotation TextToDraw(const AnnotationSet& set, const Annotation& item, const PartFeatures& part, bool withHidden) {
    drawing::ModelAnnotation shown{item.id, item.frame, TipOf(item, part), {}, set.textHeight, {}};
    shown.at = Add(shown.tip, item.offset);
    shown.unit = part.Unit();
    shown.standard = set.standard;
    shown.isListedOnly = item.hidden && !withHidden;
    const auto* sign = std::get_if<drawing::Sign>(&item.content);
    if (!sign) {
        shown.content = std::get<Note>(item.content).text;
        return shown;
    }
    shown.content = *sign;
    if (std::holds_alternative<drawing::GeometricTolerance>(*sign)) {
        shown.count = CountText(item);
        shown.count.erase(shown.count.find_last_not_of(' ') + 1);
    }
    if (item.solid) {
        shown.weld = item.solid;
    } else if (const auto* weld = std::get_if<drawing::Weld>(sign); weld && item.on.size() == 2) {
        shown.weld = WeldOf(*weld, item.on, part);
    }
    return shown;
}

void AddTolerance(const AnnotationSet& set, const Size& size, double nominal, double unit, drawing::Dimension& text) {
    text.standard = set.standard;
    text.basic = size.tolerance == SizeTolerance::Exact;
    text.reference = size.tolerance == SizeTolerance::Reference;
    text.upper = size.upper;
    text.lower = size.lower;
    switch (size.tolerance) {
    case SizeTolerance::Symmetric:
        text.tolerance = drawing::ToleranceKind::Symmetric;
        break;
    case SizeTolerance::Deviation:
        text.tolerance = drawing::ToleranceKind::Deviation;
        break;
    case SizeTolerance::Limits:
        text.tolerance = drawing::ToleranceKind::Limits;
        break;
    case SizeTolerance::Fit:
        text.fit = size.fit;
        if (const auto limits = LimitsOf(size, nominal, set, unit)) {
            text.tolerance = drawing::ToleranceKind::Deviation;
            text.upper = limits->upper;
            text.lower = limits->lower;
            text.decimals = std::max(text.decimals, 3);
        }
        break;
    default:
        break;
    }
}

/// A size with its tolerance, or with a question mark when its faces no longer have it
drawing::ModelAnnotation WholeSizeToDraw(const AnnotationSet& set, const Annotation& item, const Size& size, const PartFeatures& part) {
    auto shown = SizeToDraw(item, size, part);
    shown.textHeight = set.textHeight;
    const auto nominal = Nominal(item, part);
    if (!nominal) {
        shown.content = std::string("?");
        return shown;
    }
    auto& drawn = std::get<drawing::ModelSize>(shown.content);
    drawn.value = *nominal;
    AddTolerance(set, size, *nominal, part.Unit(), drawn.text);
    const auto* hole = WholeHoleOf(item, part);
    if (const auto rim = RimOfHole(item, shown.at, part)) {
        // All is drawn in one plane, at the height of the text. The arrow would end inside the part at the height of the wall.
        const Vec3 toward = drawing::TowardViewer(shown.frame);
        shown.at = Add(shown.at, Mul(toward, Dot(Sub(*rim, shown.at), toward)));
        shown.tip = *rim;
    }
    if (hole || drawn.places.empty() || size.suffix.find('\n') != std::string::npos) {
        WriteOut(shown, hole, part.Unit(), set.standard);
    }
    return shown;
}

} // namespace

std::vector<drawing::ModelAnnotation> Shown(const AnnotationSet& set, const PartFeatures& part, bool withHidden) {
    std::vector<drawing::ModelAnnotation> out;
    for (const auto& item : set.items) {
        if (!item.hidden || withHidden || item.solid) {
            const auto* size = std::get_if<Size>(&item.content);
            out.push_back(size ? WholeSizeToDraw(set, item, *size, part) : TextToDraw(set, item, part, withHidden));
        }
    }
    return out;
}

const drawing::Hole* WholeHoleOf(const Annotation& annotation, const PartFeatures& part) {
    const auto* size = std::get_if<Size>(&annotation.content);
    return size && size->wholeHole && size->kind == SizeKind::Diameter && annotation.on.size() == 1 ? part.HoleAt(annotation.on[0]) : nullptr;
}

std::string CountText(const Annotation& annotation) {
    const auto* size = std::get_if<Size>(&annotation.content);
    const auto digits = size ? size->prefix.find_first_not_of("0123456789") : 0;
    const bool isCounted = size && digits != 0 && digits != std::string::npos && (size->prefix[digits] == 'x' || size->prefix[digits] == 'X');
    return annotation.also.empty() || isCounted ? std::string() : std::to_string(annotation.also.size() + 1) + "X ";
}

std::string Describe(const Annotation& annotation, const PartFeatures& part, drawing::DimensionStandard standard) {
    if (const auto* note = std::get_if<Note>(&annotation.content)) {
        return note->text.substr(0, note->text.find('\n'));
    }
    if (std::holds_alternative<Size>(annotation.content)) {
        AnnotationSet one;
        one.standard = standard;
        one.items.push_back(annotation);
        auto shown = Shown(one, part, true);
        if (auto* written = std::get_if<std::string>(&shown.front().content)) {
            std::replace(written->begin(), written->end(), '\n', ' ');
            return *written;
        }
        const auto* size = std::get_if<drawing::ModelSize>(&shown.front().content);
        const auto text = drawing::DimensionText(size->text, size->value);
        return size->text.basic ? "[" + text + "]" : text;
    }
    const auto& sign = std::get<drawing::Sign>(annotation.content);
    if (const auto* datum = std::get_if<drawing::Datum>(&sign)) {
        return datum->letter;
    }
    if (const auto* texture = std::get_if<drawing::SurfaceTexture>(&sign)) {
        return texture->value;
    }
    if (const auto* tolerance = std::get_if<drawing::GeometricTolerance>(&sign)) {
        const auto rowText = [&](const auto& row) {
            std::string text = (row.diameter ? "\u00d8" : "") + drawing::ToleranceNumber(row.value, part.Unit(), standard);
            for (const auto& datum : row.datums) {
                text += " | " + datum;
            }
            return text;
        };
        std::string text = CountText(annotation) + rowText(*tolerance);
        for (const auto& row : tolerance->more) {
            text += " / " + rowText(row);
        }
        return text;
    }
    if (const auto* weld = std::get_if<drawing::Weld>(&sign)) {
        const auto& side = weld->arrow ? *weld->arrow : *weld->other;
        return side.size + (side.length.empty() ? "" : " x " + side.length);
    }
    return {};
}

} // namespace spark3d::mbd
