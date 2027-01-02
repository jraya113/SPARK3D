#include "spark3d/mbd/step_annotations.hpp"

#include "step_texts.hpp"
#include "tolerance_text.hpp"

#include "spark3d/mbd/hole_callout.hpp"

#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <NCollection_IndexedMap.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Shape.hxx>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::mbd {

namespace {

using io::StepAnnotation;
using io::StepSize;
using Shape = Feature::Shape;

bool Same(const Vec3& a, const Vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; }

drawing::SurfaceTexture TextureFrom(std::string text) {
    drawing::SurfaceTexture out;
    for (const auto& [process, words] : kProcesses) {
        if (text.ends_with(words)) {
            out.process = process;
            text.erase(text.size() - words.size());
        }
    }
    out.value = std::move(text);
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

std::optional<SizeKind> KindFromFile(StepSize::Kind kind) {
    switch (kind) {
    case StepSize::Kind::Distance:
    case StepSize::Kind::Length: return SizeKind::Distance;
    case StepSize::Kind::Diameter:
    case StepSize::Kind::SphereDiameter: return SizeKind::Diameter;
    case StepSize::Kind::Radius:
    case StepSize::Kind::SphereRadius: return SizeKind::Radius;
    case StepSize::Kind::Angle: return SizeKind::Angle;
    case StepSize::Kind::Other: break;
    }
    return std::nullopt;
}

/// The lines of a hole callout that a file has on one
std::string InLines(std::string text) {
    for (auto at = text.find(" / "); at != std::string::npos; at = text.find(" / ", at)) {
        text.replace(at, 3, "\n");
    }
    return text;
}

/// The tolerance and the texts of a size. `off` is how far the size of the file is from that of the model.
void TakeTolerance(const StepSize& from, double off, Size& size) {
    const double upper = from.upper.value_or(0.0);
    const double lower = from.lower.value_or(0.0);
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
        if (note.starts_with(kHole)) {
            continue;
        }
        if (IsCount(note)) {
            size.prefix = note + " ";
        } else {
            size.suffix += " " + note;
        }
    }
}

/// Nothing when the faces do not have such a size, or another one than the file says.
std::optional<Size> SizeFromFile(const StepSize& from, Annotation& annotation, const PartFeatures& part, drawing::DimensionStandard standard) {
    const auto kind = KindFromFile(from.kind);
    if (!kind) {
        return std::nullopt;
    }
    Size size;
    size.kind = *kind;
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
    const bool other = size.kind == SizeKind::Angle && annotation.on.size() == 2 && std::abs(180.0 - value - *nominal) < kSame;
    if (std::abs(off) > kSame && !within && !other) {
        return std::nullopt;
    }
    TakeTolerance(from, off, size);
    const auto written = std::find_if(from.notes.begin(), from.notes.end(), [](const auto& note) { return note.starts_with(kHole); });
    if (written != from.notes.end()) { // Without the features of the hole, its thread is known from this text alone.
        const auto* hole = annotation.on.size() == 1 ? part.HoleAt(annotation.on.front()) : nullptr;
        size.wholeHole = hole && HoleLine(*hole, part.Unit(), standard) == written->substr(kHole.size());
        size.suffix = (size.wholeHole ? std::string() : " " + InLines(written->substr(kHole.size()))) + size.suffix;
    }
    return size;
}

/// What a size says that the model does not have, such as the distance between two faces in one plane. Empty when the
/// file has no number for it either.
std::string SizeText(const StepSize& from, double unit, drawing::DimensionStandard standard) {
    if (from.value == 0.0) {
        return {};
    }
    Size size;
    size.kind = KindFromFile(from.kind).value_or(SizeKind::Distance);
    TakeTolerance(from, 0.0, size);
    drawing::Dimension text;
    text.kind = drawing::DimensionKind::Aligned;
    text.standard = standard;
    text.unit = unit;
    text.decimals = std::clamp(from.decimals, 0, 6);
    text.prefix = size.prefix + (size.kind == SizeKind::Diameter ? "\u00d8" : size.kind == SizeKind::Radius ? "R"
                                                                                                            : "");
    text.suffix = size.suffix;
    if (size.kind == SizeKind::Angle) {
        text.kind = drawing::DimensionKind::Angle;
        text.suffix = "\u00b0" + text.suffix;
    }
    text.reference = size.tolerance == SizeTolerance::Reference;
    text.fit = size.tolerance == SizeTolerance::Fit ? size.fit : std::string();
    text.upper = size.upper;
    text.lower = size.lower;
    text.tolerance = size.tolerance == SizeTolerance::Symmetric   ? drawing::ToleranceKind::Symmetric
                     : size.tolerance == SizeTolerance::Deviation ? drawing::ToleranceKind::Deviation
                     : size.tolerance == SizeTolerance::Limits    ? drawing::ToleranceKind::Limits
                                                                  : drawing::ToleranceKind::None;
    const auto all = drawing::DimensionText(text, from.value);
    return size.tolerance == SizeTolerance::Exact ? "[" + all + "]" : all;
}

/// Finds the two faces or the one that the size of the file is between. Files name every piece of a
/// round face, and all sides of something that has a width.
bool PlaceSize(const StepAnnotation& from, const Bodies& found, const PartFeatures& part, Annotation& item, drawing::DimensionStandard standard) {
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
        // Some files name the edge itself twice, or the one beside it. Only its length tells.
        for (const auto* some : {&first, &second}) {
            for (std::size_t i = 0; twoEnds && from.size.value != 0.0 && i < some->size(); ++i) {
                if ((*some)[i].edge) {
                    ways.push_back({(*some)[i]});
                }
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
        const auto size = SizeFromFile(from.size, one, part, standard);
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

/// Puts the letter of a datum of the file into the texts of a tolerance.
drawing::GeometricTolerance ToleranceFromFile(const io::StepTolerance& from, const std::map<std::string, std::string>& letters, const LengthText& length) {
    drawing::GeometricTolerance out;
    out.characteristic = static_cast<drawing::Characteristic>(from.kind);
    out.diameter = from.diameter;
    out.reach = from.allOver     ? drawing::ToleranceReach::AllOver
                : from.allAround ? drawing::ToleranceReach::AllAround
                                 : drawing::ToleranceReach::Feature;
    out.value = ValueText(from, length);
    const auto datumsOf = [&](const io::StepTolerance& row) {
        std::vector<std::string> names;
        for (const auto& together : row.datums) {
            std::string name;
            for (const auto& datum : together) {
                const auto letter = letters.find(datum.letter);
                name += (name.empty() ? "" : "-") + DatumText(datum, letter == letters.end() ? datum.letter : letter->second, length);
            }
            names.push_back(std::move(name));
        }
        return names;
    };
    out.datums = datumsOf(from);
    for (const auto& row : from.more) {
        out.more.push_back({row.hasOwnSign ? std::optional(static_cast<drawing::Characteristic>(row.kind)) : std::nullopt, row.diameter, ValueText(row, length), datumsOf(row)});
    }
    return out;
}

/// The face of these bodies that a point lies on.
std::optional<Reference> FaceAt(const Vec3& at, const std::vector<std::string>& bodies, const PartFeatures& part) {
    constexpr double kOn = 0.01;
    for (const auto& face : part.Faces()) {
        const Vec3 nearest = part.Nearest(face, at);
        if (std::find(bodies.begin(), bodies.end(), face.body) != bodies.end() && std::hypot(nearest.x - at.x, nearest.y - at.y, nearest.z - at.z) < kOn) {
            return face;
        }
    }
    return std::nullopt;
}

void ReadContent(const io::StepAnnotation& from, bool& fits, const Bodies& found, const PartFeatures& part, Annotation& item,
                 std::map<std::string, std::string>& letters, const LengthText& length, const std::vector<std::string>& bodies, drawing::DimensionStandard standard) {
    switch (from.kind) {
    case StepAnnotation::Kind::Size:
        if (!PlaceSize(from, found, part, item, standard)) {
            auto text = SizeText(from.size, part.Unit(), standard);
            fits = !text.empty() && (fits || from.hasPlane);
            item.on.resize(std::min<std::size_t>(item.on.size(), 1));
            item.content = Note{std::move(text)};
        }
        break;
    case StepAnnotation::Kind::Datum:
        item.content = drawing::Sign(drawing::Datum{letters.at(from.text)});
        break;
    case StepAnnotation::Kind::Tolerance:
        item.content = drawing::Sign(ToleranceFromFile(from.tolerance, letters, length));
        break;
    case StepAnnotation::Kind::Target: {
        const auto letter = letters.find(from.target.letter);
        item.content = Note{TargetText(from.target, letter == letters.end() ? from.target.letter : letter->second, length)};
        if (const auto face = from.target.middle ? FaceAt(*from.target.middle, bodies, part) : std::nullopt) {
            item.on = {*face};
            fits = true;
        }
        break;
    }
    case StepAnnotation::Kind::Text: {
        // The names that other programs give, such as "Note.3", say nothing.
        const bool isNote = from.text.starts_with(kNote);
        if (const auto text = isNote ? from.text.substr(kNote.size()) : from.text; fits && text.starts_with(kTexture)) {
            item.content = drawing::Sign(TextureFrom(text.substr(kTexture.size())));
            break;
        }
        fits = isNote ? fits || from.hasPlane : fits && (from.text.starts_with(kTexture) || from.text.starts_with(kWeld));
        item.content = Note{isNote ? from.text.substr(kNote.size()) : from.text};
        break;
    }
    }
}

/// The other holes of 4X, and the other faces that one tolerance is for.
std::vector<Reference> OthersOf(const io::StepAnnotation& from, const Bodies& found, const PartFeatures& part, const Annotation& item) {
    constexpr std::size_t kMost = 1000;
    if (from.kind == StepAnnotation::Kind::Target || from.kind == StepAnnotation::Kind::Text || item.on.size() != 1) {
        return {};
    }
    std::vector<Reference> out;
    const auto isPieceOf = [&](const Feature& feature, const Reference& face, const Reference& known) {
        const auto* other = part.Find(known);
        return face == known || (other && face.body == known.body && SameRoundFeature(feature, *other));
    };
    const auto* first = part.Find(item.on.front());
    for (const auto& face : found.FindAll(from.on, kMost)) {
        const auto* feature = part.Find(face);
        const bool fits = first && feature && (from.kind != StepAnnotation::Kind::Size || (feature->IsRound() && first->IsRound()));
        const bool isOther = fits && !isPieceOf(*feature, face, item.on.front()) &&
                             std::none_of(out.begin(), out.end(), [&](const auto& known) { return isPieceOf(*feature, face, known); });
        if (isOther) {
            out.push_back(face);
        }
    }
    return out;
}

/// Two faces have two angles that make 180 degrees together. Which one a size shows depends on where its text
/// stands, so the text goes to the other side of a face when the file means the other angle.
void ShowAngleOf(const StepSize& from, const PartFeatures& part, Annotation& item) {
    const auto isShown = [&]() {
        const auto shown = Nominal(item, part);
        return shown && std::abs(*shown - from.value) < 0.0051;
    };
    if (from.kind != StepSize::Kind::Angle || from.value == 0.0 || isShown()) {
        return;
    }
    const Vec3 old = item.offset;
    for (const auto& on : item.on) {
        const auto* face = part.Find(on);
        if (!face || face->shape != Shape::Plane) {
            continue;
        }
        const Vec3 tip = TipOf(item, part);
        const auto& n = face->direction;
        const double above = (tip.x + old.x - face->point.x) * n.x + (tip.y + old.y - face->point.y) * n.y + (tip.z + old.z - face->point.z) * n.z;
        item.offset = {old.x - 2.0 * above * n.x, old.y - 2.0 * above * n.y, old.z - 2.0 * above * n.z};
        if (isShown()) {
            return;
        }
    }
    item.offset = old;
}

/// The letters that the datums of the file get in the document, where some can be taken. All of them first, because a
/// tolerance may come before its datum.
std::map<std::string, std::string> LettersOf(const io::AssemblyDocument& file, AnnotationSet named) {
    std::map<std::string, std::string> letters;
    const auto isTaken = [&](const std::string& letter) {
        return std::any_of(named.items.begin(), named.items.end(), [&](const auto& item) {
            const auto* sign = std::get_if<drawing::Sign>(&item.content);
            const auto* datum = sign ? std::get_if<drawing::Datum>(sign) : nullptr;
            return datum && datum->letter == letter;
        });
    };
    const auto freeLetter = [&](const std::string& wanted) {
        const auto letter = wanted.substr(0, wanted.find(io::kLetterNumber));
        return isTaken(letter) ? NextDatumLetter(named) : letter;
    };
    for (const auto& annotation : file.annotations) {
        if (annotation.kind == StepAnnotation::Kind::Datum) {
            const std::string letter = freeLetter(annotation.text);
            letters.emplace(annotation.text, letter);
            Annotation item;
            item.content = drawing::Sign(drawing::Datum{letter});
            named.items.push_back(std::move(item));
        }
    }

    // Datums that are only named by their targets
    for (const auto& annotation : file.annotations) {
        const auto& letter = annotation.target.letter;
        if (annotation.kind == StepAnnotation::Kind::Target && !letters.contains(letter)) {
            letters.emplace(letter, freeLetter(letter));
            Annotation item;
            item.content = drawing::Sign(drawing::Datum{letters.at(letter)});
            named.items.push_back(std::move(item));
        }
    }
    return letters;
}

} // namespace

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
    auto letters = LettersOf(file, set);
    const LengthText length = [&](double value) {
        return drawing::ToleranceNumber(drawing::NumberText(value / part.Unit(), part.Unit() > 1.0 ? 5 : 4), part.Unit(), set.standard);
    };

    for (const auto& from : file.annotations) {
        if (std::find(from.size.notes.begin(), from.size.notes.end(), kStepOfHole) != from.size.notes.end()) {
            out.ids.push_back(0); // The callout says it already.
            continue;
        }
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
        ReadContent(from, fits, found, part, item, letters, length, bodies, set.standard);
        if (!fits) {
            ++out.leftOut;
            out.ids.push_back(0);
            continue;
        }
        if (from.hasPlane) {
            item.tip = item.on.empty() ? from.at : part.Nearest(item.on.front(), from.at);
            const Vec3 tip = TipOf(item, part);
            item.offset = {from.at.x - tip.x, from.at.y - tip.y, from.at.z - tip.z};
        }
        item.also = OthersOf(from, found, part, item);
        item.id = set.nextId++;
        out.ids.push_back(item.id);
        // A plane of another program may lie across the text or its size.
        if (!from.hasPlane || !Same(item.frame.right, from.right) || !Same(item.frame.up, from.up)) {
            Place(item, part, {}, set.textHeight, Shown(set, part));
        }
        if (from.kind == StepAnnotation::Kind::Size) {
            out.asNotes += std::holds_alternative<Note>(item.content) ? 1 : 0;
            ShowAngleOf(from.size, part, item);
        }
        if (from.kind == StepAnnotation::Kind::Target && from.target.middle && !item.on.empty()) {
            const Vec3 old = TipOf(item, part); // The arrow points at the target, and the text stays.
            item.tip = part.Nearest(item.on.front(), *from.target.middle);
            const Vec3 tip = TipOf(item, part);
            item.offset = {item.offset.x + old.x - tip.x, item.offset.y + old.y - tip.y, item.offset.z + old.z - tip.z};
        }
        set.items.push_back(std::move(item));
        ++out.added;
    }
    out.set = std::move(set);
    return out;
}

} // namespace spark3d::mbd
