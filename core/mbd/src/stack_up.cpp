#include "spark3d/mbd/stack_up.hpp"

#include "math.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/mbd/checks.hpp"
#include "spark3d/package/json_numbers.hpp"

#include <BRepExtrema_DistShapeShape.hxx>
#include <TopoDS_Shape.hxx>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <limits>
#include <queue>
#include <random>
#include <set>
#include <sstream>
#include <tuple>
#include <utility>

namespace spark3d::mbd {

using namespace math;
using nlohmann::json;
using Kind = Contributor::Kind;
using Shape = Feature::Shape;

namespace {

constexpr double kSamePlace = 1.0e-4; // mm
constexpr std::array<const char*, 3> kSpreads{"normal", "triangle", "even"};

json ToJson(const Reference& reference) {
    json out{{"body", reference.body}, {reference.edge ? "edge" : "face", reference.item}};
    return out;
}

Reference ReferenceFrom(const json& j) {
    const bool edge = j.contains("edge");
    return {j.at("body").get<std::string>(), j.at(edge ? "edge" : "face").get<std::string>(), edge};
}

std::string Number(double value) {
    return drawing::NumberText(value, 4);
}

// --- What there is in the model ---

/// The annotations of this document, or those in the file of a part of the assembly.
struct Layer {
    AnnotationSet set;
    std::string prefix; // Of keys and names. Empty for this document
    bool own = false;
};

struct Face {
    Reference reference;
    const Feature* feature = nullptr;
};

/// A place along the way: a plane square to it, or an axis or edge that crosses it. Faces of one body
/// at the same level count as one. A hole and a face at the same level do not.
struct Node {
    std::string body;
    double at = 0.0;
    bool isAxis = false;
    Vec3 point{}; // On the axis
    Vec3 axis{};
    std::vector<Reference> on;
    int exact = -1; // The node where it should be, by exact sizes
    bool isDatum = false;
    std::optional<Contributor> geometric; // How far it may be from there
};

struct Link {
    int to = 0;
    double cost = 0.0;
    int step = -1; // In Graph::steps. -1 for nothing to add
    bool forward = true;
};

struct Graph {
    Vec3 way{};
    std::vector<Node> nodes;
    std::vector<std::vector<Link>> links;
    std::vector<Contributor> steps;
    std::map<std::string, std::map<double, int>> planes;
    std::map<std::string, std::vector<int>> axes;
    std::map<std::string, int> hubs; // One for each body, joined to all its nodes
};

Contributor Turned(Contributor step) {
    step.nominal = -step.nominal;
    step.limits = {-step.limits.lower, -step.limits.upper};
    return step;
}

double Deviation(const Contributor& step, double capability) {
    const double half = 0.5 * step.limits.Width();
    switch (step.spread) {
    case Spread::Normal: return half / (3.0 * std::max(capability, 1.0e-3));
    case Spread::Triangle: return half / std::sqrt(6.0);
    case Spread::Even: return half / std::sqrt(3.0);
    }
    return 0.0;
}

/// Share of a normal distribution below this many standard deviations.
double Below(double deviations) {
    return 0.5 * std::erfc(-deviations / std::sqrt(2.0));
}

/// The standard library's distributions differ from one system to the next, so this one does not use them.
class Chance {
public:
    double Even() { return (static_cast<double>(engine_() >> 11U) + 0.5) * 0x1.0p-53; }
    double Normal() {
        if (hasSpare_) {
            hasSpare_ = false;
            return spare_;
        }
        const double radius = std::sqrt(-2.0 * std::log(Even()));
        const double angle = 2.0 * kPi * Even();
        spare_ = radius * std::sin(angle);
        hasSpare_ = true;
        return radius * std::cos(angle);
    }

private:
    std::mt19937_64 engine_{20250101};
    double spare_ = 0.0;
    bool hasSpare_ = false;
};

void Simulate(const StackUp& stack, StackResult& out) {
    constexpr std::size_t kCount = 100000;
    constexpr std::size_t kBars = 40;
    std::vector<double> all(kCount, out.mean);
    Chance chance;
    for (const auto& step : out.chain) {
        const double half = 0.5 * step.limits.Width();
        if (half <= 0.0) {
            continue;
        }
        const double deviation = Deviation(step, stack.capability);
        for (double& value : all) {
            switch (step.spread) {
            case Spread::Normal: value += deviation * chance.Normal(); break;
            case Spread::Triangle: value += half * (chance.Even() + chance.Even() - 1.0); break;
            case Spread::Even: value += half * (2.0 * chance.Even() - 1.0); break;
            }
        }
    }
    std::sort(all.begin(), all.end());
    const auto left = static_cast<std::size_t>(std::llround(Below(-3.0) * static_cast<double>(kCount)));
    out.simulatedLowest = all[left];
    out.simulatedHighest = all[kCount - 1 - left];
    out.histogramFrom = all.front();
    out.histogramTo = all.back();
    const double width = out.histogramTo - out.histogramFrom;
    if (width > 1.0e-12) {
        out.histogram.assign(kBars, 0);
        for (const double value : all) {
            const auto bar = static_cast<std::size_t>((value - out.histogramFrom) / width * static_cast<double>(kBars));
            ++out.histogram[std::min(bar, kBars - 1)];
        }
    }
    if (stack.lowest || stack.highest) {
        const auto outside = std::count_if(all.begin(), all.end(), [&](double value) {
            return (stack.lowest && value < *stack.lowest) || (stack.highest && value > *stack.highest);
        });
        out.simulatedRejected = static_cast<double>(outside) / static_cast<double>(kCount);
    }
}

void WorkOut(const StackUp& stack, StackResult& out) {
    double variance = 0.0;
    double width = 0.0;
    for (const auto& step : out.chain) {
        out.nominal += step.nominal;
        out.lowest += step.nominal + step.limits.lower;
        out.highest += step.nominal + step.limits.upper;
        out.mean += step.nominal + step.limits.Middle();
        const double deviation = Deviation(step, stack.capability);
        variance += deviation * deviation;
        width += step.limits.Width();
    }
    for (auto& step : out.chain) {
        const double deviation = Deviation(step, stack.capability);
        step.worstShare = width > 0.0 ? step.limits.Width() / width : 0.0;
        step.statisticalShare = variance > 0.0 ? deviation * deviation / variance : 0.0;
    }
    out.deviation = std::sqrt(variance);
    out.statisticalLowest = out.mean - 3.0 * out.deviation;
    out.statisticalHighest = out.mean + 3.0 * out.deviation;
    Simulate(stack, out);

    if (!stack.lowest && !stack.highest) {
        return;
    }
    const auto fits = [&](double low, double high) {
        constexpr double kRounding = 1.0e-9;
        return (!stack.lowest || low >= *stack.lowest - kRounding) && (!stack.highest || high <= *stack.highest + kRounding);
    };
    out.fitsWorst = fits(out.lowest, out.highest);
    out.fitsStatistical = fits(out.statisticalLowest, out.statisticalHighest);
    const double infinite = std::numeric_limits<double>::infinity();
    const double below = stack.lowest ? out.mean - *stack.lowest : infinite;
    const double above = stack.highest ? *stack.highest - out.mean : infinite;
    if (out.deviation > 0.0) {
        out.rejected = (stack.lowest ? Below(-below / out.deviation) : 0.0) + (stack.highest ? Below(-above / out.deviation) : 0.0);
        out.cpk = std::min(below, above) / (3.0 * out.deviation);
        if (stack.lowest && stack.highest) {
            out.cp = (*stack.highest - *stack.lowest) / (6.0 * out.deviation);
        }
    } else {
        out.rejected = below < 0.0 || above < 0.0 ? 1.0 : 0.0;
    }
    if (stack.lowest && stack.highest) {
        out.shift = 0.5 * (*stack.lowest + *stack.highest) - out.mean;
    }
    if (width > 0.0 && std::min(below, above) > 0.0) {
        out.scale = std::min(below, above) / (0.5 * width);
    }
}

bool Locates(const drawing::GeometricTolerance& tolerance) {
    using drawing::Characteristic;
    switch (tolerance.characteristic) {
    case Characteristic::Position:
    case Characteristic::Symmetry:
    case Characteristic::Concentricity:
    case Characteristic::Runout:
    case Characteristic::TotalRunout:
    case Characteristic::LineProfile:
    case Characteristic::SurfaceProfile:
        return !tolerance.datums.empty(); // Without a datum it limits only the form.
    default:
        return false;
    }
}

/// Whether two faces come this close to each other.
bool Meet(const PartFeatures& part, const Reference& a, const Reference& b, double within) {
    const TopoDS_Shape first = kernel::OcctShape(part.ShapeOf(a));
    const TopoDS_Shape second = kernel::OcctShape(part.ShapeOf(b));
    if (first.IsNull() || second.IsNull()) {
        return false;
    }
    const BRepExtrema_DistShapeShape distance(first, second);
    return distance.IsDone() && distance.Value() <= within;
}

} // namespace

struct StackModel::Impl {
    const PartFeatures& part;
    std::vector<Layer> layers;
    std::map<std::string, std::string> names;     // Of the bodies
    std::map<std::string, std::size_t> layerOf;   // Of the bodies
    std::vector<Face> faces;
    mutable std::optional<Graph> graph; // For the last direction that was asked for

    explicit Impl(const PartFeatures& features)
        : part(features) {}

    void Read(const document::ICommandSession& session, const AnnotationSet& set) {
        layers.push_back({set, {}, true});
        for (const auto& reference : part.Faces()) {
            if (const Feature* feature = part.Find(reference)) {
                faces.push_back({reference, feature});
            }
        }
        const auto features = session.ListFeatures();
        std::set<std::string> used;
        for (const auto& body : session.ListBodies()) {
            std::string name = body.id;
            layerOf[body.id] = 0;
            const auto placed = document::ComponentOfBody(features, body.id);
            if (placed.component && placed.component->component) {
                const auto& file = *placed.component->component;
                name = placed.component->name.empty() ? file.name : placed.component->name;
                if (!used.insert(name).second) {
                    name += " (" + body.id + ")";
                }
                const auto record = file.records.find(kAnnotationsRecord);
                if (auto own = record == file.records.end() ? kernel::Result<AnnotationSet>::Failure("none") : Parse(record->second)) {
                    layerOf[body.id] = layers.size();
                    layers.push_back({InAssembly(std::move(own.value), file, session, body.id), body.id, false});
                }
            }
            names[body.id] = name;
        }
    }

    /// The same annotations on the faces that the part has in the assembly.
    static AnnotationSet InAssembly(AnnotationSet set, const document::ComponentPart& file, const document::ICommandSession& session, const std::string& body) {
        const auto match = [](const std::vector<std::string>& ids, const auto& now) {
            std::map<std::string, std::string> out;
            if (ids.size() == now.size()) { // Otherwise the assembly has changed the part, for example with a hole.
                for (const auto& each : now) {
                    if (each.currentIndex >= 0 && static_cast<std::size_t>(each.currentIndex) < ids.size()) {
                        out.emplace(ids[static_cast<std::size_t>(each.currentIndex)], each.id);
                    }
                }
            }
            return out;
        };
        const auto faces = match(file.faceIds, session.ListFaces(body));
        const auto edges = match(file.edgeIds, session.ListEdges(body));
        std::erase_if(set.items, [&](Annotation& item) {
            for (auto& on : item.on) {
                const auto& ids = on.edge ? edges : faces;
                const auto found = ids.find(on.item);
                if (found == ids.end()) {
                    return true;
                }
                on.item = found->second;
                on.body = body;
            }
            return item.on.empty();
        });
        return set;
    }

    [[nodiscard]] std::string NameOf(const std::string& body) const {
        const auto it = names.find(body);
        return it == names.end() ? body : it->second;
    }
    [[nodiscard]] std::string KeyOf(const Layer& layer, const Annotation& item) const {
        return (layer.own ? std::string("annotation:") : layer.prefix + ":") + std::to_string(item.id);
    }
    [[nodiscard]] std::string TextOf(const Layer& layer, const Annotation& item) const {
        const std::string text = Describe(item, part);
        return layer.own ? text : NameOf(layer.prefix) + ": " + text;
    }
    [[nodiscard]] GeneralTolerance GeneralOf(const std::string& body) const {
        const auto it = layerOf.find(body);
        const auto own = it == layerOf.end() ? GeneralTolerance::None : layers[it->second].set.general;
        return own == GeneralTolerance::None ? layers[0].set.general : own;
    }

    // --- The graph for one direction ---

    static int AddNode(Graph& g, Node node) {
        g.nodes.push_back(std::move(node));
        g.links.emplace_back();
        return static_cast<int>(g.nodes.size()) - 1;
    }
    static void Join(Graph& g, int a, int b, double cost, int step) {
        g.links[static_cast<std::size_t>(a)].push_back({b, cost, step, true});
        g.links[static_cast<std::size_t>(b)].push_back({a, cost, step, false});
    }
    static int AddStep(Graph& g, Contributor step) {
        g.steps.push_back(std::move(step));
        return static_cast<int>(g.steps.size()) - 1;
    }
    static Node& At(Graph& g, int index) { return g.nodes[static_cast<std::size_t>(index)]; }

    static int NodeFor(Graph& g, const Reference& reference, bool isAxis, const Vec3& point, const Vec3& axis) {
        const double at = Dot(point, g.way);
        int found = -1;
        auto& planes = g.planes[reference.body];
        auto& axes = g.axes[reference.body];
        if (isAxis) {
            const auto same = std::find_if(axes.begin(), axes.end(), [&](int index) {
                const Node& node = At(g, index);
                return std::abs(node.at - at) < kSamePlace && Parallel(node.axis, axis) && FromAxis(point, node.point, node.axis) < kSamePlace;
            });
            found = same == axes.end() ? -1 : *same;
        } else if (const auto same = planes.lower_bound(at - kSamePlace); same != planes.end() && same->first < at + kSamePlace) {
            found = same->second;
        }
        if (found < 0) {
            found = AddNode(g, {reference.body, at, isAxis, point, axis, {}, -1, false, {}});
            if (isAxis) {
                axes.push_back(found);
            } else {
                planes.emplace(at, found);
            }
            auto hub = g.hubs.find(reference.body);
            if (hub == g.hubs.end()) {
                hub = g.hubs.emplace(reference.body, AddNode(g, {})).first;
            }
            Join(g, found, hub->second, 10.0, -1); // Dear, so that written sizes come first
        }
        auto& on = At(g, found).on;
        if (std::find(on.begin(), on.end(), reference) == on.end()) {
            on.push_back(reference);
        }
        return found;
    }

    /// Where a face or an edge lies along the way. Nothing when it is not square to it.
    std::optional<int> NodeOf(Graph& g, const Reference& reference) const {
        const Feature* feature = part.Find(reference);
        if (!feature) {
            return std::nullopt;
        }
        const bool along = Parallel(feature->direction, g.way);
        const bool across = Square(feature->direction, g.way);
        switch (feature->shape) {
        case Shape::Plane:
            return along ? std::optional(NodeFor(g, reference, false, feature->point, {})) : std::nullopt;
        case Shape::StraightEdge:
            return across ? std::optional(NodeFor(g, reference, false, feature->point, {})) : std::nullopt;
        case Shape::Cylinder:
        case Shape::Cone:
        case Shape::Torus:
            return across ? std::optional(NodeFor(g, reference, true, feature->point, feature->direction)) : std::nullopt;
        case Shape::RoundEdge:
            return across  ? std::optional(NodeFor(g, reference, true, feature->point, feature->direction))
                   : along ? std::optional(NodeFor(g, reference, false, feature->point, {}))
                           : std::nullopt;
        default:
            return std::nullopt;
        }
    }

    /// The place where exact sizes put it.
    static int ExactOf(Graph& g, int index) {
        if (At(g, index).exact < 0) {
            Node twin = At(g, index);
            twin.exact = -1;
            const int made = AddNode(g, std::move(twin));
            At(g, index).exact = made;
        }
        return At(g, index).exact;
    }

    void AddSizes(Graph& g, const Layer& layer) const {
        for (const auto& item : layer.set.items) {
            const auto* size = std::get_if<Size>(&item.content);
            const auto nominal = size && size->kind == SizeKind::Distance && size->tolerance != SizeTolerance::Reference ? Nominal(item, part) : std::nullopt;
            if (!nominal) {
                continue;
            }
            std::optional<int> a;
            std::optional<int> b;
            if (item.on.size() == 2) {
                a = NodeOf(g, item.on[0]);
                b = NodeOf(g, item.on[1]);
            } else if (const Feature* edge = part.Find(item.on[0]); edge && Parallel(edge->direction, g.way) && edge->outline.size() > 1) {
                a = NodeFor(g, item.on[0], false, edge->outline.front(), {});
                b = NodeFor(g, item.on[0], false, edge->outline.back(), {});
            }
            // A slanted distance does not lie along the way.
            if (!a || !b || *a == *b || std::abs(std::abs(At(g, *b).at - At(g, *a).at) - *nominal) > kSamePlace) {
                continue;
            }
            if (At(g, *b).at < At(g, *a).at) {
                std::swap(a, b);
            }
            Contributor step;
            step.kind = Kind::Size;
            step.key = KeyOf(layer, item);
            step.name = TextOf(layer, item);
            step.nominal = *nominal;
            step.annotation = layer.own ? item.id : 0;
            step.on = item.on;
            if (size->tolerance == SizeTolerance::Exact) {
                const int from = ExactOf(g, *a);
                const int to = ExactOf(g, *b);
                Join(g, from, to, 1.0, AddStep(g, std::move(step)));
                continue;
            }
            const auto limits = LimitsOf(*size, *nominal, layer.set, part.Unit());
            step.open = !limits;
            step.limits = limits.value_or(Limits{});
            Join(g, *a, *b, 1.0, AddStep(g, std::move(step)));
        }
    }

    /// Limits of the diameter of a round face.
    [[nodiscard]] std::optional<Limits> DiameterLimits(const Reference& reference, const Feature& feature) const {
        for (const std::size_t index : {layerOf.at(reference.body), std::size_t{0}}) {
            const auto& set = layers[index].set;
            for (const auto& item : set.items) {
                const auto* size = std::get_if<Size>(&item.content);
                if (!size || item.on.empty() || item.on[0].body != reference.body || (size->kind != SizeKind::Diameter && size->kind != SizeKind::Radius)) {
                    continue;
                }
                const Feature* sized = part.Find(item.on[0]);
                const auto nominal = sized && SameRoundFeature(*sized, feature) ? Nominal(item, part) : std::nullopt;
                if (const auto limits = nominal ? LimitsOf(*size, *nominal, set, part.Unit()) : std::nullopt) {
                    const double twice = size->kind == SizeKind::Radius ? 2.0 : 1.0;
                    return Limits{limits->upper * twice, limits->lower * twice};
                }
            }
        }
        if (const auto general = GeneralLength(GeneralOf(reference.body), 2.0 * feature.radius)) {
            return Limits{*general, -*general};
        }
        return std::nullopt;
    }

    void AddGeometric(Graph& g, const Layer& layer) const {
        std::map<std::string, std::vector<Reference>> datums;
        for (const auto& item : layer.set.items) {
            const auto* sign = std::get_if<drawing::Sign>(&item.content);
            if (const auto* datum = sign && item.on.size() == 1 ? std::get_if<drawing::Datum>(sign) : nullptr) {
                datums[datum->letter].push_back(item.on[0]);
                if (const auto node = NodeOf(g, item.on[0])) {
                    At(g, *node).isDatum = true;
                }
            }
        }
        for (const auto& item : layer.set.items) {
            const auto* sign = std::get_if<drawing::Sign>(&item.content);
            const auto* tolerance = sign ? std::get_if<drawing::GeometricTolerance>(sign) : nullptr;
            if (!tolerance || item.on.size() != 1 || !Locates(*tolerance)) {
                continue;
            }
            const auto value = ToleranceValue(tolerance->value, part.Unit());
            const auto node = NodeOf(g, item.on[0]);
            if (!value || !node) {
                continue;
            }
            Contributor step;
            step.kind = Kind::Geometric;
            step.key = KeyOf(layer, item);
            step.name = TextOf(layer, item);
            step.annotation = layer.own ? item.id : 0;
            step.on = item.on;
            double zone = *value;
            const Feature* feature = part.Find(item.on[0]);
            if (tolerance->value.find("(M)") != std::string::npos && feature && feature->shape == Shape::Cylinder) {
                if (const auto limits = DiameterLimits(item.on[0], *feature)) {
                    zone += limits->Width(); // What a hole gains when it is larger than its smallest size
                    step.name += " and what the size of the hole adds to it";
                }
            }
            step.limits = {0.5 * zone, -0.5 * zone};
            auto& known = At(g, *node).geometric;
            if (!known || known->limits.Width() < step.limits.Width()) {
                known = std::move(step);
            }
            // The model itself says where the face is from its datums, whether or not exact sizes are written.
            for (const auto& name : tolerance->datums) {
                const auto letter = datums.find(DatumLetter(name));
                for (const auto& on : letter == datums.end() ? std::vector<Reference>{} : letter->second) {
                    const auto datum = NodeOf(g, on);
                    if (!datum || *datum == *node) {
                        continue;
                    }
                    Contributor exact;
                    exact.kind = Kind::Size;
                    exact.key = KeyOf(layer, item) + ":" + letter->first;
                    exact.nominal = At(g, *node).at - At(g, *datum).at;
                    exact.name = (layer.own ? std::string() : NameOf(layer.prefix) + ": ") + "exact distance " + Number(std::abs(exact.nominal)) + " from " + letter->first;
                    exact.on = {on, item.on[0]};
                    const int from = ExactOf(g, *datum);
                    const int to = ExactOf(g, *node);
                    Join(g, from, to, 1.5, AddStep(g, std::move(exact)));
                }
            }
        }
    }

    static void JoinExact(Graph& g) {
        const std::size_t count = g.nodes.size();
        for (std::size_t i = 0; i < count; ++i) {
            const int exact = g.nodes[i].exact;
            if (exact < 0) {
                continue;
            }
            const int node = static_cast<int>(i);
            if (g.nodes[i].isDatum) {
                Join(g, node, exact, 0.0, -1);
            } else if (g.nodes[i].geometric) {
                Join(g, exact, node, 1.0, AddStep(g, *g.nodes[i].geometric));
            } else {
                Contributor step;
                step.kind = Kind::Geometric;
                step.key = "missing:" + g.nodes[i].on.front().item;
                step.name = "A face with an exact size, but no tolerance of position or profile";
                step.on = g.nodes[i].on;
                step.open = true;
                Join(g, exact, node, 4.0, AddStep(g, std::move(step)));
            }
        }
    }

    void AddContacts(Graph& g) const {
        struct Flat {
            double at;
            const Face* face;
            bool ahead;
        };
        std::vector<Flat> flats;
        for (const auto& face : faces) {
            if (face.feature->shape == Shape::Plane && Parallel(face.feature->direction, g.way)) {
                flats.push_back({Dot(face.feature->point, g.way), &face, Dot(face.feature->direction, g.way) > 0.0});
            }
        }
        std::stable_sort(flats.begin(), flats.end(), [](const Flat& a, const Flat& b) { return a.at < b.at; });
        std::set<std::pair<int, int>> done;
        for (std::size_t i = 0; i < flats.size(); ++i) {
            for (std::size_t j = i + 1; j < flats.size() && flats[j].at - flats[i].at < kSamePlace; ++j) {
                const auto& a = flats[i].face->reference;
                const auto& b = flats[j].face->reference;
                if (a.body == b.body || flats[i].ahead == flats[j].ahead) {
                    continue;
                }
                const int first = *NodeOf(g, a);
                const int second = *NodeOf(g, b);
                if (done.contains(std::minmax(first, second)) || !Meet(part, a, b, kSamePlace)) {
                    continue;
                }
                done.insert(std::minmax(first, second));
                Contributor step;
                step.kind = Kind::Contact;
                step.key = "contact:" + a.item + ":" + b.item;
                step.name = NameOf(a.body) + " touches " + NameOf(b.body);
                step.on = {a, b};
                Join(g, first, second, 1.0, AddStep(g, std::move(step)));
            }
        }
    }

    void AddClearances(Graph& g) const {
        std::set<std::pair<int, int>> done;
        for (const auto& hole : faces) {
            if (hole.feature->shape != Shape::Cylinder || !hole.feature->inside || !Square(hole.feature->direction, g.way)) {
                continue;
            }
            for (const auto& shaft : faces) {
                const Feature& pin = *shaft.feature;
                if (pin.shape != Shape::Cylinder || pin.inside || shaft.reference.body == hole.reference.body || !Parallel(pin.direction, hole.feature->direction)) {
                    continue;
                }
                const double play = 2.0 * (hole.feature->radius - pin.radius);
                const bool fits = play > -0.02 * pin.radius - kSamePlace && play < std::max(0.2 * pin.radius, 2.0);
                if (!fits || FromAxis(pin.point, hole.feature->point, hole.feature->direction) > kSamePlace) {
                    continue;
                }
                const int first = *NodeOf(g, hole.reference);
                const int second = *NodeOf(g, shaft.reference);
                if (done.contains({first, second}) || !Meet(part, hole.reference, shaft.reference, 0.5 * std::abs(play) + kSamePlace)) {
                    continue;
                }
                done.insert({first, second});
                const auto holeLimits = DiameterLimits(hole.reference, *hole.feature);
                const auto pinLimits = DiameterLimits(shaft.reference, pin);
                const double most = play + (holeLimits ? holeLimits->upper : 0.0) - (pinLimits ? pinLimits->lower : 0.0);
                Contributor step;
                step.kind = Kind::Clearance;
                step.key = "play:" + hole.reference.item + ":" + shaft.reference.item;
                step.name = "Play of " + NameOf(shaft.reference.body) + " in " + NameOf(hole.reference.body);
                step.on = {hole.reference, shaft.reference};
                step.limits = {std::max(0.0, 0.5 * most), -std::max(0.0, 0.5 * most)};
                step.spread = Spread::Even;
                step.open = !holeLimits || !pinLimits;
                Join(g, first, second, 3.0, AddStep(g, std::move(step)));
            }
        }
    }

    Graph& GraphFor(const Vec3& way) const {
        if (!graph || Length(Sub(graph->way, way)) > 1.0e-9) {
            Graph g;
            g.way = way;
            for (const auto& layer : layers) {
                AddSizes(g, layer);
                AddGeometric(g, layer);
            }
            JoinExact(g);
            AddContacts(g);
            AddClearances(g);
            graph = std::move(g);
        }
        return *graph;
    }

    /// The step between two nodes of one body that no size joins.
    Contributor FromModel(const Node& a, const Node& b) const {
        Contributor step;
        step.kind = Kind::Model;
        step.key = "model:" + a.body;
        step.nominal = b.at - a.at;
        const auto general = GeneralOf(a.body);
        const auto limit = GeneralLength(general, std::abs(step.nominal));
        step.name = NameOf(a.body) + ": " + Number(std::abs(step.nominal)) + " from the model" +
                    (limit ? std::string(", ") + GeneralToleranceText(general) : std::string());
        step.open = !limit;
        step.limits = {limit.value_or(0.0), -limit.value_or(0.0)};
        step.on = {a.on.front(), b.on.front()};
        return step;
    }

    /// The cheapest way between two nodes. Empty when there is none.
    std::optional<std::vector<Contributor>> Chain(const Graph& g, int from, int to) const {
        const std::size_t count = g.nodes.size();
        std::vector<double> cost(count, std::numeric_limits<double>::infinity());
        std::vector<std::pair<int, const Link*>> before(count, {-1, nullptr});
        std::priority_queue<std::pair<double, int>, std::vector<std::pair<double, int>>, std::greater<>> open;
        cost[static_cast<std::size_t>(from)] = 0.0;
        open.emplace(0.0, from);
        while (!open.empty()) {
            const auto [now, index] = open.top();
            open.pop();
            if (index == to) {
                break;
            }
            if (now > cost[static_cast<std::size_t>(index)]) {
                continue;
            }
            for (const auto& link : g.links[static_cast<std::size_t>(index)]) {
                const double next = now + link.cost;
                if (next < cost[static_cast<std::size_t>(link.to)]) {
                    cost[static_cast<std::size_t>(link.to)] = next;
                    before[static_cast<std::size_t>(link.to)] = {index, &link};
                    open.emplace(next, link.to);
                }
            }
        }
        if (std::isinf(cost[static_cast<std::size_t>(to)])) {
            return std::nullopt;
        }
        std::vector<Contributor> chain;
        for (int at = to; at != from;) {
            const auto [previous, link] = before[static_cast<std::size_t>(at)];
            if (link->step >= 0) {
                const auto& step = g.steps[static_cast<std::size_t>(link->step)];
                chain.push_back(link->forward ? step : Turned(step));
            } else if (g.nodes[static_cast<std::size_t>(previous)].body.empty()) { // By way of the hub
                const int start = before[static_cast<std::size_t>(previous)].first;
                chain.push_back(FromModel(g.nodes[static_cast<std::size_t>(start)], g.nodes[static_cast<std::size_t>(at)]));
                at = start;
                continue;
            }
            at = previous;
        }
        std::reverse(chain.begin(), chain.end());
        return chain;
    }
};

StackModel::StackModel(const document::ICommandSession& session, const PartFeatures& part, const AnnotationSet& set)
    : impl_(std::make_unique<Impl>(part)) {
    impl_->Read(session, set);
}

StackModel::~StackModel() = default;

StackResult StackModel::Solve(const StackUp& stack) const {
    StackResult out;
    const auto fail = [&](const char* why) {
        out.problem = why;
        return out;
    };
    const Feature* from = impl_->part.Find(stack.from);
    const Feature* to = impl_->part.Find(stack.to);
    if (!from || !to) {
        return fail("Pick two faces, holes or edges");
    }
    const auto isLine = [](const Feature& feature) { return feature.HasAxis() || feature.shape == Shape::StraightEdge || feature.shape == Shape::Torus; };
    const bool flatFrom = from->shape == Shape::Plane;
    const bool flatTo = to->shape == Shape::Plane;
    if ((!flatFrom && !isLine(*from)) || (!flatTo && !isLine(*to))) {
        return fail("Only flat faces, holes, shafts and straight or round edges can be used");
    }
    Vec3 way{};
    if (flatFrom || flatTo) {
        way = flatFrom ? from->direction : to->direction;
        const bool good = flatFrom && flatTo ? Parallel(from->direction, to->direction) : Square(from->direction, to->direction);
        if (!good) {
            return fail("These are not parallel, so there is no single distance between them");
        }
    } else {
        if (!Parallel(from->direction, to->direction)) {
            return fail("These are not parallel, so there is no single distance between them");
        }
        const Vec3 between = Sub(to->point, from->point);
        const Vec3 across = Sub(between, Mul(from->direction, Dot(between, from->direction)));
        if (Length(across) < kSamePlace) {
            return fail("Both have the same axis. Pick faces with a distance between them");
        }
        way = Unit(across);
    }
    if (Dot(Sub(to->point, from->point), way) < 0.0) {
        way = Mul(way, -1.0);
    }

    Graph& graph = impl_->GraphFor(way);
    const auto first = impl_->NodeOf(graph, stack.from);
    const auto last = impl_->NodeOf(graph, stack.to);
    if (!first || !last) {
        return fail("These are not parallel, so there is no single distance between them");
    }
    if (*first == *last) {
        return fail("Both lie in the same plane of one part");
    }
    auto chain = impl_->Chain(graph, *first, *last);
    if (!chain) {
        return fail("No sizes and touching faces lead from one to the other. The parts between them have to touch, or a pin has to sit in a hole");
    }
    out.chain = std::move(*chain);
    const auto count = [&](auto test) { return std::count_if(out.chain.begin(), out.chain.end(), test); };
    for (auto& step : out.chain) {
        if (step.kind != Kind::Clearance) {
            step.spread = stack.spread;
        }
        if (const auto tried = stack.tried.find(step.key); tried != stack.tried.end() && step.kind != Kind::Contact) {
            step.limits = {std::abs(tried->second), -std::abs(tried->second)};
            step.open = false;
        }
    }
    if (const auto open = count([](const auto& each) { return each.open; }); open > 0) {
        out.notes.push_back(std::to_string(open) + (open == 1 ? " step has" : " steps have") + " no tolerance and count" + (open == 1 ? "s" : "") + " as exact, so the real result is wider.");
    }
    if (count([](const auto& each) { return each.kind == Kind::Model; }) > 0) {
        out.notes.emplace_back("A distance from the model has no size written on it. Write the sizes that are really measured.");
    }
    WorkOut(stack, out);
    return out;
}

// --- Saving ---

const StackUp* StackUpSet::Find(int id) const {
    const auto it = std::find_if(items.begin(), items.end(), [id](const auto& item) { return item.id == id; });
    return it == items.end() ? nullptr : &*it;
}

std::string Serialize(const StackUpSet& set) {
    json items = json::array();
    for (const auto& item : set.items) {
        json j{{"id", item.id}, {"name", item.name}, {"from", ToJson(item.from)}, {"to", ToJson(item.to)}, {"spread", kSpreads[static_cast<std::size_t>(item.spread)]}, {"capability", item.capability}};
        if (item.lowest) {
            j["lowest"] = *item.lowest;
        }
        if (item.highest) {
            j["highest"] = *item.highest;
        }
        if (!item.tried.empty()) {
            j["tried"] = item.tried;
        }
        items.push_back(std::move(j));
    }
    return json{{"version", 1}, {"nextId", set.nextId}, {"items", std::move(items)}}.dump();
}

kernel::Result<StackUpSet> ParseStackUps(std::string_view text) {
    StackUpSet set;
    if (text.empty()) {
        return kernel::Result<StackUpSet>::Success(std::move(set));
    }
    try {
        const json j = json::parse(text);
        if (package::WholeNumber(j.at("version")) > 1) {
            return kernel::Result<StackUpSet>::Failure("They were made with a newer version of SPARK3D");
        }
        set.nextId = package::WholeNumber(j.at("nextId"));
        for (const auto& i : j.at("items")) {
            StackUp item;
            item.id = package::WholeNumber(i.at("id"));
            item.name = i.at("name").get<std::string>();
            item.from = ReferenceFrom(i.at("from"));
            item.to = ReferenceFrom(i.at("to"));
            const auto spread = std::find(kSpreads.begin(), kSpreads.end(), i.at("spread").get<std::string>());
            if (spread == kSpreads.end()) {
                return kernel::Result<StackUpSet>::Failure("A stack-up has an unknown spread");
            }
            item.spread = static_cast<Spread>(spread - kSpreads.begin());
            item.capability = i.at("capability").get<double>();
            if (i.contains("lowest")) {
                item.lowest = i["lowest"].get<double>();
            }
            if (i.contains("highest")) {
                item.highest = i["highest"].get<double>();
            }
            if (i.contains("tried")) {
                item.tried = i["tried"].get<std::map<std::string, double>>();
            }
            set.nextId = std::max(set.nextId, item.id + 1);
            set.items.push_back(std::move(item));
        }
    } catch (const json::exception& e) {
        return kernel::Result<StackUpSet>::Failure(std::string("The stack-ups are damaged: ") + e.what());
    }
    return kernel::Result<StackUpSet>::Success(std::move(set));
}

std::string ReportCsv(const StackUp& stack, const StackResult& result, document::LengthUnit unit) {
    const auto quoted = [](std::string text) {
        for (std::size_t at = 0; (at = text.find('"', at)) != std::string::npos; at += 2) {
            text.insert(at, 1, '"');
        }
        return '"' + text + '"';
    };
    const bool isInch = unit == document::LengthUnit::Inch;
    const auto size = [&](double mm) {
        return isInch ? drawing::NumberText(mm / document::MillimetersIn(unit), 5) : Number(mm);
    };
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << "Stack-up," << quoted(stack.name) << (isInch ? "\nUnit,in" : "") << "\n\nStep,Nominal,Upper,Lower,Share worst case %,Share statistical %\n";
    for (const auto& step : result.chain) {
        out << quoted(step.name) << ',' << size(step.nominal) << ',' << size(step.limits.upper) << ',' << size(step.limits.lower) << ','
            << drawing::NumberText(100.0 * step.worstShare, 1) << ',' << drawing::NumberText(100.0 * step.statisticalShare, 1) << '\n';
    }
    out << "\nResult,Lowest,Highest\n";
    if (stack.lowest || stack.highest) {
        out << "Wanted," << (stack.lowest ? size(*stack.lowest) : "") << ',' << (stack.highest ? size(*stack.highest) : "") << '\n';
    }
    out << "Nominal," << size(result.nominal) << ',' << size(result.nominal) << '\n';
    out << "Worst case," << size(result.lowest) << ',' << size(result.highest) << '\n';
    out << "Statistical (3 standard deviations)," << size(result.statisticalLowest) << ',' << size(result.statisticalHighest) << '\n';
    out << "Simulated," << size(result.simulatedLowest) << ',' << size(result.simulatedHighest) << '\n';
    if (result.cp) {
        out << "Cp," << drawing::NumberText(*result.cp, 2) << '\n';
    }
    if (result.cpk) {
        out << "Cpk," << drawing::NumberText(*result.cpk, 2) << '\n';
    }
    if (result.rejected) {
        out << "Outside per million," << std::llround(1.0e6 * *result.rejected) << '\n';
    }
    for (const auto& note : result.notes) {
        out << quoted(note) << '\n';
    }
    return out.str();
}

} // namespace spark3d::mbd
