#include "step_text.hpp"

#include <TCollection_AsciiString.hxx>
#include <TCollection_ExtendedString.hxx>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <locale>
#include <sstream>
#include <utility>

namespace spark3d::io {

namespace {

constexpr std::string_view kMark = "~mark";
constexpr char kMarkEnd = '~';

bool IsDigit(char c) { return c >= '0' && c <= '9'; }
bool IsSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
bool IsOfName(char c) { return (c >= 'A' && c <= 'Z') || c == '_' || IsDigit(c); }

/// The place after a text between quotes that starts at `at`. Two quotes in a row are one letter of it.
std::size_t AfterText(std::string_view text, std::size_t at) {
    const auto end = text.find('\'', at + 1);
    return end == std::string_view::npos ? text.size() : end + 1;
}

/// The place of the first of `signs` from `at` that is not in a text.
std::size_t FindOutside(std::string_view text, std::size_t at, char sign) {
    while (at < text.size() && text[at] != sign) {
        at = text[at] == '\'' ? AfterText(text, at) : at + 1;
    }
    return at;
}

/// Where the fields of a kind stand in an entity, without their parentheses.
std::optional<std::pair<std::size_t, std::size_t>> PlaceOf(std::string_view body, std::string_view kind) {
    int depth = 0;
    std::size_t start = 0;
    bool isIt = false;
    const int wanted = !body.empty() && body.front() == '(' ? 2 : 1; // A complex entity has one more pair.
    for (std::size_t i = 0; i < body.size(); ++i) {
        if (body[i] == '\'') {
            i = AfterText(body, i) - 1;
        } else if (body[i] == '(') {
            if (++depth == wanted) {
                auto end = i;
                while (end > 0 && IsSpace(body[end - 1])) {
                    --end;
                }
                auto from = end;
                while (from > 0 && IsOfName(body[from - 1])) {
                    --from;
                }
                isIt = body.substr(from, end - from) == kind;
                start = i + 1;
            }
        } else if (body[i] == ')' && depth-- == wanted && isIt) {
            return std::pair{start, i};
        }
    }
    return std::nullopt;
}

/// Most entities of a file are points and lines, and nobody asks for these.
bool IsGeometry(std::string_view body) {
    constexpr std::array<std::string_view, 16> kKinds{"CARTESIAN_POINT", "DIRECTION", "VERTEX_POINT", "VECTOR", "LINE(", "EDGE_CURVE", "ORIENTED_EDGE", "EDGE_LOOP",
                                                      "FACE_OUTER_BOUND", "FACE_BOUND", "ADVANCED_FACE", "CIRCLE", "B_SPLINE", "PCURVE", "SURFACE_CURVE", "COORDINATES_LIST"};
    while (!body.empty() && IsSpace(body.front())) {
        body.remove_prefix(1);
    }
    return std::any_of(kKinds.begin(), kKinds.end(), [&](const auto& kind) { return body.starts_with(kind); });
}

std::string Trimmed(std::string_view text) {
    while (!text.empty() && IsSpace(text.front())) {
        text.remove_prefix(1);
    }
    while (!text.empty() && IsSpace(text.back())) {
        text.remove_suffix(1);
    }
    return std::string(text);
}

} // namespace

StepFileText::StepFileText(std::string text)
    : text_(std::move(text)) {
    const std::string_view all(text_);
    auto at = all.find("DATA;");
    at = at == std::string_view::npos ? all.size() : at + 5;
    end_ = at;
    while (at < all.size()) {
        while (at < all.size() && IsSpace(all[at])) {
            ++at;
        }
        if (at >= all.size() || all[at] != '#') {
            break; // ENDSEC
        }
        Entity one;
        one.start = at++;
        while (at < all.size() && IsDigit(all[at]) && one.id < 100'000'000) {
            one.id = one.id * 10 + (all[at++] - '0');
        }
        at = FindOutside(all, at, '=') + 1;
        one.from = std::min(at, all.size());
        one.to = FindOutside(all, one.from, ';');
        at = std::min(one.to + 1, all.size());
        end_ = at;
        next_ = std::max(next_, one.id + 1);
        entities_.push_back(one);
    }
    std::stable_sort(entities_.begin(), entities_.end(), [](const auto& a, const auto& b) { return a.id < b.id; });
    for (std::size_t i = 0; i < entities_.size(); ++i) {
        if (!IsGeometry(all.substr(entities_[i].from, entities_[i].to - entities_[i].from))) {
            notPlain_.push_back(i);
        }
    }
}

const StepFileText::Entity* StepFileText::Find(int id) const {
    const auto found = std::lower_bound(entities_.begin(), entities_.end(), id, [](const auto& entity, int wanted) { return entity.id < wanted; });
    return found == entities_.end() || found->id != id ? nullptr : &*found;
}

std::string StepFileText::Body(int id) const {
    if (const auto known = changed_.find(id); known != changed_.end()) {
        return known->second;
    }
    const auto* entity = Find(id);
    auto out = entity ? Trimmed(std::string_view(text_).substr(entity->from, entity->to - entity->from)) : std::string();
    std::erase_if(out, [](char c) { return c == '\n' || c == '\r'; }); // Lines end anywhere, also in texts.
    return out;
}

std::vector<int> StepFileText::All(std::string_view kind) const {
    std::vector<int> out;
    for (const auto i : notPlain_) {
        const auto& entity = entities_[i];
        const auto body = std::string_view(text_).substr(entity.from, entity.to - entity.from);
        if (!changed_.contains(entity.id) && body.find(kind) != std::string_view::npos && PlaceOf(Body(entity.id), kind)) {
            out.push_back(entity.id);
        }
    }
    for (const auto& [id, body] : changed_) {
        if (PlaceOf(body, kind)) {
            out.push_back(id);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::optional<std::vector<std::string>> StepFileText::Fields(int id, std::string_view kind) const {
    const auto body = Body(id);
    const auto place = PlaceOf(body, kind);
    if (!place) {
        return std::nullopt;
    }
    std::vector<std::string> out;
    int depth = 0;
    auto from = place->first;
    for (auto i = from; i < place->second; ++i) {
        if (body[i] == '\'') {
            i = AfterText(body, i) - 1;
        } else if (body[i] == '(') {
            ++depth;
        } else if (body[i] == ')') {
            --depth;
        } else if (body[i] == ',' && depth == 0) {
            out.push_back(Trimmed(std::string_view(body).substr(from, i - from)));
            from = i + 1;
        }
    }
    if (const auto last = Trimmed(std::string_view(body).substr(from, place->second - from)); !last.empty() || !out.empty()) {
        out.push_back(last);
    }
    return out;
}

void StepFileText::SetFields(int id, std::string_view kind, const std::vector<std::string>& fields) {
    auto body = Body(id);
    const auto place = PlaceOf(body, kind);
    if (!place) {
        return;
    }
    std::string all;
    for (const auto& field : fields) {
        all += (all.empty() ? "" : ",") + field;
    }
    Replace(id, body.replace(place->first, place->second - place->first, all));
}

void StepFileText::Replace(int id, std::string body) { changed_[id] = std::move(body); }
void StepFileText::Remove(int id) { changed_[id].clear(); }

int StepFileText::Add(std::string body) {
    changed_[next_] = std::move(body);
    return next_++;
}

std::string StepFileText::Done() const {
    std::string out;
    out.reserve(text_.size() + 200 * changed_.size());
    std::vector<const Entity*> places;
    for (const auto& [id, body] : changed_) {
        if (const auto* entity = Find(id)) {
            places.push_back(entity);
        }
    }
    std::sort(places.begin(), places.end(), [](const auto* a, const auto* b) { return a->start < b->start; });
    std::size_t at = 0;
    for (const auto* entity : places) {
        const auto& body = changed_.at(entity->id);
        out.append(text_, at, entity->start - at);
        if (!body.empty()) {
            out += Ref(entity->id) + "=" + body + ";";
        }
        at = std::min(entity->to + 1, text_.size());
    }
    out.append(text_, at, end_ - at);
    for (const auto& [id, body] : changed_) {
        if (!Find(id) && !body.empty()) {
            out += "\n" + Ref(id) + "=" + body + ";";
        }
    }
    return out.append(text_, end_);
}

std::optional<int> NumberIn(std::string_view field) {
    const auto all = NumbersIn(field);
    return all.size() == 1 && !field.empty() && field.front() == '#' ? std::optional(all.front()) : std::nullopt;
}

std::vector<int> NumbersIn(std::string_view field) {
    std::vector<int> out;
    for (auto i = FindOutside(field, 0, '#'); i < field.size(); i = FindOutside(field, i, '#')) {
        int id = 0;
        for (++i; i < field.size() && IsDigit(field[i]) && id < 100'000'000; ++i) {
            id = id * 10 + (field[i] - '0');
        }
        out.push_back(id);
    }
    return out;
}

std::vector<double> RealsIn(std::string_view field) {
    std::vector<double> out;
    std::string text;
    for (const char c : field) {
        text += c == '(' || c == ')' || c == ',' ? ' ' : c;
    }
    std::istringstream in(text);
    in.imbue(std::locale::classic());
    for (double value = 0.0; in >> value;) {
        out.push_back(value);
    }
    return out;
}

std::optional<double> UnitInMm(const StepFileText& file, int unit) {
    if (const auto si = file.Fields(unit, "SI_UNIT"); si && si->size() == 2 && si->back() == ".METRE.") {
        constexpr std::array<std::pair<const char*, double>, 4> kPrefixes{{{".MILLI.", 1.0}, {".CENTI.", 10.0}, {".MICRO.", 0.001}, {"$", 1000.0}}};
        const auto known = std::find_if(kPrefixes.begin(), kPrefixes.end(), [&](const auto& prefix) { return si->front() == prefix.first; });
        return known == kPrefixes.end() ? std::nullopt : std::optional(known->second);
    }
    const auto other = file.Fields(unit, "CONVERSION_BASED_UNIT");
    const auto factor = other && other->size() == 2 ? NumberIn(other->back()) : std::nullopt;
    // An inch is so many millimeters. A unit that is made from another one of its kind is not in any real file.
    const auto of = factor ? file.Fields(*factor, "LENGTH_MEASURE_WITH_UNIT") : std::nullopt;
    const int base = of && of->size() == 2 ? NumberIn(of->back()).value_or(0) : 0;
    const auto value = base > 0 && file.Fields(base, "SI_UNIT") ? RealsIn(of->front().substr(std::min(of->front().find('('), of->front().size()))) : std::vector<double>{};
    const auto inMm = value.size() == 1 ? UnitInMm(file, base) : std::nullopt;
    return inMm ? std::optional(value.front() * *inMm) : std::nullopt;
}

std::optional<double> LengthInMm(const StepFileText& file, int measure) {
    for (const char* kind : {"LENGTH_MEASURE_WITH_UNIT", "MEASURE_WITH_UNIT"}) {
        const auto fields = file.Fields(measure, kind);
        if (fields && fields->size() == 2) {
            const auto value = RealsIn(fields->front().substr(std::min(fields->front().find('('), fields->front().size())));
            const auto unit = UnitInMm(file, NumberIn(fields->back()).value_or(0));
            return value.size() == 1 && unit ? std::optional(value.front() * *unit) : std::nullopt;
        }
    }
    return std::nullopt;
}

std::string Ref(int id) { return "#" + std::to_string(id); }

std::string ListOf(const std::vector<int>& ids) {
    std::string out;
    for (const int id : ids) {
        out += (out.empty() ? "" : ",") + Ref(id);
    }
    return "(" + out + ")";
}

std::string RealText(double value) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(15);
    out << std::uppercase << (value == 0.0 ? 0.0 : value);
    auto text = out.str();
    if (text.find('.') == std::string::npos) {
        text.insert(std::min(text.find('E'), text.size()), ".");
    }
    return text;
}

std::string WithoutSpecialLetters(const std::string& text) {
    std::string out;
    const TCollection_ExtendedString letters(text.c_str(), true);
    for (int i = 1; i <= letters.Length(); ++i) {
        const auto letter = static_cast<unsigned>(letters.Value(i));
        if (letter >= 32 && letter < 127) {
            out += static_cast<char>(letter);
        } else {
            std::array<char, 16> number{};
            std::snprintf(number.data(), number.size(), "\\X2\\%04X\\X0\\", letter);
            out += number.data();
        }
    }
    return out;
}

std::string Quoted(const std::string& text) {
    std::string out = "'";
    for (const char c : WithoutSpecialLetters(text)) {
        out += c == '\'' ? "''" : std::string(1, c);
    }
    return out + "'";
}

std::string FromQuoted(std::string_view field) {
    if (field.size() < 2 || field.front() != '\'' || field.back() != '\'') {
        return {};
    }
    field = field.substr(1, field.size() - 2);
    std::string out;
    while (!field.empty()) {
        if (field.starts_with("''") || field.starts_with("\\\\")) {
            out += field.front();
            field.remove_prefix(2);
        } else if (field.starts_with("\\X2\\") && field.find("\\X0\\") != std::string_view::npos) {
            const auto end = field.find("\\X0\\");
            TCollection_ExtendedString letters;
            for (std::size_t at = 4; at + 4 <= end; at += 4) {
                unsigned number = 0;
                std::from_chars(field.data() + at, field.data() + at + 4, number, 16);
                letters += TCollection_ExtendedString(static_cast<char16_t>(number));
            }
            out += TCollection_AsciiString(letters).ToCString();
            field.remove_prefix(end + 4);
        } else {
            out += field.front();
            field.remove_prefix(1);
        }
    }
    return out;
}

std::string WithMark(std::size_t which, const std::string& name) { return std::string(kMark) + std::to_string(which) + kMarkEnd + name; }

std::optional<std::pair<std::size_t, std::string>> FromMark(const std::string& name) {
    const auto end = name.starts_with(kMark) ? name.find(kMarkEnd, kMark.size()) : std::string::npos;
    constexpr std::size_t kMostDigits = 9;
    if (end == std::string::npos || end == kMark.size() || end > kMark.size() + kMostDigits) {
        return std::nullopt;
    }
    std::size_t which = 0;
    for (const char c : name.substr(kMark.size(), end - kMark.size())) {
        if (c < '0' || c > '9') {
            return std::nullopt;
        }
        which = which * 10 + static_cast<std::size_t>(c - '0');
    }
    return std::pair{which, name.substr(end + 1)};
}

} // namespace spark3d::io
