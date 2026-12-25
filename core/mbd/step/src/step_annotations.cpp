#include "spark3d/mbd/step_annotations.hpp"

#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <NCollection_IndexedMap.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Shape.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <locale>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace spark3d::mbd {

namespace {

using io::MaterialCondition;
using io::StepAnnotation;
using io::StepSize;
using Shape = Feature::Shape;

constexpr const char* kGeneral = "General tolerance";
// What the texts start with that SPARK3D can read again.
constexpr std::string_view kNote = io::kNoteText;
constexpr std::string_view kTexture = "Surface texture: ";
constexpr std::string_view kWeld = "Weld: ";

constexpr std::array<const char*, 14> kNames{"Straightness", "Flatness", "Roundness", "Cylindricity", "Profile of a line",
                                             "Profile of a surface", "Angularity", "Perpendicularity", "Parallelism", "Position",
                                             "Concentricity", "Symmetry", "Runout", "Total runout"};
static_assert(static_cast<std::size_t>(drawing::Characteristic::TotalRunout) + 1 == kNames.size());
static_assert(static_cast<int>(drawing::Characteristic::TotalRunout) == static_cast<int>(io::ToleranceKind::TotalRunout));
static_assert(static_cast<int>(drawing::Characteristic::Position) == static_cast<int>(io::ToleranceKind::Position));

bool Same(const Vec3& a, const Vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

std::string Trimmed(std::string text) {
    text.erase(0, std::min(text.find_first_not_of(' '), text.size()));
    text.erase(text.find_last_not_of(' ') + 1);
    return text;
}

/// Takes "(M)" or "(L)" off the end.
MaterialCondition TakeCondition(std::string& text) {
    for (const auto& [ending, condition] : {std::pair{"(M)", MaterialCondition::Maximum}, std::pair{"(L)", MaterialCondition::Least}}) {
        if (text.ends_with(ending)) {
            text = Trimmed(text.substr(0, text.size() - 3));
            return condition;
        }
    }
    return MaterialCondition::None;
}

const char* TextOf(MaterialCondition condition) {
    return condition == MaterialCondition::Maximum ? "(M)" : condition == MaterialCondition::Least ? "(L)"
                                                                                                    : "";
}

/// Nothing when the text says more than a number and a condition, such as "0.1/100".
std::optional<io::StepTolerance> ToFile(const drawing::GeometricTolerance& from, double unit) {
    if (!from.more.empty() || from.reach != drawing::ToleranceReach::Feature) {
        return std::nullopt; // The file still shows it and says it in words.
    }
    io::StepTolerance out;
    out.kind = static_cast<io::ToleranceKind>(from.characteristic);
    out.diameter = from.diameter;
    std::string value = Trimmed(from.value);
    out.condition = TakeCondition(value);
    std::replace(value.begin(), value.end(), ',', '.');
    std::istringstream in(value);
    in.imbue(std::locale::classic());
    if (!(in >> out.value) || !in.eof() || out.value < 0.0) {
        return std::nullopt;
    }
    out.value *= unit;
    for (const auto& name : from.datums) {
        auto& together = out.datums.emplace_back();
        std::istringstream letters(name);
        for (std::string letter; std::getline(letters, letter, '-');) {
            letter = Trimmed(letter);
            const auto condition = TakeCondition(letter);
            if (letter.empty()) {
                return std::nullopt;
            }
            together.push_back({letter, condition});
        }
        if (together.empty()) {
            return std::nullopt;
        }
    }
    return out;
}

std::string WeldText(const drawing::Weld& weld) {
    constexpr std::array<const char*, 14> kWelds{"fillet", "square", "V", "bevel", "U", "J", "flare V", "flare bevel", "plug", "spot", "seam", "back", "surfacing", "edge"};
    static_assert(static_cast<std::size_t>(drawing::WeldKind::Edge) + 1 == kWelds.size());
    std::string out(kWeld);
    const auto add = [&](const std::optional<drawing::WeldSign>& side, const char* where) {
        if (!side) {
            return;
        }
        out += out.size() > kWeld.size() ? "; " : "";
        out += std::string(where) + " " + kWelds[static_cast<std::size_t>(side->kind)];
        for (const auto& [text, before] : {std::pair{&side->size, " "}, std::pair{&side->length, " x "}, std::pair{&side->angle, ", "}, std::pair{&side->root, ", root "}}) {
            out += text->empty() ? "" : before + *text;
        }
    };
    add(weld.arrow, "arrow side");
    add(weld.other, "other side");
    out += weld.allAround ? ", all around" : "";
    out += weld.onSite ? ", on site" : "";
    out += weld.tail.empty() ? "" : ", " + weld.tail;
    return out;
}

/// All lines of an annotation, in the model.
std::vector<std::vector<Vec3>> LinesOf(const drawing::ModelAnnotation& annotation, const TextLines& textLines) {
    const auto graphics = drawing::DrawAnnotation(annotation);
    const auto& [right, up] = annotation.frame;
    const Vec3 toward = drawing::TowardViewer(annotation.frame);
    const double unit = annotation.textHeight / drawing::kTextHeight;
    const double depth = annotation.at.x * toward.x + annotation.at.y * toward.y + annotation.at.z * toward.z;
    const auto place = [&](const Vec2& p) {
        return Vec3{(p.u * right.x + p.v * up.x) * unit + depth * toward.x, (p.u * right.y + p.v * up.y) * unit + depth * toward.y,
                    (p.u * right.z + p.v * up.z) * unit + depth * toward.z};
    };
    std::vector<std::vector<Vec3>> out;
    const auto add = [&](const std::vector<Vec2>& points, bool closed) {
        auto& line = out.emplace_back();
        for (const auto& p : points) {
            line.push_back(place(p));
        }
        if (closed && !points.empty()) {
            line.push_back(place(points.front()));
        }
    };
    for (const auto& stroke : graphics.strokes) {
        const auto& points = stroke.curve.points;
        if (stroke.pen != drawing::Pen::Hidden) {
            add(points, false);
            continue;
        }
        for (std::size_t i = 0; i + 1 < points.size(); ++i) { // The dashed line of an ISO weld symbol
            const Vec2& a = points[i];
            const Vec2& b = points[i + 1];
            const int dashes = std::max(1, static_cast<int>(std::lround(std::hypot(b.u - a.u, b.v - a.v) / 2.4)));
            const auto at = [&](double t) { return Vec2{a.u + t * (b.u - a.u), a.v + t * (b.v - a.v)}; };
            for (int dash = 0; dash < dashes; ++dash) {
                add({at(static_cast<double>(dash) / dashes), at((dash + 0.6) / dashes)}, false);
            }
        }
    }
    for (const auto& fill : graphics.fills) {
        add(fill.points, true);
    }
    if (!textLines) {
        return out;
    }
    for (const auto& label : graphics.labels) {
        auto lines = textLines(label.text, label.height, label.bold);
        double width = 0.0;
        for (const auto& line : lines) {
            for (const auto& p : line) {
                width = std::max(width, p.u);
            }
        }
        const double back = label.align == drawing::Align::Left ? 0.0 : label.align == drawing::Align::Center ? 0.5 * width
                                                                                                              : width;
        const double c = std::cos(label.angle);
        const double s = std::sin(label.angle);
        for (auto& line : lines) {
            for (auto& p : line) {
                p = {label.at.u + c * (p.u - back) - s * p.v, label.at.v + s * (p.u - back) + c * p.v};
            }
            add(line, false);
        }
    }
    return out;
}

StepSize SizeToFile(const Size& size, double nominal, const std::vector<Reference>& on, const PartFeatures& part) {
    StepSize out;
    const auto* feature = part.Find(on.at(0));
    const bool isBall = feature && feature->shape == Shape::Sphere;
    switch (size.kind) {
    case SizeKind::Distance: out.kind = on.size() == 1 ? StepSize::Kind::Length : StepSize::Kind::Distance; break;
    case SizeKind::Diameter: out.kind = isBall ? StepSize::Kind::SphereDiameter : StepSize::Kind::Diameter; break;
    case SizeKind::Radius: out.kind = isBall ? StepSize::Kind::SphereRadius : StepSize::Kind::Radius; break;
    case SizeKind::Angle: out.kind = StepSize::Kind::Angle; break;
    }
    out.value = nominal;
    out.decimals = size.decimals;
    out.exact = size.tolerance == SizeTolerance::Exact;
    out.reference = size.tolerance == SizeTolerance::Reference;
    if (size.tolerance == SizeTolerance::Fit) {
        out.fit = size.fit;
    } else if (size.tolerance == SizeTolerance::Symmetric || size.tolerance == SizeTolerance::Deviation || size.tolerance == SizeTolerance::Limits) {
        out.upper = size.upper;
        out.lower = size.tolerance == SizeTolerance::Symmetric ? -size.upper : size.lower;
        out.asLimits = size.tolerance == SizeTolerance::Limits;
    }
    for (const auto& note : {Trimmed(size.prefix), Trimmed(size.suffix)}) {
        if (!note.empty()) {
            out.notes.push_back(note);
        }
    }
    return out;
}

/// The face or edge, and for a hole also the other pieces of it.
std::vector<kernel::Shape> ItemsOf(const Reference& reference, const PartFeatures& part) {
    const auto* feature = part.Find(reference);
    if (!feature) {
        return {};
    }
    std::vector<kernel::Shape> out{part.ShapeOf(reference)};
    if (!reference.edge && feature->shape == Shape::Cylinder) {
        for (const auto& other : part.Faces()) {
            const auto* piece = other.body == reference.body && other != reference ? part.Find(other) : nullptr;
            if (piece && SameRoundFeature(*feature, *piece)) {
                out.push_back(part.ShapeOf(other));
            }
        }
    }
    return out;
}

/// Finds the face or edge of the document that a part of the file has become.
class Bodies {
public:
    Bodies(const io::AssemblyDocument& file, const std::vector<std::string>& bodies, const document::ICommandSession& session) {
        for (std::size_t i = 0; i < std::min(file.roots.size(), bodies.size()); ++i) {
            const auto shape = session.GetBodyShape(bodies[i]);
            auto& body = bodies_.emplace_back();
            body.id = bodies[i];
            const auto& inFile = kernel::OcctShape(file.roots[i].shape);
            TopExp::MapShapes(inFile, TopAbs_FACE, body.faces);
            TopExp::MapShapes(inFile, TopAbs_EDGE, body.edges);
            Items faces;
            Items edges;
            if (shape) {
                TopExp::MapShapes(kernel::OcctShape(shape.value), TopAbs_FACE, faces);
                TopExp::MapShapes(kernel::OcctShape(shape.value), TopAbs_EDGE, edges);
            }
            if (faces.Extent() != body.faces.Extent() || edges.Extent() != body.edges.Extent()) {
                bodies_.pop_back(); // The document has changed it, so the order says nothing.
                continue;
            }
            for (const auto& face : session.ListFaces(body.id)) {
                body.faceIds.emplace(face.currentIndex + 1, face.id);
            }
            for (const auto& edge : session.ListEdges(body.id)) {
                body.edgeIds.emplace(edge.currentIndex + 1, edge.id);
            }
        }
    }

    [[nodiscard]] std::optional<Reference> Find(const std::vector<kernel::Shape>& items) const {
        const auto all = FindAll(items, 1);
        return all.empty() ? std::nullopt : std::optional(all.front());
    }

    [[nodiscard]] std::vector<Reference> FindAll(const std::vector<kernel::Shape>& items, std::size_t most) const {
        std::vector<Reference> out;
        for (const auto& item : items) {
            const auto& shape = kernel::OcctShape(item);
            for (const auto& body : bodies_) {
                for (const bool edge : {false, true}) {
                    const int index = shape.IsNull() ? 0 : (edge ? body.edges : body.faces).FindIndex(shape);
                    const auto& ids = edge ? body.edgeIds : body.faceIds;
                    if (const auto id = ids.find(index); index > 0 && id != ids.end()) {
                        out.push_back({body.id, id->second, edge});
                        if (out.size() >= most) {
                            return out;
                        }
                    }
                }
            }
        }
        return out;
    }

private:
    using Items = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;
    struct Body {
        std::string id;
        Items faces;
        Items edges;
        std::map<int, std::string> faceIds;
        std::map<int, std::string> edgeIds;
    };
    std::vector<Body> bodies_;
};

bool IsCount(const std::string& note) {
    const auto digits = note.find_first_not_of("0123456789");
    return digits != 0 && digits != std::string::npos && (note[digits] == 'x' || note[digits] == 'X') && digits + 1 == note.size();
}

/// Nothing when the faces do not have such a size, or another one than the file says.
std::optional<Size> SizeFromFile(const StepSize& from, Annotation& annotation, const PartFeatures& part) {
    Size size;
    switch (from.kind) {
    case StepSize::Kind::Distance:
    case StepSize::Kind::Length: size.kind = SizeKind::Distance; break;
    case StepSize::Kind::Diameter:
    case StepSize::Kind::SphereDiameter: size.kind = SizeKind::Diameter; break;
    case StepSize::Kind::Radius:
    case StepSize::Kind::SphereRadius: size.kind = SizeKind::Radius; break;
    case StepSize::Kind::Angle: size.kind = SizeKind::Angle; break;
    }
    size.decimals = std::clamp(from.decimals, 0, 6);
    const auto possible = PossibleSizes(annotation.on, part);
    if (std::find(possible.begin(), possible.end(), size.kind) == possible.end()) {
        return std::nullopt;
    }
    annotation.content = size;
    auto nominal = Nominal(annotation, part);
    if (!nominal) { // The plane of the file does not suit it.
        annotation.frame = ChooseFrame(annotation, part, {});
        nominal = Nominal(annotation, part);
    }
    if (!nominal) {
        return std::nullopt;
    }
    const double value = from.value;
    const double upper = from.upper.value_or(0.0);
    const double lower = from.lower.value_or(0.0);
    // A file can leave out the number, which the model has anyway.
    const double off = value == 0.0 ? 0.0 : value - *nominal;
    constexpr double kSame = 0.0051; // Files may hold rounded sizes.
    const bool within = from.asLimits && off + upper > -kSame && off + lower < kSame;
    const bool other = size.kind == SizeKind::Angle && std::abs(180.0 - value - *nominal) < kSame;
    if (std::abs(off) > kSame && !within && !other) {
        return std::nullopt;
    }
    if (from.exact || from.reference) {
        size.tolerance = from.exact ? SizeTolerance::Exact : SizeTolerance::Reference;
    } else if (!from.fit.empty()) {
        size.tolerance = SizeTolerance::Fit;
        size.fit = from.fit;
    } else if (from.asLimits) {
        size.tolerance = SizeTolerance::Limits;
        size.upper = upper + off;
        size.lower = lower + off;
    } else if (from.upper) {
        const bool symmetric = std::abs(upper + lower) < 1.0e-9;
        size.tolerance = symmetric ? SizeTolerance::Symmetric : SizeTolerance::Deviation;
        size.upper = upper;
        size.lower = lower;
    }
    for (const auto& note : from.notes) {
        if (IsCount(note)) {
            size.prefix = note + " ";
        } else {
            size.suffix += " " + note;
        }
    }
    return size;
}

/// Finds the two faces or the one that the size of the file is between. Files name every piece of a
/// round face, and all sides of something that has a width.
bool PlaceSize(const StepAnnotation& from, const Bodies& found, const PartFeatures& part, Annotation& item) {
    constexpr std::size_t kMost = 16; // Pieces to try
    const auto first = found.FindAll(from.on, kMost);
    const auto second = found.FindAll(from.to, kMost);
    std::vector<std::vector<Reference>> ways;
    const bool twoEnds = from.size.kind == StepSize::Kind::Distance || from.size.kind == StepSize::Kind::Length || from.size.kind == StepSize::Kind::Angle;
    if (!second.empty()) {
        for (const auto& a : first) {
            for (const auto& b : second) {
                ways.push_back({a, b});
            }
        }
    } else {
        for (const auto& a : first) {
            ways.push_back({a});
        }
        for (std::size_t i = 0; twoEnds && i < first.size(); ++i) {
            for (std::size_t j = i + 1; j < first.size(); ++j) {
                ways.push_back({first[i], first[j]});
            }
        }
    }
    std::optional<Annotation> best;
    double nominal = 0.0;
    for (const auto& way : ways) {
        Annotation one = item;
        one.on = way;
        const auto size = SizeFromFile(from.size, one, part);
        if (!size) {
            continue;
        }
        one.content = *size;
        const double value = Nominal(one, part).value_or(0.0);
        if (!best) {
            best = std::move(one);
            nominal = value;
        } else if (from.size.value == 0.0 && std::abs(value - nominal) > 0.0051) {
            return false; // The file does not say which of them it means.
        }
        if (from.size.value != 0.0) {
            break;
        }
    }
    if (best) {
        item = std::move(*best);
    }
    return best.has_value();
}

} // namespace

void AddToFile(const AnnotationSet& set, const PartFeatures& part, const TextLines& textLines, io::AssemblyDocument& file) {
    if (set.general != GeneralTolerance::None) {
        for (auto& root : file.roots) {
            root.pmi.push_back({kGeneral, GeneralNote(set, part.Unit())});
        }
    }
    for (const auto& shown : Shown(set, part, true)) {
        const auto& item = *set.Find(shown.id);
        StepAnnotation out;
        out.hasPlane = true;
        out.at = shown.at;
        out.right = shown.frame.right;
        out.up = shown.frame.up;
        out.lines = LinesOf(shown, textLines);
        if (!item.on.empty()) {
            out.on = ItemsOf(item.on.front(), part);
        }
        const auto describe = [&]() { return Describe(item, part, set.standard); };
        if (const auto* size = std::get_if<Size>(&item.content)) {
            const auto nominal = Nominal(item, part);
            if (!nominal) {
                continue; // Its face is gone, so there is no size to write.
            }
            out.kind = StepAnnotation::Kind::Size;
            out.text = describe();
            out.size = SizeToFile(*size, *nominal, item.on, part);
            if (item.on.size() > 1) {
                out.to = ItemsOf(item.on[1], part);
            }
        } else if (const auto* note = std::get_if<Note>(&item.content)) {
            out.text = std::string(kNote);
            for (const char c : note->text) {
                out.text += c == '\n' ? std::string(" / ") : std::string(1, c);
            }
        } else {
            const auto& sign = std::get<drawing::Sign>(item.content);
            if (const auto* datum = std::get_if<drawing::Datum>(&sign)) {
                out.kind = StepAnnotation::Kind::Datum;
                out.text = datum->letter;
            } else if (const auto* tolerance = std::get_if<drawing::GeometricTolerance>(&sign)) {
                out.text = std::string(kNames[static_cast<std::size_t>(tolerance->characteristic)]) + " " + describe();
                if (auto exact = ToFile(*tolerance, part.Unit())) {
                    out.kind = StepAnnotation::Kind::Tolerance;
                    out.tolerance = std::move(*exact);
                }
            } else if (std::holds_alternative<drawing::SurfaceTexture>(sign)) {
                out.text = std::string(kTexture) + describe();
            } else if (const auto* weld = std::get_if<drawing::Weld>(&sign)) {
                out.text = WeldText(*weld);
                if (item.on.size() > 1) {
                    const auto other = ItemsOf(item.on[1], part);
                    out.on.insert(out.on.end(), other.begin(), other.end());
                }
            }
        }
        file.annotations.push_back(std::move(out));
    }
}

FromFile ReadFromFile(const io::AssemblyDocument& file, const std::vector<std::string>& bodies,
                      const document::ICommandSession& session, AnnotationSet set) {
    FromFile out;
    const Bodies found(file, bodies, session);
    const PartFeatures part(session);
    const bool isFirst = set.items.empty();
    if (isFirst) {
        set.textHeight = SuggestTextHeight(part.Box());
        for (const auto& root : file.roots) {
            for (const auto& entry : root.pmi) {
                const auto known = std::find_if(kGeneralTolerances.begin(), kGeneralTolerances.end(), [&](auto value) {
                    return *GeneralToleranceText(value) != '\0' && entry.name == kGeneral && entry.text == GeneralToleranceText(value);
                });
                set.general = known == kGeneralTolerances.end() ? set.general : *known;
            }
        }
    }
    // All letters first, because a tolerance may come before its datum.
    std::map<std::string, std::string> letters;
    AnnotationSet named = set;
    const auto isTaken = [&](const std::string& letter) {
        return std::any_of(named.items.begin(), named.items.end(), [&](const auto& item) {
            const auto* sign = std::get_if<drawing::Sign>(&item.content);
            const auto* datum = sign ? std::get_if<drawing::Datum>(sign) : nullptr;
            return datum && datum->letter == letter;
        });
    };
    for (const auto& annotation : file.annotations) {
        if (annotation.kind == StepAnnotation::Kind::Datum) {
            const std::string letter = isTaken(annotation.text) ? NextDatumLetter(named) : annotation.text;
            letters.emplace(annotation.text, letter);
            Annotation item;
            item.content = drawing::Sign(drawing::Datum{letter});
            named.items.push_back(std::move(item));
        }
    }

    for (const auto& from : file.annotations) {
        Annotation item;
        const auto on = found.Find(from.on);
        const auto to = found.Find(from.to);
        if (on) {
            item.on.push_back(*on);
        }
        if (to) {
            item.on.push_back(*to);
        }
        if (from.hasPlane) {
            item.frame = {from.right, from.up};
        }
        bool fits = on.has_value();
        switch (from.kind) {
        case StepAnnotation::Kind::Size:
            fits = PlaceSize(from, found, part, item);
            break;
        case StepAnnotation::Kind::Datum:
            item.content = drawing::Sign(drawing::Datum{letters.at(from.text)});
            break;
        case StepAnnotation::Kind::Tolerance: {
            drawing::GeometricTolerance tolerance;
            tolerance.characteristic = static_cast<drawing::Characteristic>(from.tolerance.kind);
            tolerance.diameter = from.tolerance.diameter;
            tolerance.value = drawing::ToleranceNumber(drawing::NumberText(from.tolerance.value / part.Unit(), part.Unit() > 1.0 ? 5 : 4), part.Unit(), set.standard) + TextOf(from.tolerance.condition);
            for (const auto& together : from.tolerance.datums) {
                std::string name;
                for (const auto& datum : together) {
                    const auto letter = letters.find(datum.letter);
                    name += (name.empty() ? "" : "-") + (letter == letters.end() ? datum.letter : letter->second) + TextOf(datum.condition);
                }
                tolerance.datums.push_back(std::move(name));
            }
            item.content = drawing::Sign(std::move(tolerance));
            break;
        }
        case StepAnnotation::Kind::Text: {
            // The names that other programs give, such as "Note.3", say nothing.
            const bool isNote = from.text.starts_with(kNote);
            fits = isNote ? fits || from.hasPlane : fits && (from.text.starts_with(kTexture) || from.text.starts_with(kWeld));
            item.content = Note{isNote ? from.text.substr(kNote.size()) : from.text};
            break;
        }
        }
        if (!fits) {
            ++out.leftOut;
            continue;
        }
        if (from.hasPlane) {
            item.tip = item.on.empty() ? from.at : part.Nearest(item.on.front(), from.at);
            const Vec3 tip = TipOf(item, part);
            item.offset = {from.at.x - tip.x, from.at.y - tip.y, from.at.z - tip.z};
        }
        item.id = set.nextId++;
        // A plane of another program may lie across the text or its size.
        if (!from.hasPlane || !Same(item.frame.right, from.right) || !Same(item.frame.up, from.up)) {
            Place(item, part, {}, set.textHeight, Shown(set, part));
        }
        set.items.push_back(std::move(item));
        ++out.added;
    }
    out.set = std::move(set);
    return out;
}

} // namespace spark3d::mbd
