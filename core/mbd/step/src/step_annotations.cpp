#include "spark3d/mbd/step_annotations.hpp"
#include "spark3d/mbd/product_data.hpp"

#include "tolerance_text.hpp"

#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <NCollection_IndexedMap.hxx>
#include <TopExp.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Shape.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <locale>
#include <map>
#include <numeric>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>

namespace spark3d::mbd {

namespace {

using io::StepAnnotation;
using io::StepSize;
using Shape = Feature::Shape;

constexpr std::string_view kGeneral = kGeneralToleranceName;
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
void Draw(const drawing::ModelAnnotation& annotation, const TextLines& textLines, StepAnnotation& to) {
    const auto graphics = drawing::DrawAnnotation(annotation);
    const auto& [right, up] = annotation.frame;
    const Vec3 toward = drawing::TowardViewer(annotation.frame);
    const double unit = annotation.textHeight / drawing::kTextHeight;
    const double depth = annotation.at.x * toward.x + annotation.at.y * toward.y + annotation.at.z * toward.z;
    const auto place = [&](const Vec2& p) {
        return Vec3{(p.u * right.x + p.v * up.x) * unit + depth * toward.x, (p.u * right.y + p.v * up.y) * unit + depth * toward.y,
                    (p.u * right.z + p.v * up.z) * unit + depth * toward.z};
    };
    auto& out = to.lines;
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
    const auto open = out.size();
    for (const auto& fill : graphics.fills) {
        add(fill.points, true);
    }
    for (const auto& label : textLines ? graphics.labels : decltype(graphics.labels){}) {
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
    to.filled = out.size() - open;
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

std::vector<std::string> LinesOf(const std::string& text) {
    std::vector<std::string> out;
    std::istringstream in(text);
    for (std::string line; std::getline(in, line);) {
        out.push_back(line);
    }
    return out;
}

constexpr std::array<std::pair<drawing::SurfaceProcess, std::string_view>, 2> kProcesses{
    {{drawing::SurfaceProcess::Any, ", any process"}, {drawing::SurfaceProcess::NotMachined, ", no material removed"}}};

std::string TextureText(const drawing::SurfaceTexture& texture) {
    const auto process = std::find_if(kProcesses.begin(), kProcesses.end(), [&](const auto& entry) { return entry.first == texture.process; });
    return texture.value + (process == kProcesses.end() ? std::string() : std::string(process->second));
}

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

/// The datum target that a note such as "DATUM TARGET A1" stands for, where its arrow points.
std::optional<io::StepTarget> TargetOf(const Annotation& item, const Note& note, const PartFeatures& part) {
    const auto* face = item.on.size() == 1 && !item.on.front().edge ? part.Find(item.on.front()) : nullptr;
    auto out = face ? TargetFromText(note.text, part.Unit()) : std::nullopt;
    if (out) {
        out->middle = TipOf(item, part);
        out->away = face->shape == Shape::Plane ? face->direction : Vec3{0.0, 0.0, 1.0};
    }
    return out;
}

void Append(std::vector<kernel::Shape>& to, const std::vector<kernel::Shape>& more) { to.insert(to.end(), more.begin(), more.end()); }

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
    case StepSize::Kind::Other: return std::nullopt;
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

} // namespace

std::map<int, std::size_t> AddToFile(const AnnotationSet& set, const PartFeatures& part, const TextLines& textLines, io::AssemblyDocument& file) {
    std::map<int, std::size_t> places;
    if (set.general != GeneralTolerance::None) {
        for (auto& root : file.roots) {
            root.pmi.push_back({std::string(kGeneral), GeneralNote(set, part.Unit())});
        }
    }
    for (const auto& shown : Shown(set, part, true)) {
        const auto& item = *set.Find(shown.id);
        StepAnnotation out;
        out.hasPlane = true;
        out.at = shown.at;
        out.right = shown.frame.right;
        out.up = shown.frame.up;
        Draw(shown, textLines, out);
        if (!item.on.empty()) {
            out.on = ItemsOf(item.on.front(), part);
        }
        for (const auto& other : item.also) {
            Append(out.on, ItemsOf(other, part));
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
            if (const auto count = Trimmed(CountText(item)); !count.empty()) {
                out.size.notes.insert(out.size.notes.begin(), count);
            }
            if (item.on.size() > 1) {
                out.to = ItemsOf(item.on[1], part);
            }
        } else if (const auto* note = std::get_if<Note>(&item.content)) {
            out.words = LinesOf(note->text);
            if (auto target = TargetOf(item, *note, part)) {
                out.kind = StepAnnotation::Kind::Target;
                out.target = std::move(*target);
                out.words.clear();
            }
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
            } else if (const auto* texture = std::get_if<drawing::SurfaceTexture>(&sign)) {
                out.text = std::string(kTexture) + TextureText(*texture);
                out.words = {out.text};
            } else if (const auto* weld = std::get_if<drawing::Weld>(&sign)) {
                out.text = WeldText(*weld);
                out.words = {out.text};
                if (item.on.size() > 1) {
                    Append(out.on, ItemsOf(item.on[1], part));
                }
            }
        }
        places.emplace(item.id, file.annotations.size());
        file.annotations.push_back(std::move(out));
    }
    return places;
}

std::vector<std::size_t> AddPartsToFile(const std::vector<PartAnnotations>& all, const PartFeatures& part, const std::vector<std::string>& bodies,
                                        const TextLines& textLines, io::AssemblyDocument& file) {
    const std::size_t start = file.annotations.size();
    int number = 1; // The assembly itself can have datums too.
    for (const auto& [body, written] : all) {
        const auto at = std::find(bodies.begin(), bodies.end(), body);
        if (at == bodies.end()) {
            continue;
        }
        auto set = written;
        if (set.general != GeneralTolerance::None) {
            file.roots.at(static_cast<std::size_t>(at - bodies.begin())).pmi.push_back({std::string(kGeneral), GeneralNote(set, part.Unit())});
        }
        io::AssemblyDocument own; // Without parts, so that the general tolerance goes to this one alone
        AddToFile(set, part, textLines, own);
        const std::string mark = io::kLetterNumber + std::to_string(++number);
        const std::function<void(io::StepTolerance&)> numbered = [&](io::StepTolerance& tolerance) {
            for (auto& together : tolerance.datums) {
                for (auto& datum : together) {
                    datum.letter += mark;
                }
            }
            std::for_each(tolerance.more.begin(), tolerance.more.end(), numbered);
        };
        for (auto& each : own.annotations) {
            each.text += each.kind == StepAnnotation::Kind::Datum ? mark : std::string();
            each.target.letter += each.kind == StepAnnotation::Kind::Target ? mark : std::string();
            numbered(each.tolerance);
            file.annotations.push_back(std::move(each));
        }
    }
    std::vector<std::size_t> places(file.annotations.size() - start);
    std::iota(places.begin(), places.end(), start);
    return places;
}

namespace {

void ReadContent(const io::StepAnnotation& from, bool& fits, const Bodies& found, const PartFeatures& part, Annotation& item,
                 std::map<std::string, std::string>& letters, const LengthText& length, const std::vector<std::string>& bodies) {
    switch (from.kind) {
    case StepAnnotation::Kind::Size:
        fits = PlaceSize(from, found, part, item);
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
    const LengthText length = [&](double value) {
        return drawing::ToleranceNumber(drawing::NumberText(value / part.Unit(), part.Unit() > 1.0 ? 5 : 4), part.Unit(), set.standard);
    };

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
        ReadContent(from, fits, found, part, item, letters, length, bodies);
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
