#include "step_completion.hpp"

#include "step_sizes.hpp"
#include "step_text.hpp"
#include "step_views.hpp"

#include <algorithm>
#include <array>
#include <string_view>

namespace spark3d::io {

namespace {

constexpr const char* kCallout = "DRAUGHTING_CALLOUT";
constexpr const char* kLink = "DRAUGHTING_MODEL_ITEM_ASSOCIATION";

/// The pictures of the annotations and what belongs to them, by the marks. Takes the marks out.
std::vector<WrittenAnnotation> FindWritten(StepFileText& file, std::size_t count) {
    std::vector<WrittenAnnotation> out(count);
    std::map<int, std::size_t> byCallout;
    for (const int id : file.All(kCallout)) {
        auto fields = file.Fields(id, kCallout);
        const auto marked = fields && fields->size() == 2 && fields->front().size() > 2 ? FromMark(fields->front().substr(1, fields->front().size() - 2)) : std::nullopt;
        if (!marked) {
            continue;
        }
        fields->front() = "'" + marked->second + "'";
        file.SetFields(id, kCallout, *fields);
        if (marked->first < count) {
            out[marked->first].callout = id;
            byCallout[id] = marked->first;
        }
    }
    for (const int id : file.All(kLink)) {
        const auto fields = file.Fields(id, kLink);
        const auto of = fields && fields->size() == 5 ? byCallout.find(NumberIn((*fields)[4]).value_or(0)) : byCallout.end();
        if (of != byCallout.end()) {
            out[of->second].thing = NumberIn((*fields)[2]).value_or(0);
            out[of->second].model = NumberIn((*fields)[3]).value_or(0);
        }
    }
    for (const int id : file.All("ANNOTATION_PLANE")) {
        const auto fields = file.Fields(id, "ANNOTATION_PLANE");
        for (const int callout : fields && fields->size() == 4 ? NumbersIn(fields->back()) : std::vector<int>{}) {
            if (const auto of = byCallout.find(callout); of != byCallout.end()) {
                out[of->second].plane = id;
            }
        }
    }
    return out;
}

/// Programs can read what stands in a text, not only draw its lines.
void AddWords(StepFileText& file, const std::vector<StepAnnotation>& annotations, const std::vector<WrittenAnnotation>& written) {
    const auto parts = file.All("PRODUCT_DEFINITION_SHAPE");
    const auto models = file.All("DRAUGHTING_MODEL");
    const auto model = models.empty() ? std::nullopt : file.Fields(models.front(), "DRAUGHTING_MODEL");
    if (parts.empty() || !model || model->size() != 3) {
        return;
    }
    for (std::size_t i = 0; i < std::min(annotations.size(), written.size()); ++i) {
        if (annotations[i].words.empty() || written[i].callout == 0) {
            continue;
        }
        std::vector<int> lines;
        for (const auto& line : annotations[i].words) {
            lines.push_back(file.Add("DESCRIPTIVE_REPRESENTATION_ITEM(''," + Quoted(line) + ")"));
        }
        const int held = file.Add("REPRESENTATION(''," + ListOf(lines) + "," + model->back() + ")");
        const int on = written[i].thing > 0 ? written[i].thing : parts.front();
        const int property = file.Add("PROPERTY_DEFINITION('semantic text',''," + Ref(on) + ")");
        file.Add("PROPERTY_DEFINITION_REPRESENTATION(" + Ref(property) + "," + Ref(held) + ")");
        file.Add(std::string(kLink) + "('PMI representation to presentation link',''," + Ref(property) + "," + Ref(models.front()) + "," + Ref(written[i].callout) + ")");
    }
}

void AddProduct(StepFileText& file, const StepProduct& product) {
    const auto products = file.All("PRODUCT");
    if (products.size() != 1) {
        return; // The number belongs to one part.
    }
    if (auto fields = file.Fields(products.front(), "PRODUCT"); fields && fields->size() == 4) {
        (*fields)[0] = product.number.empty() ? (*fields)[0] : Quoted(product.number);
        (*fields)[2] = product.description.empty() ? (*fields)[2] : Quoted(product.description);
        file.SetFields(products.front(), "PRODUCT", *fields);
    }
    for (const int id : file.All("PRODUCT_DEFINITION_FORMATION")) {
        auto fields = file.Fields(id, "PRODUCT_DEFINITION_FORMATION");
        if (fields && fields->size() == 3 && !product.revision.empty()) {
            (*fields)[0] = Quoted(product.revision);
            file.SetFields(id, "PRODUCT_DEFINITION_FORMATION", *fields);
        }
    }
}

/// Open CASCADE takes the last one of the exact size and the lower limit for the lower limit.
void PutLimitsLast(StepFileText& file) {
    const auto nameOf = [&](int item) {
        for (const char* kind : {"REPRESENTATION_ITEM", "MEASURE_REPRESENTATION_ITEM"}) {
            if (const auto fields = file.Fields(item, kind); fields && !fields->empty()) {
                return fields->front();
            }
        }
        return std::string();
    };
    for (const int id : file.All("SHAPE_DIMENSION_REPRESENTATION")) {
        auto fields = file.Fields(id, "SHAPE_DIMENSION_REPRESENTATION");
        if (!fields || fields->size() != 3) {
            continue;
        }
        auto items = NumbersIn((*fields)[1]);
        std::stable_partition(items.begin(), items.end(), [&](int item) { return nameOf(item).find("limit") == std::string::npos; });
        if (auto sorted = ListOf(items); items.size() > 2) {
            (*fields)[1] = std::move(sorted);
            file.SetFields(id, "SHAPE_DIMENSION_REPRESENTATION", *fields);
        }
    }
}

/// Each part of an assembly has its own datum A, and Open CASCADE finds a datum by its letter alone. So those of other parts
/// have a number behind the letter until the file is done.
void TakeNumbersOffLetters(StepFileText& file, const std::vector<StepAnnotation>& annotations, const std::vector<WrittenAnnotation>& written) {
    const auto isNumbered = [](const StepAnnotation& each) { return each.kind == StepAnnotation::Kind::Datum && each.text.find(kLetterNumber) != std::string::npos; };
    if (std::none_of(annotations.begin(), annotations.end(), isNumbered)) {
        return;
    }
    for (const int id : file.All("DATUM")) {
        if (auto fields = file.Fields(id, "DATUM"); fields && fields->size() == 5) {
            const auto letter = FromQuoted(fields->back());
            fields->back() = Quoted(letter.substr(0, letter.find(kLetterNumber)));
            file.SetFields(id, "DATUM", *fields);
        }
    }
    for (std::size_t i = 0; i < std::min(annotations.size(), written.size()); ++i) {
        if (auto fields = file.Fields(written[i].callout, kCallout); isNumbered(annotations[i]) && fields) {
            fields->front() = Quoted(annotations[i].text.substr(0, annotations[i].text.find(kLetterNumber)));
            file.SetFields(written[i].callout, kCallout, *fields);
        }
    }
}

/// The other way around: gives numbers to the letters that several parts have.
void NumberLetters(StepFileText& file) {
    std::map<std::string, std::vector<std::string>> parts; // That have a datum with this letter
    for (const int id : file.All("DATUM")) {
        auto fields = file.Fields(id, "DATUM");
        if (!fields || fields->size() != 5) {
            continue;
        }
        const auto letter = FromQuoted(fields->back());
        auto& known = parts[letter];
        const auto at = std::find(known.begin(), known.end(), (*fields)[2]);
        const auto number = at - known.begin();
        if (at == known.end()) {
            known.push_back((*fields)[2]);
        }
        if (number > 0) {
            fields->back() = Quoted(letter + kLetterNumber + std::to_string(number + 1));
            file.SetFields(id, "DATUM", *fields);
        }
    }
}

/// Open CASCADE writes other letters as they are, which not every program reads.
std::string OnlyPlainLetters(const std::string& text) {
    std::string out;
    out.reserve(text.size());
    const auto isPlain = [](char c) { return static_cast<unsigned char>(c) < 0x80; };
    for (auto at = text.begin(); at != text.end();) {
        const auto special = std::find_if_not(at, text.end(), isPlain);
        out.append(at, special);
        at = std::find_if(special, text.end(), isPlain);
        if (special != at) {
            out += WithoutSpecialLetters({special, at});
        }
    }
    return out;
}

/// Views came with the second edition of AP242, and Open CASCADE names the first one in the head of the file.
void NameEdition(std::string& text) {
    constexpr std::string_view kFirst = "10303 442 1 1 4";
    if (const auto at = text.find(kFirst); at < text.find("DATA;")) {
        text.replace(at, kFirst.size(), "10303 442 3 1 4");
    }
}

} // namespace

std::string CompleteStepFile(std::string text, const AssemblyDocument& document) {
    StepFileText file(std::move(text));
    const auto written = FindWritten(file, document.annotations.size());
    AddToleranceDetails(file, document.annotations, written);
    TakeNumbersOffLetters(file, document.annotations, written);
    NamePictures(file, document.annotations, written);
    TakeNotesOffSizes(file, written);
    GiveAnglesDegrees(file);
    AddWords(file, document.annotations, written);
    AddViews(file, document.views, written);
    AddProduct(file, document.product);
    auto out = OnlyPlainLetters(file.Done());
    if (!document.views.empty()) {
        NameEdition(out);
    }
    return out;
}

std::optional<PreparedStepFile> PrepareStepFile(std::string text) {
    constexpr std::array<std::string_view, 4> kSigns{"DRAUGHTING_MODEL", "GEOMETRIC_TOLERANCE", "_TOLERANCE(", "'dimensional note'"};
    if (std::none_of(kSigns.begin(), kSigns.end(), [&](const auto& sign) { return text.find(sign) != std::string::npos; })) {
        return std::nullopt;
    }
    StepFileText file(std::move(text));
    PreparedStepFile out;
    NumberLetters(file);
    out.tolerances = TakeToleranceDetails(file);
    PutNotesOnSizes(file);
    PutLimitsLast(file);
    for (const int id : file.All(kCallout)) {
        if (auto fields = file.Fields(id, kCallout); fields && fields->size() == 2 && fields->front().size() >= 2) {
            fields->front() = "'" + WithMark(static_cast<std::size_t>(id), fields->front().substr(1));
            file.SetFields(id, kCallout, *fields);
        }
    }
    out.views = ReadViews(file);
    out.text = file.Done();
    return out;
}

} // namespace spark3d::io
