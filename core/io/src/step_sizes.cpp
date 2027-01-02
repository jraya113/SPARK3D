#include "step_sizes.hpp"

#include "step_text.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <map>
#include <optional>
#include <string>

namespace spark3d::io {

namespace {

constexpr const char* kItem = "DESCRIPTIVE_REPRESENTATION_ITEM";
constexpr const char* kSizeItems = "SHAPE_DIMENSION_REPRESENTATION";
constexpr const char* kOfSize = "DIMENSIONAL_CHARACTERISTIC_REPRESENTATION";
constexpr const char* kProperty = "PROPERTY_DEFINITION";
constexpr const char* kHeld = "PROPERTY_DEFINITION_REPRESENTATION";
constexpr const char* kLink = "DRAUGHTING_MODEL_ITEM_ASSOCIATION";
constexpr const char* kNoteName = "'dimensional note'";

/// What a size belongs to: its face, or the first one of a distance.
int AspectOf(const StepFileText& file, int size) {
    for (const auto& [kind, place] : {std::pair{"DIMENSIONAL_SIZE", 0U}, std::pair{"ANGULAR_SIZE", 0U}, std::pair{"DIMENSIONAL_LOCATION", 2U}, std::pair{"ANGULAR_LOCATION", 2U}}) {
        if (const auto fields = file.Fields(size, kind); fields && fields->size() > place) {
            return NumberIn((*fields)[place]).value_or(0);
        }
    }
    return 0;
}

bool IsOwnNote(const std::optional<std::vector<std::string>>& item) {
    return item && item->size() == 2 && item->front() == kNoteName && item->back() != "'theoretical'" && item->back() != "'auxiliary'";
}

std::string NameOf(const StepSize& size) {
    switch (size.kind) {
    case StepSize::Kind::Diameter:
    case StepSize::Kind::SphereDiameter: return "diameter dimension";
    case StepSize::Kind::Radius:
    case StepSize::Kind::SphereRadius: return "radial dimension";
    case StepSize::Kind::Angle: return "angular dimension";
    case StepSize::Kind::Distance:
    case StepSize::Kind::Length: return "linear dimension";
    case StepSize::Kind::Other: break;
    }
    return "general dimension";
}

std::string NameOf(const StepAnnotation& annotation) {
    constexpr std::array<const char*, 14> kTolerances{"straightness", "flatness", "circularity", "cylindricity", "profile of line", "profile of surface", "angularity",
                                                      "perpendicularity", "parallelism", "position", "concentricity", "symmetry", "circular runout", "total runout"};
    static_assert(static_cast<std::size_t>(ToleranceKind::TotalRunout) + 1 == kTolerances.size());
    switch (annotation.kind) {
    case StepAnnotation::Kind::Size: return NameOf(annotation.size);
    case StepAnnotation::Kind::Tolerance: return kTolerances[static_cast<std::size_t>(annotation.tolerance.kind)];
    case StepAnnotation::Kind::Datum: return "datum";
    case StepAnnotation::Kind::Target: return "datum target";
    case StepAnnotation::Kind::Text: break;
    }
    return annotation.topic == StepAnnotation::Topic::Texture ? "surface roughness" : annotation.topic == StepAnnotation::Topic::Weld ? "weld symbol"
                                                                                                                                      : "note";
}

} // namespace

void TakeNotesOffSizes(StepFileText& file, const std::vector<WrittenAnnotation>& written) {
    for (const int id : file.All(kOfSize)) {
        const auto pair = file.Fields(id, kOfSize);
        const int size = pair && pair->size() == 2 ? NumberIn(pair->front()).value_or(0) : 0;
        const int holder = size > 0 ? NumberIn(pair->back()).value_or(0) : 0;
        const int aspect = AspectOf(file, size);
        auto fields = file.Fields(holder, kSizeItems);
        if (aspect == 0 || !fields || fields->size() != 3) {
            continue;
        }
        auto items = NumbersIn((*fields)[1]);
        const auto first = std::stable_partition(items.begin(), items.end(), [&](int item) { return !IsOwnNote(file.Fields(item, kItem)); });
        const std::vector<int> notes(first, items.end());
        if (notes.empty() || first == items.begin()) {
            continue;
        }
        items.erase(first, items.end());
        (*fields)[1] = ListOf(items);
        file.SetFields(holder, kSizeItems, *fields);
        for (const int note : notes) {
            file.SetFields(note, kItem, {"''", file.Fields(note, kItem)->back()});
        }
        const int held = file.Add("REPRESENTATION(''," + ListOf(notes) + "," + fields->back() + ")");
        const int property = file.Add(std::string(kProperty) + "('semantic text'," + kNoteName + "," + Ref(aspect) + ")");
        file.Add(std::string(kHeld) + "(" + Ref(property) + "," + Ref(held) + ")");
        const auto shown = std::find_if(written.begin(), written.end(), [&](const auto& one) { return one.thing == size && one.callout > 0 && one.model > 0; });
        if (shown != written.end()) {
            file.Add(std::string(kLink) + "('PMI representation to presentation link',''," + Ref(property) + "," + Ref(shown->model) + "," + Ref(shown->callout) + ")");
        }
    }
}

void PutNotesOnSizes(StepFileText& file) {
    std::map<int, int> aspects; // Of the texts
    for (const int id : file.All(kProperty)) {
        if (const auto fields = file.Fields(id, kProperty); fields && fields->size() == 3 && fields->front() == "'semantic text'" && (*fields)[1] == kNoteName) {
            aspects[id] = NumberIn(fields->back()).value_or(0);
        }
    }
    if (aspects.empty()) {
        return;
    }
    std::map<int, int> holders; // Of the values of a size, by its face
    for (const int id : file.All(kOfSize)) {
        if (const auto pair = file.Fields(id, kOfSize); pair && pair->size() == 2) {
            holders.emplace(AspectOf(file, NumberIn(pair->front()).value_or(0)), NumberIn(pair->back()).value_or(0));
        }
    }
    for (const int id : file.All(kHeld)) {
        const auto pair = file.Fields(id, kHeld);
        const auto text = pair && pair->size() == 2 ? aspects.find(NumberIn(pair->front()).value_or(0)) : aspects.end();
        const auto holder = text != aspects.end() ? holders.find(text->second) : holders.end();
        const auto held = holder != holders.end() ? file.Fields(NumberIn(pair->back()).value_or(0), "REPRESENTATION") : std::nullopt;
        auto fields = held && held->size() == 3 ? file.Fields(holder->second, kSizeItems) : std::nullopt;
        if (!fields || fields->size() != 3) {
            continue;
        }
        auto items = NumbersIn((*fields)[1]);
        for (const int note : NumbersIn((*held)[1])) {
            if (const auto words = file.Fields(note, kItem); words && words->size() == 2) {
                file.SetFields(note, kItem, {kNoteName, words->back()});
                items.push_back(note);
            }
        }
        (*fields)[1] = ListOf(items);
        file.SetFields(holder->second, kSizeItems, *fields);
        file.Remove(NumberIn(pair->back()).value_or(0));
        file.Remove(id);
    }
    for (const int id : file.All(kLink)) {
        if (const auto fields = file.Fields(id, kLink); fields && fields->size() == 5 && aspects.contains(NumberIn((*fields)[2]).value_or(0))) {
            file.Remove(id);
        }
    }
    for (const auto& [property, aspect] : aspects) {
        file.Remove(property);
    }
}

void GiveAnglesDegrees(StepFileText& file) {
    std::vector<int> measures;
    for (const auto& [kind, place] : {std::pair{kSizeItems, 1U}, std::pair{"TOLERANCE_VALUE", 0U}, std::pair{"TOLERANCE_VALUE", 1U}}) {
        for (const int id : file.All(kind)) {
            if (const auto fields = file.Fields(id, kind); fields && fields->size() > place) {
                const auto some = NumbersIn((*fields)[place]);
                measures.insert(measures.end(), some.begin(), some.end());
            }
        }
    }
    std::optional<int> degree;
    for (const int id : measures) {
        for (const char* kind : {"MEASURE_WITH_UNIT", "PLANE_ANGLE_MEASURE_WITH_UNIT"}) {
            auto fields = file.Fields(id, kind);
            const int unit = fields && fields->size() == 2 ? NumberIn(fields->back()).value_or(0) : 0;
            const auto si = unit > 0 && file.Fields(unit, "PLANE_ANGLE_UNIT") ? file.Fields(unit, "SI_UNIT") : std::nullopt;
            if (!si) {
                continue;
            }
            if (!degree) {
                const int none = file.Add("DIMENSIONAL_EXPONENTS(0.,0.,0.,0.,0.,0.,0.)");
                const int one = file.Add("PLANE_ANGLE_MEASURE_WITH_UNIT(PLANE_ANGLE_MEASURE(0.0174532925199433)," + Ref(unit) + ")");
                degree = file.Add("(CONVERSION_BASED_UNIT('DEGREE'," + Ref(one) + ")NAMED_UNIT(" + Ref(none) + ")PLANE_ANGLE_UNIT())");
            }
            fields->back() = Ref(*degree);
            file.SetFields(id, kind, *fields);
        }
    }
}

void NamePictures(StepFileText& file, const std::vector<StepAnnotation>& annotations, const std::vector<WrittenAnnotation>& written) {
    constexpr const char* kPicture = "TESSELLATED_ANNOTATION_OCCURRENCE";
    constexpr const char* kLines = "TESSELLATED_GEOMETRIC_SET";
    for (std::size_t i = 0; i < std::min(annotations.size(), written.size()); ++i) {
        const auto callout = file.Fields(written[i].callout, "DRAUGHTING_CALLOUT");
        const auto kind = NameOf(annotations[i]);
        auto name = kind + "." + std::to_string(i + 1);
        name.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(name.front())));
        for (const int picture : callout && callout->size() == 2 ? NumbersIn(callout->back()) : std::vector<int>{}) {
            auto fields = file.Fields(picture, kPicture);
            if (!fields || fields->size() != 3) {
                continue;
            }
            fields->front() = Quoted(name);
            file.SetFields(picture, kPicture, *fields);
            const int lines = NumberIn(fields->back()).value_or(0);
            if (auto drawn = file.Fields(lines, kLines); drawn && drawn->size() == 2) {
                drawn->front() = Quoted(kind);
                file.SetFields(lines, kLines, *drawn);
            }
        }
    }
}

} // namespace spark3d::io
