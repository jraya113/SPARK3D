#include "spark3d/mbd/step_annotations.hpp"

#include "hole_rims.hpp"
#include "step_texts.hpp"
#include "tolerance_text.hpp"

#include "spark3d/mbd/hole_callout.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <iterator>
#include <map>
#include <numeric>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

namespace spark3d::mbd {

namespace {

using io::StepAnnotation;
using io::StepSize;
using Shape = Feature::Shape;

constexpr std::array<const char*, 14> kNames{"Straightness", "Flatness", "Roundness", "Cylindricity", "Profile of a line",
                                             "Profile of a surface", "Angularity", "Perpendicularity", "Parallelism", "Position",
                                             "Concentricity", "Symmetry", "Runout", "Total runout"};
static_assert(static_cast<std::size_t>(drawing::Characteristic::TotalRunout) + 1 == kNames.size());
static_assert(static_cast<int>(drawing::Characteristic::TotalRunout) == static_cast<int>(io::ToleranceKind::TotalRunout));
static_assert(static_cast<int>(drawing::Characteristic::Position) == static_cast<int>(io::ToleranceKind::Position));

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

std::string TextureText(const drawing::SurfaceTexture& texture) {
    const auto process = std::find_if(kProcesses.begin(), kProcesses.end(), [&](const auto& entry) { return entry.first == texture.process; });
    return texture.value + (process == kProcesses.end() ? std::string() : std::string(process->second));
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

/// The sizes of the steps of a hole, which other programs can only read one by one. They have no picture of their own.
std::vector<StepAnnotation> StepsOfHole(const Annotation& item, const drawing::Hole& hole, const PartFeatures& part) {
    std::vector<StepAnnotation> out;
    const auto add = [&](StepSize::Kind kind, double value, const std::function<HoleSpan(const Reference&)>& find) {
        StepAnnotation one;
        one.kind = StepAnnotation::Kind::Size;
        for (const auto* walls : {&item.on, &item.also}) {
            for (const auto& wall : value > 0.0 ? *walls : std::vector<Reference>{}) {
                const auto span = find(wall);
                AddItems(one.on, span.from);
                AddItems(one.to, span.to);
            }
        }
        one.size.kind = kind;
        one.size.value = value;
        one.size.notes = {std::string(kStepOfHole)};
        if (!one.on.empty()) {
            out.push_back(std::move(one));
        }
    };
    const auto step = [&part](Shape shape) {
        return [&part, shape](const Reference& wall) {
            const auto face = StepOfHole(wall, shape, part);
            return HoleSpan{face ? ItemsOf(*face, part) : std::vector<kernel::Shape>{}, {}};
        };
    };
    add(StepSize::Kind::Distance, hole.depth, [&](const Reference& wall) { return DepthOfHole(wall, part); });
    add(StepSize::Kind::Diameter, hole.boreDiameter, step(Shape::Cylinder));
    add(StepSize::Kind::Distance, hole.boreDepth, [&](const Reference& wall) { return DepthOfBore(wall, part); });
    add(StepSize::Kind::Diameter, hole.sinkDiameter, [&](const Reference& wall) { return HoleSpan{RimOfSink(wall, part), {}}; });
    add(StepSize::Kind::Angle, hole.sinkAngle, step(Shape::Cone));
    return out;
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
        const auto item = OnEqualHoles(*set.Find(shown.id), part);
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
        std::vector<StepAnnotation> steps;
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
            if (const auto* hole = WholeHoleOf(item, part)) {
                out.size.notes.push_back(std::string(kHole) + HoleLine(*hole, part.Unit(), set.standard));
                steps = StepsOfHole(item, *hole, part);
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
                out.topic = StepAnnotation::Topic::Texture;
                out.text = std::string(kTexture) + TextureText(*texture);
                out.words = {out.text};
            } else if (const auto* weld = std::get_if<drawing::Weld>(&sign)) {
                out.topic = StepAnnotation::Topic::Weld;
                out.text = WeldText(*weld);
                out.words = {out.text};
                if (item.on.size() > 1) {
                    Append(out.on, ItemsOf(item.on[1], part));
                }
            }
        }
        places.emplace(item.id, file.annotations.size());
        file.annotations.push_back(std::move(out));
        std::move(steps.begin(), steps.end(), std::back_inserter(file.annotations));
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

} // namespace spark3d::mbd
