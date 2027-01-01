#include "spark3d/mbd/annotations.hpp"

#include "math.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/mbd/welds.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <set>
#include <stdexcept>

namespace spark3d::mbd {

using namespace math;
using nlohmann::json;

namespace {

template <typename Enum>
struct NamedValue {
    Enum value;
    const char* name;
};

// These names are in saved files. Add new ones, but never change or reuse an existing one.
constexpr std::array kSizeKinds{
    NamedValue<SizeKind>{SizeKind::Distance, "distance"}, NamedValue<SizeKind>{SizeKind::Diameter, "diameter"},
    NamedValue<SizeKind>{SizeKind::Radius, "radius"}, NamedValue<SizeKind>{SizeKind::Angle, "angle"}};
constexpr std::array kTolerances{
    NamedValue<SizeTolerance>{SizeTolerance::General, "general"}, NamedValue<SizeTolerance>{SizeTolerance::Symmetric, "symmetric"},
    NamedValue<SizeTolerance>{SizeTolerance::Deviation, "deviation"}, NamedValue<SizeTolerance>{SizeTolerance::Limits, "limits"},
    NamedValue<SizeTolerance>{SizeTolerance::Fit, "fit"}, NamedValue<SizeTolerance>{SizeTolerance::Exact, "exact"},
    NamedValue<SizeTolerance>{SizeTolerance::Reference, "reference"}};
constexpr std::array kStandards{
    NamedValue<drawing::DimensionStandard>{drawing::DimensionStandard::Asme, "asme"}, NamedValue<drawing::DimensionStandard>{drawing::DimensionStandard::Iso, "iso"}};
constexpr int kVersion = 1;

template <typename Table, typename Enum>
const char* NameOf(const Table& table, Enum value) {
    return std::find_if(table.begin(), table.end(), [&](const auto& entry) { return entry.value == value; })->name;
}

template <typename Table>
auto ValueOf(const Table& table, const json& j) {
    const auto name = j.get<std::string>();
    const auto it = std::find_if(table.begin(), table.end(), [&](const auto& entry) { return name == entry.name; });
    if (it == table.end()) {
        throw std::runtime_error("unknown name " + name);
    }
    return it->value;
}

json ToJson(const Vec3& p) { return json::array({p.x, p.y, p.z}); }
double Number(const json& j) {
    const double value = j.get<double>();
    if (!std::isfinite(value)) {
        throw std::runtime_error("a number is out of range");
    }
    return value;
}
Vec3 Vec3From(const json& j) { return {Number(j.at(0)), Number(j.at(1)), Number(j.at(2))}; }

/// The place of a face or edge for a size. Nothing for surfaces without one.
std::optional<drawing::ModelPlace> PlaceOf(const Feature& feature) {
    using Kind = drawing::ModelPlace::Kind;
    using Shape = Feature::Shape;
    drawing::ModelPlace out{Kind::Line, feature.point, feature.direction, feature.radius, feature.outline};
    switch (feature.shape) {
    case Shape::Plane:
        out.kind = Kind::Plane;
        return out;
    case Shape::Cylinder:
    case Shape::Cone:
    case Shape::StraightEdge:
    case Shape::RoundEdge:
        return out;
    case Shape::Sphere:
    case Shape::Torus:
        out.kind = Kind::Point;
        return out;
    case Shape::Other:
        break;
    }
    return std::nullopt;
}

std::vector<drawing::ModelPlace> PlacesOf(const Annotation& annotation, SizeKind kind, const PartFeatures& part) {
    std::vector<drawing::ModelPlace> out;
    for (const auto& reference : annotation.on) {
        const Feature* feature = part.Find(reference);
        const auto place = feature ? PlaceOf(*feature) : std::nullopt;
        if (!place) {
            return {};
        }
        out.push_back(*place);
    }
    const bool isRound = kind == SizeKind::Diameter || kind == SizeKind::Radius;
    if (kind == SizeKind::Distance && out.size() == 1) { // The length of an edge
        if (part.Find(annotation.on[0])->shape != Feature::Shape::StraightEdge || out[0].outline.empty()) {
            return {};
        }
        const auto ends = out[0].outline;
        out = {{drawing::ModelPlace::Kind::Point, ends.front(), {}, 0.0, {}}, {drawing::ModelPlace::Kind::Point, ends.back(), {}, 0.0, {}}};
    }
    return out.size() == (isRound ? 1U : 2U) ? out : std::vector<drawing::ModelPlace>{};
}

std::optional<double> DistanceBetween(const drawing::ModelPlace& a, const drawing::ModelPlace& b) {
    using Kind = drawing::ModelPlace::Kind;
    if (b.kind == Kind::Plane && a.kind != Kind::Plane) {
        return DistanceBetween(b, a);
    }
    if (a.kind == Kind::Plane) {
        const bool fits = b.kind == Kind::Point || (b.kind == Kind::Plane ? Parallel(a.direction, b.direction) : Square(a.direction, b.direction));
        return fits ? std::optional(std::abs(Dot(Sub(b.point, a.point), a.direction))) : std::nullopt;
    }
    if (a.kind == Kind::Line && b.kind == Kind::Line) {
        return Parallel(a.direction, b.direction) ? std::optional(FromAxis(b.point, a.point, a.direction)) : std::nullopt;
    }
    if (a.kind == Kind::Line || b.kind == Kind::Line) {
        const auto& line = a.kind == Kind::Line ? a : b;
        return FromAxis(a.kind == Kind::Line ? b.point : a.point, line.point, line.direction);
    }
    return Length(Sub(b.point, a.point));
}

/// Between 0 and 180 degrees, before the place of the text decides which of the angles is meant.
std::optional<double> AngleBetween(const drawing::ModelPlace& a, const drawing::ModelPlace& b) {
    using Kind = drawing::ModelPlace::Kind;
    if (a.kind == Kind::Point || b.kind == Kind::Point || Parallel(a.direction, b.direction)) {
        // A plane and an axis with parallel directions are square to each other, which is no angle to write.
        return std::nullopt;
    }
    if (a.kind != b.kind && Square(a.direction, b.direction)) {
        return std::nullopt;
    }
    return std::acos(std::clamp(std::abs(Dot(a.direction, b.direction)), 0.0, 1.0)) * 180.0 / kPi;
}

drawing::ModelAnnotation SizeToDraw(const Annotation& annotation, const Size& size, const PartFeatures& part) {
    drawing::ModelAnnotation out;
    out.id = annotation.id;
    out.frame = annotation.frame;
    out.tip = TipOf(annotation, part);
    out.at = Add(out.tip, annotation.offset);
    drawing::ModelSize shown;
    shown.places = PlacesOf(annotation, size.kind, part);
    auto& text = shown.text;
    text.prefix = size.prefix;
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
    out.content = std::move(shown);
    return out;
}

} // namespace

const Annotation* AnnotationSet::Find(int id) const {
    const auto it = std::find_if(items.begin(), items.end(), [id](const auto& item) { return item.id == id; });
    return it == items.end() ? nullptr : &*it;
}

Annotation* AnnotationSet::Find(int id) {
    return const_cast<Annotation*>(std::as_const(*this).Find(id));
}

std::string Serialize(const AnnotationSet& set) {
    json items = json::array();
    for (const auto& item : set.items) {
        json on = json::array();
        for (const auto& reference : item.on) {
            on.push_back({{"body", reference.body}, {reference.edge ? "edge" : "face", reference.item}});
        }
        json j{{"id", item.id}, {"on", on}, {"right", ToJson(item.frame.right)}, {"up", ToJson(item.frame.up)}, {"tip", ToJson(item.tip)}, {"offset", ToJson(item.offset)}, {"hidden", item.hidden}};
        if (const auto* size = std::get_if<Size>(&item.content)) {
            j["size"] = {{"kind", NameOf(kSizeKinds, size->kind)}, {"tolerance", NameOf(kTolerances, size->tolerance)}, {"upper", size->upper}, {"lower", size->lower}, {"fit", size->fit}, {"decimals", size->decimals}, {"prefix", size->prefix}, {"suffix", size->suffix}};
        } else if (const auto* sign = std::get_if<drawing::Sign>(&item.content)) {
            j["sign"] = json::parse(drawing::SerializeSign(*sign));
        } else {
            j["note"] = std::get<Note>(item.content).text;
        }
        if (!item.weld.empty()) {
            j["weld"] = item.weld;
        }
        items.push_back(std::move(j));
    }
    json out{{"version", kVersion}, {"nextId", set.nextId}, {"textHeight", set.textHeight}, {"general", GeneralToleranceKey(set.general)}, {"shown", set.shown}, {"items", items}};
    out["standard"] = NameOf(kStandards, set.standard);
    if (set.byDecimals != DecimalTolerances{}) {
        out["byDecimals"] = {{"lengths", set.byDecimals.lengths}, {"angle", set.byDecimals.angle}};
    }
    return out.dump(-1, ' ', false, json::error_handler_t::replace);
}

kernel::Result<AnnotationSet> Parse(std::string_view text) {
    using Out = kernel::Result<AnnotationSet>;
    AnnotationSet set;
    if (text.empty()) {
        return Out::Success(std::move(set));
    }
    try {
        const json j = json::parse(text);
        if (package::WholeNumber(j.at("version")) > kVersion) {
            return Out::Failure("The annotations were made by a newer version of SPARK3D");
        }
        set.nextId = package::WholeNumber(j.at("nextId"));
        set.textHeight = Number(j.at("textHeight"));
        if (!(set.textHeight > 0.0)) {
            throw std::runtime_error("the text height is not positive");
        }
        set.shown = j.value("shown", true);
        const auto general = j.at("general").get<std::string>();
        const auto known = std::find_if(kGeneralTolerances.begin(), kGeneralTolerances.end(), [&](auto value) { return general == GeneralToleranceKey(value); });
        if (known == kGeneralTolerances.end()) {
            throw std::runtime_error("unknown name " + general);
        }
        set.general = *known;
        // Annotations from before there was a choice keep their look.
        const auto standard = j.find("standard");
        set.standard = standard == j.end() ? drawing::DimensionStandard::Iso : ValueOf(kStandards, *standard);
        if (const auto rows = j.find("byDecimals"); rows != j.end()) {
            for (std::size_t i = 0; i < set.byDecimals.lengths.size(); ++i) {
                set.byDecimals.lengths[i] = std::max(0.0, Number(rows->at("lengths").at(i)));
            }
            set.byDecimals.angle = std::max(0.0, Number(rows->at("angle")));
        }
        std::set<int> ids;
        for (const auto& i : j.at("items")) {
            Annotation item;
            item.id = package::WholeNumber(i.at("id"));
            if (item.id <= 0 || item.id >= set.nextId || !ids.insert(item.id).second) {
                throw std::runtime_error("an ID is used twice");
            }
            for (const auto& on : i.at("on")) {
                const bool edge = on.contains("edge");
                item.on.push_back({on.at("body").get<std::string>(), on.at(edge ? "edge" : "face").get<std::string>(), edge});
            }
            item.frame = {Unit(Vec3From(i.at("right"))), Unit(Vec3From(i.at("up")))};
            item.tip = Vec3From(i.at("tip"));
            item.offset = Vec3From(i.at("offset"));
            item.hidden = i.at("hidden").get<bool>();
            if (const auto size = i.find("size"); size != i.end()) {
                item.content = Size{ValueOf(kSizeKinds, size->at("kind")), ValueOf(kTolerances, size->at("tolerance")),
                                    Number(size->at("upper")), Number(size->at("lower")), size->at("fit").get<std::string>(),
                                    std::clamp(package::WholeNumber(size->at("decimals")), 0, 6), size->at("prefix").get<std::string>(),
                                    size->at("suffix").get<std::string>()};
            } else if (const auto sign = i.find("sign"); sign != i.end()) {
                auto parsed = drawing::ParseSign(sign->dump());
                if (!parsed) {
                    throw std::runtime_error(parsed.error);
                }
                item.content = std::move(parsed.value);
            } else {
                item.content = Note{i.at("note").get<std::string>()};
            }
            item.weld = i.value("weld", std::string());
            set.items.push_back(std::move(item));
        }
        return Out::Success(std::move(set));
    } catch (const std::exception& ex) {
        return Out::Failure(std::string("The annotations are damaged: ") + ex.what());
    }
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

std::vector<SizeKind> PossibleSizes(const std::vector<Reference>& on, const PartFeatures& part) {
    using Shape = Feature::Shape;
    if (on.empty() || on.size() > 2) {
        return {};
    }
    std::vector<const Feature*> features;
    for (const auto& reference : on) {
        features.push_back(part.Find(reference));
        if (!features.back()) {
            return {};
        }
    }
    if (on.size() == 1) {
        const auto& feature = *features[0];
        switch (feature.shape) {
        case Shape::Cylinder:
        case Shape::RoundEdge:
            // Half a circle or more has a diameter.
            return feature.sweep > kPi - 1.0e-6 ? std::vector{SizeKind::Diameter, SizeKind::Radius} : std::vector{SizeKind::Radius, SizeKind::Diameter};
        case Shape::Sphere:
            return {SizeKind::Diameter, SizeKind::Radius};
        case Shape::StraightEdge:
            return {SizeKind::Distance};
        default:
            return {};
        }
    }
    const auto a = PlaceOf(*features[0]);
    const auto b = PlaceOf(*features[1]);
    if (!a || !b) {
        return {};
    }
    std::vector<SizeKind> out;
    if (DistanceBetween(*a, *b).value_or(0.0) > 1.0e-6) {
        out.push_back(SizeKind::Distance);
    }
    if (AngleBetween(*a, *b)) {
        out.push_back(SizeKind::Angle);
    }
    return out;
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

drawing::Frame ChooseFrame(const Annotation& annotation, const PartFeatures& part, const Sight& sight) {
    const auto* size = std::get_if<Size>(&annotation.content);
    std::vector<Vec3> ways{{1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}};
    std::vector<const Feature*> features;
    for (const auto& reference : annotation.on) {
        if (const Feature* feature = part.Find(reference)) {
            features.push_back(feature);
            if (feature->shape != Feature::Shape::Other && Length(feature->direction) > 0.5) {
                ways.push_back(feature->direction);
                for (std::size_t i = 0; i < 3; ++i) {
                    if (!Parallel(ways[i], feature->direction)) {
                        ways.push_back(Unit(Cross(ways[i], feature->direction)));
                    }
                }
            }
        }
    }
    if (features.size() == 2) {
        const Vec3 between = Sub(features[1]->point, features[0]->point);
        if (size && Length(between) > 1.0e-6) { // Two axes lie in a plane of their own.
            for (std::size_t i = 0; i < 2; ++i) {
                if (!Parallel(Unit(between), features[i]->direction)) {
                    ways.push_back(Unit(Cross(between, features[i]->direction)));
                }
            }
        }
        if (!Parallel(features[0]->direction, features[1]->direction)) {
            ways.push_back(Unit(Cross(features[0]->direction, features[1]->direction)));
        }
    }
    // The camera may point its up direction anywhere above the view, so take the part that lies in the view.
    const Vec3 inView = Sub(sight.up, Mul(sight.toward, Dot(sight.up, sight.toward)));
    const Vec3 sightUp = Length(inView) > 1.0e-6 ? Unit(inView) : sight.up;
    const Vec3 sightRight = Cross(sightUp, sight.toward);
    const auto upFor = [&](const Vec3& toward) {
        Vec3 best{};
        double most = -2.0;
        for (const auto& way : ways) {
            for (const double side : {1.0, -1.0}) {
                const double score = side * (Dot(way, sightUp) + 0.1 * Dot(way, sightRight)) - // Upright texts read along it, and so to the right
                                     (&way < ways.data() + 3 ? 0.0 : 0.05);
                if (Square(way, toward) && score > most) {
                    most = score;
                    best = Mul(way, side);
                }
            }
        }
        return most > -2.0 ? best : Unit(Cross(toward, std::abs(toward.x) < 0.9 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0}));
    };
    const auto nominal = Nominal(annotation, part);
    std::optional<drawing::Frame> best;
    double most = -10.0;
    for (const auto& way : ways) {
        for (const double side : {1.0, -1.0}) {
            const Vec3 toward = Mul(way, side);
            double score = Dot(toward, sight.toward);
            if (!features.empty() && !size) {
                // An arrow to a flat face is clear from the side of the face, one to a round face along its axis.
                const auto& first = *features[0];
                const bool good = first.HasAxis() ? Parallel(first.direction, way) : Square(first.direction, way);
                score += good ? 0.3 : 0.0;
            }
            if (size && std::any_of(features.begin(), features.end(), [&](const Feature* feature) { return feature->HasAxis() && Parallel(feature->direction, way); })) {
                score += 0.3; // A hole is seen round, and not from its side.
            }
            if (score <= most) {
                continue;
            }
            const Vec3 up = upFor(toward);
            const drawing::Frame frame{Cross(up, toward), up};
            if (size) {
                Annotation candidate = annotation;
                candidate.frame = frame;
                const auto shown = drawing::ShownValue(SizeToDraw(candidate, *size, part));
                const bool isTrue = shown && (size->kind == SizeKind::Angle || (nominal && std::abs(*shown - *nominal) < 1.0e-5 * (1.0 + *nominal)));
                if (!isTrue) {
                    score -= 5.0;
                    if (score <= most) {
                        continue;
                    }
                }
            }
            most = score;
            best = frame;
        }
    }
    return *best;
}

namespace {

kernel::Vec3 Flat(const Vec3& v, const Vec3& toward) {
    return Sub(v, Mul(toward, Dot(v, toward)));
}

kernel::Vec3 Direction(const Vec3& v, const drawing::Frame& frame) {
    return Length(v) > 1.0e-6 ? Unit(v) : Unit(Add(frame.right, frame.up));
}

void PlaceDistance(Size const* size, const Annotation& annotation, const Feature* first, bool isFlat, const PartFeatures& part,
                   const Vec3& toward, const Vec3& fromMiddle, const kernel::BoundingBox& box, const Sight& sight,
                   std::vector<Vec3>& ways, const drawing::Frame& frame) {
    if (size && size->kind == SizeKind::Distance && annotation.on.size() == 2 && first) {
        // Beside the part, square to the distance, and rather in front of it than behind it.
        const Vec3 along =
            isFlat ? first->direction
                   : Direction(Flat(Sub(part.Nearest(annotation.on[1], annotation.tip), annotation.tip), toward), frame);
        const Vec3 across = Unit(Cross(toward, along));
        const double side = Dot(fromMiddle, across) + 0.3 * Length(Sub(box.max, box.min)) * Dot(across, sight.toward);
        ways = {Mul(across, side < 0.0 ? -1.0 : 1.0)};
    } else if (isFlat && !Parallel(first->direction, toward)) {
        const Vec3 out = Unit(Flat(first->direction, toward));
        const Vec3 aside = Mul(Unit(Cross(toward, out)), Dot(Cross(toward, out), frame.right) < 0.0 ? -1.0 : 1.0);
        for (const double share : {0.5, -0.5, 0.0, 1.0, -1.0}) {
            ways.push_back(Unit(Add(out, Mul(aside, share))));
        }
    } else {
        // Away from the middle of the part, and rather to its front.
        const Vec3 out = Add(Direction(fromMiddle, frame), Mul(Flat(sight.toward, toward), 0.8));
        const Vec3 aside = Cross(toward, Direction(out, frame));
        for (const double share : {0.0, 0.6, -0.6, 1.5, -1.5}) {
            ways.push_back(Unit(Add(Direction(out, frame), Mul(aside, share))));
        }
    }
}

bool Clears(const Vec3& at, const Vec3& eye, const drawing::Frame& frame, double width, const std::array<Vec3, 8>& corners, double textHeight) {
    const Vec3 end = Add(at, Mul(frame.right, width));
    for (const Vec3& edge : {Vec3{1.0, 0.0, 0.0}, Vec3{0.0, 1.0, 0.0}, Vec3{0.0, 0.0, 1.0}, frame.right}) {
        const Vec3 normal = Cross(eye, edge);
        if (Length(normal) < 1.0e-6) {
            continue;
        }
        const Vec3 axis = Unit(normal);
        double low = std::numeric_limits<double>::max();
        double high = std::numeric_limits<double>::lowest();
        for (const auto& corner : corners) {
            low = std::min(low, Dot(corner, axis));
            high = std::max(high, Dot(corner, axis));
        }
        const auto [from, to] = std::minmax({Dot(at, axis), Dot(end, axis)});
        if (from > high + 2.5 * textHeight || to < low - 2.5 * textHeight) {
            return true;
        }
    }
    return false;
}

double Beside(const Vec3& way, double textHeight, double farthest, const Vec3& tip, const Vec3& toward, const Sight& sight,
              const drawing::Frame& frame, double width, const std::array<Vec3, 8>& corners) {
    double reach = 4.0 * textHeight;
    for (; reach < farthest; reach += textHeight) {
        const Vec3 at = Add(tip, Mul(way, reach));
        if (Clears(at, toward, frame, width, corners, textHeight) && Clears(at, sight.toward, frame, width, corners, textHeight)) {
            break;
        }
    }
    return reach;
}

void MoveAside(const Sight& sight, const std::vector<drawing::ModelAnnotation>& others, const drawing::Frame& frame, double width,
               Annotation& annotation, double textHeight, const std::vector<Vec3>& ways, const Vec3& tip, double farthest,
               const Vec3& toward, const std::array<Vec3, 8>& corners) {
    // Another way or further out while another text is there, as the viewer sees it.
    const Vec3 right = Unit(Cross(sight.up, sight.toward));
    const Vec3 up = Cross(sight.toward, right);
    const auto isFree = [&](const Vec3& at) {
        return std::none_of(others.begin(), others.end(), [&](const drawing::ModelAnnotation& other) {
            const Vec3 apart = Sub(other.at, Add(at, Mul(frame.right, 0.5 * width)));
            return other.id != annotation.id && std::abs(Dot(apart, right)) < 7.0 * textHeight + 0.5 * width * std::abs(Dot(frame.right, right)) && std::abs(Dot(apart, up)) < 3.0 * textHeight;
        });
    };
    annotation.offset = Mul(ways[0], Beside(ways[0], textHeight, farthest, tip, toward, sight, frame, width, corners));
    for (int further = 0; further < 6; ++further) {
        for (const auto& way : ways) {
            const Vec3 offset = Mul(way, Beside(way, textHeight, farthest, tip, toward, sight, frame, width, corners) + 2.5 * textHeight * further);
            if (isFree(Add(tip, offset))) {
                annotation.offset = offset;
                return;
            }
        }
    }
}

} // namespace

void Place(Annotation& annotation, const PartFeatures& part, const Sight& sight, double textHeight, const std::vector<drawing::ModelAnnotation>& others) {
    const Feature* first = annotation.on.empty() ? nullptr : part.Find(annotation.on[0]);
    const auto* size = std::get_if<Size>(&annotation.content);
    if (first) {
        annotation.tip = first->middle;
    }
    annotation.offset = {};
    annotation.frame = ChooseFrame(annotation, part, sight);
    const auto& frame = annotation.frame;
    const Vec3 toward = drawing::TowardViewer(frame);
    const bool isFlat = first && first->shape == Feature::Shape::Plane;
    if (first && first->shape != Feature::Shape::StraightEdge && (size || !isFlat || Dot(first->direction, sight.toward) < 0.25)) {
        // The middle is out of sight, so take the part of the outline that is nearest to the viewer.
        double most = std::numeric_limits<double>::lowest();
        const auto& outline = first->outline;
        for (std::size_t i = 0; i < outline.size(); ++i) {
            const Vec3 at = isFlat ? part.Nearest(annotation.on[0], Mul(Add(outline[i], outline[(i + 1) % outline.size()]), 0.5)) : outline[i];
            if (const double score = 10.0 * Dot(at, toward) + Dot(at, sight.toward); score > most) {
                most = score;
                annotation.tip = at;
            }
        }
    }
    if (const auto* sign = std::get_if<drawing::Sign>(&annotation.content); sign && annotation.on.size() == 2) {
        if (const auto* weld = std::get_if<drawing::Weld>(sign)) {
            if (const auto made = WeldOf(*weld, annotation.on, part); made.middle) {
                annotation.tip = *made.middle; // Also before the size is typed
            }
        }
    }
    const Vec3 tip = TipOf(annotation, part);
    const auto& box = part.Box();
    const Vec3 fromMiddle = Flat(Sub(tip, Mul(Add(box.min, box.max), 0.5)), toward);
    std::vector<Vec3> ways; // The best one first
    PlaceDistance(size, annotation, first, isFlat, part, toward, fromMiddle, box, sight, ways, frame);
    // Frames of tolerances and texts of round sizes begin at their left end, also when they are left of the part.
    double width = 0.0;
    if (const auto* sign = std::get_if<drawing::Sign>(&annotation.content); sign ? std::holds_alternative<drawing::GeometricTolerance>(*sign) : size && size->kind != SizeKind::Distance) {
        width = 0.9 * textHeight * static_cast<double>(Describe(annotation, part).size());
    }
    // How far out the text clears the box around the part, both in its own plane and as the viewer sees it.
    std::array<Vec3, 8> corners{};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        corners[i] = {(i & 1) != 0 ? box.max.x : box.min.x, (i & 2) != 0 ? box.max.y : box.min.y, (i & 4) != 0 ? box.max.z : box.min.z};
    }
    const double farthest = 2.0 * Length(Sub(box.max, box.min)) + width;
    MoveAside(sight, others, frame, width, annotation, textHeight, ways, tip, farthest, toward, corners);
}

std::vector<drawing::ModelAnnotation> Shown(const AnnotationSet& set, const PartFeatures& part, bool withHidden) {
    std::vector<drawing::ModelAnnotation> out;
    for (const auto& item : set.items) {
        if (item.hidden && !withHidden && !item.solid) {
            continue;
        }
        const auto* size = std::get_if<Size>(&item.content);
        if (!size) {
            drawing::ModelAnnotation shown{item.id, item.frame, TipOf(item, part), {}, set.textHeight, {}};
            shown.at = Add(shown.tip, item.offset);
            shown.unit = part.Unit();
            shown.standard = set.standard;
            shown.isListedOnly = item.hidden && !withHidden;
            if (const auto* sign = std::get_if<drawing::Sign>(&item.content)) {
                shown.content = *sign;
                if (item.solid) {
                    shown.weld = item.solid;
                } else if (const auto* weld = std::get_if<drawing::Weld>(sign); weld && item.on.size() == 2) {
                    shown.weld = WeldOf(*weld, item.on, part);
                }
            } else {
                shown.content = std::get<Note>(item.content).text;
            }
            out.push_back(std::move(shown));
            continue;
        }
        auto shown = SizeToDraw(item, *size, part);
        shown.textHeight = set.textHeight;
        const auto nominal = Nominal(item, part);
        if (!nominal) {
            shown.content = std::string("?");
            out.push_back(std::move(shown));
            continue;
        }
        auto& drawn = std::get<drawing::ModelSize>(shown.content);
        drawn.value = *nominal;
        auto& text = drawn.text;
        text.standard = set.standard;
        text.basic = size->tolerance == SizeTolerance::Exact;
        text.reference = size->tolerance == SizeTolerance::Reference;
        text.upper = size->upper;
        text.lower = size->lower;
        switch (size->tolerance) {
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
            text.fit = size->fit;
            if (const auto limits = LimitsOf(*size, *nominal, set, part.Unit())) {
                text.tolerance = drawing::ToleranceKind::Deviation;
                text.upper = limits->upper;
                text.lower = limits->lower;
                text.decimals = std::max(text.decimals, 3);
            }
            break;
        default:
            break;
        }
        out.push_back(std::move(shown));
    }
    return out;
}

std::string Describe(const Annotation& annotation, const PartFeatures& part, drawing::DimensionStandard standard) {
    if (const auto* note = std::get_if<Note>(&annotation.content)) {
        return note->text.substr(0, note->text.find('\n'));
    }
    if (std::holds_alternative<Size>(annotation.content)) {
        AnnotationSet one;
        one.standard = standard;
        one.items.push_back(annotation);
        const auto shown = Shown(one, part, true);
        const auto* size = std::get_if<drawing::ModelSize>(&shown.front().content);
        if (!size) {
            return "?";
        }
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
        std::string text = rowText(*tolerance);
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
