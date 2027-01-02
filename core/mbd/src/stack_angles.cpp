#include "spark3d/mbd/checks.hpp"
#include "stack_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

// How far an angle may be off. The chain runs over the directions of faces and axes in a plane: angles that are
// written, tolerances of direction over the length of their face, parts that lie on each other, and pins that tilt
// in their holes.
namespace spark3d::mbd {

namespace {

constexpr double kSameAngle = 0.006; // Degrees, as much as kSameWay

double Degrees(double radians) {
    return radians * 180.0 / kPi;
}

/// By how much something tilts that moves by this much over a length
double Tilt(double off, double length) {
    return Degrees(std::atan(off / length));
}

/// Between two lines, above -90 and up to 90 degrees.
double Turn(double from, double to) {
    const double turn = std::remainder(to - from, 180.0);
    return turn < -90.0 + kSameAngle ? turn + 180.0 : turn;
}

Limits Around(double half) {
    return {half, -half};
}

/// A tolerance that keeps the direction of a face to its datums.
bool Directs(const drawing::GeometricTolerance& tolerance) {
    using drawing::Characteristic;
    switch (tolerance.characteristic) {
    case Characteristic::Angularity:
    case Characteristic::Perpendicularity:
    case Characteristic::Parallelism:
        return !tolerance.datums.empty();
    case Characteristic::LineProfile: // Only across the face
        return false;
    default:
        return Locates(tolerance);
    }
}

bool IsAxis(const Feature& feature) {
    return feature.shape == Shape::Cylinder || feature.shape == Shape::Cone || feature.shape == Shape::StraightEdge;
}

} // namespace

/// The graph of the directions in the plane that is square to an axis of rotation. Node::at is the angle of a line in
/// that plane, from 0 to 180 degrees, and Node::axis the direction of the axis or the normal of the face.
struct StackModel::Impl::Angles {
    const Impl& model;
    Graph g;
    Vec3 right;
    Vec3 up;

    Angles(const Impl& impl, const Vec3& axis)
        : model(impl), right(Unit(Cross(axis, std::abs(axis.x) < 0.9 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0}))), up(Cross(axis, right)) {
        g.way = axis;
        for (const auto& layer : model.layers) {
            AddSizes(layer);
            AddTolerances(layer);
        }
        JoinExact(g);
        AddContacts();
        AddPlay();
    }

    /// The line of an axis or a face in the plane. Nothing when it does not lie in it.
    [[nodiscard]] std::optional<Vec3> LineOf(const Feature& feature) const {
        if ((feature.shape != Shape::Plane && !IsAxis(feature)) || !Square(feature.direction, g.way)) {
            return std::nullopt;
        }
        return feature.shape == Shape::Plane ? Cross(g.way, feature.direction) : feature.direction;
    }

    /// From where to where a face or axis reaches along a direction
    static std::pair<double, double> Reach(const Feature& feature, const Vec3& line) {
        std::pair<double, double> out{0.0, 0.0};
        for (std::size_t i = 0; i < feature.outline.size(); ++i) {
            const double at = Dot(feature.outline[i], line);
            out = i == 0 ? std::pair(at, at) : std::pair(std::min(out.first, at), std::max(out.second, at));
        }
        return out;
    }
    [[nodiscard]] double LengthOf(const Reference& reference) const {
        const Feature* feature = model.part.Find(reference);
        const auto line = feature ? LineOf(*feature) : std::nullopt;
        const auto [from, to] = line ? Reach(*feature, *line) : std::pair(0.0, 0.0);
        return to - from;
    }

    std::optional<int> NodeOf(const Reference& reference) {
        const Feature* feature = model.part.Find(reference);
        const auto line = feature ? LineOf(*feature) : std::nullopt;
        if (!line) {
            return std::nullopt;
        }
        const bool isAxis = feature->shape != Shape::Plane;
        const double at = Degrees(std::atan2(Dot(*line, up), Dot(*line, right)));
        auto& nodes = g.axes[reference.body];
        const auto same = std::find_if(nodes.begin(), nodes.end(), [&](int index) {
            const Node& node = At(g, index);
            const bool isSamePlace = isAxis ? FromAxis(feature->point, node.point, node.axis) < kSamePlace
                                            : std::abs(Dot(Sub(feature->point, node.point), node.axis)) < kSamePlace;
            return node.isAxis == isAxis && std::abs(Turn(node.at, at)) < kSameAngle && isSamePlace;
        });
        if (same != nodes.end()) {
            auto& on = At(g, *same).on;
            if (std::find(on.begin(), on.end(), reference) == on.end()) {
                on.push_back(reference);
            }
            return *same;
        }
        Node node;
        node.body = reference.body;
        node.at = at;
        node.isAxis = isAxis;
        node.point = feature->point;
        node.axis = feature->direction;
        node.on = {reference};
        const int made = AddNode(g, std::move(node));
        nodes.push_back(made);
        auto hub = g.hubs.find(reference.body);
        if (hub == g.hubs.end()) {
            hub = g.hubs.emplace(reference.body, AddNode(g, {})).first;
        }
        Join(g, made, hub->second, 10.0, -1);
        return made;
    }

    /// 1 when the angle between two nodes becomes larger with the turn from one to the other, and -1 when smaller. At a
    /// right angle, the one between the faces counts, inside the material of a corner.
    double Sense(int a, int b) {
        const double turn = Turn(At(g, a).at, At(g, b).at);
        if (std::abs(turn) < 90.0 - kSameAngle || At(g, a).isAxis || At(g, b).isAxis) {
            return turn < -kSameAngle ? -1.0 : 1.0;
        }
        return Dot(Cross(At(g, a).axis, At(g, b).axis), g.way) > 0.0 ? -1.0 : 1.0;
    }

    void AddSizes(const Layer& layer) {
        for (const auto& item : layer.set.items) {
            const auto* size = std::get_if<Size>(&item.content);
            if (!size || item.on.size() != 2 || size->tolerance == SizeTolerance::Reference) {
                continue;
            }
            const auto nominal = Nominal(item, model.part);
            const auto a = nominal ? NodeOf(item.on[0]) : std::nullopt;
            const auto b = nominal ? NodeOf(item.on[1]) : std::nullopt;
            if (!a || !b || *a == *b) {
                continue;
            }
            Contributor step;
            step.kind = Kind::Size;
            step.key = model.KeyOf(layer, item);
            step.name = model.TextOf(layer, item);
            step.nominal = Turn(At(g, *a).at, At(g, *b).at);
            step.annotation = layer.own ? item.id : 0;
            step.on = item.on;
            const auto limits = LimitsOf(*size, *nominal, layer.set, model.part.Unit());
            if (size->kind == SizeKind::Angle) {
                AddAngle(std::move(step), *a, *b, *nominal, size->tolerance == SizeTolerance::Exact, limits);
            } else if (size->kind == SizeKind::Distance) {
                AddThickness(std::move(step), *a, *b, limits);
            }
        }
    }

    void AddAngle(Contributor step, int a, int b, double nominal, bool isExact, const std::optional<Limits>& limits) {
        const double small = std::abs(step.nominal);
        const bool isLarge = std::abs(nominal - small) > 2.0 * kSameAngle;
        if (isLarge && std::abs(180.0 - nominal - small) > 2.0 * kSameAngle) {
            return; // Seen from a side, where it looks different
        }
        if (isExact) {
            const int from = ExactOf(g, a);
            const int to = ExactOf(g, b);
            Join(g, from, to, 1.0, AddStep(g, std::move(step)));
            return;
        }
        step.open = !limits;
        step.limits = limits.value_or(Limits{});
        if (Sense(a, b) * (isLarge ? -1.0 : 1.0) < 0.0) {
            step.limits = {-step.limits.lower, -step.limits.upper};
        }
        Join(g, a, b, 1.0, AddStep(g, std::move(step)));
    }

    /// A distance between parallel faces holds everywhere on them, so they cannot tilt by more than its limits allow.
    void AddThickness(Contributor step, int a, int b, const std::optional<Limits>& limits) {
        const double length = std::min(LengthOf(step.on[0]), LengthOf(step.on[1]));
        if (!limits || length < kSamePlace || At(g, a).isAxis || At(g, b).isAxis || std::abs(step.nominal) > kSameAngle) {
            return;
        }
        step.limits = Around(Tilt(limits->Width(), length));
        step.name += ", over " + Number(length);
        Join(g, a, b, 1.5, AddStep(g, std::move(step)));
    }

    void AddTolerances(const Layer& layer) {
        const auto datums = DatumsOf(layer);
        for (const auto& [letter, on] : datums) {
            for (const auto& each : on) {
                if (const auto node = NodeOf(each)) {
                    At(g, *node).isDatum = true;
                }
            }
        }
        for (const auto& item : layer.set.items) {
            const auto* sign = std::get_if<drawing::Sign>(&item.content);
            const auto* tolerance = sign ? std::get_if<drawing::GeometricTolerance>(sign) : nullptr;
            if (!tolerance || item.on.size() != 1 || !Directs(*tolerance)) {
                continue;
            }
            for (const auto& on : PlacesOfOne(item)) {
                AddTolerance(layer, item, *tolerance, on, datums);
            }
        }
    }

    void AddTolerance(const Layer& layer, const Annotation& item, const drawing::GeometricTolerance& tolerance, const Reference& face, const DatumFaces& datums) {
        const auto zone = model.ZoneOf(tolerance, face);
        const auto node = NodeOf(face);
        const double length = LengthOf(face);
        if (!zone || !node || length < kSamePlace) {
            return;
        }
        // The first datum that stops this rotation gives the direction. The later ones follow it.
        std::optional<int> datum;
        std::string letter;
        for (const auto& name : tolerance.datums) {
            const auto known = datums.find(DatumLetter(name));
            if (known == datums.end()) {
                continue;
            }
            datum = NodeOf(known->second.front());
            if (datum) {
                letter = known->first;
                break;
            }
        }
        if (!datum || *datum == *node) {
            return;
        }
        Contributor step;
        step.kind = Kind::Geometric;
        step.key = model.KeyOf(layer, item);
        step.name = model.TextOf(layer, item) + (zone->isLarger ? " and what the size of the hole adds to it" : "") + ", over " + Number(length);
        step.annotation = layer.own ? item.id : 0;
        step.on = {face};
        step.limits = Around(Tilt(zone->width, length));
        auto& known = At(g, *node).geometric;
        if (!known || known->limits.Width() > step.limits.Width()) { // Each of them has to be kept.
            known = std::move(step);
        }
        Contributor exact;
        exact.kind = Kind::Size;
        exact.key = model.KeyOf(layer, item) + ":" + letter;
        exact.nominal = Turn(At(g, *datum).at, At(g, *node).at);
        exact.name = (layer.own ? std::string() : model.NameOf(layer.prefix) + ": ") + "exact angle " + Number(std::abs(exact.nominal)) + "\u00b0 to " + letter;
        exact.on = {At(g, *datum).on.front(), face};
        const int to = ExactOf(g, *node);
        Join(g, *datum, to, 1.5, AddStep(g, std::move(exact)));
    }

    /// Flat faces that lie on each other. Between two parts only the longest pair counts, because it decides how one
    /// part lies on the other.
    void AddContacts() {
        struct Flat {
            long long turn;
            double offset;
            const Face* face;
        };
        std::vector<Flat> flats;
        for (const auto& face : model.faces) {
            if (face.feature->shape == Shape::Plane && Square(face.feature->direction, g.way)) {
                const Vec3 normal = face.feature->direction;
                const double at = Degrees(std::atan2(Dot(normal, up), Dot(normal, right)));
                const auto turn = std::llround((at < -kSameAngle ? at + 180.0 : at) / (2.0 * kSameAngle)) % std::llround(90.0 / kSameAngle);
                const Vec3 upward = at < -kSameAngle || at > 180.0 - kSameAngle ? Mul(normal, -1.0) : normal;
                flats.push_back({turn, Dot(face.feature->point, upward), &face});
            }
        }
        std::stable_sort(flats.begin(), flats.end(), [](const Flat& a, const Flat& b) { return std::tie(a.turn, a.offset) < std::tie(b.turn, b.offset); });
        std::map<std::pair<std::string, std::string>, std::tuple<double, Reference, Reference>> longest;
        for (std::size_t i = 0; i < flats.size(); ++i) {
            for (std::size_t j = i + 1; j < flats.size() && flats[j].turn == flats[i].turn && flats[j].offset - flats[i].offset < kSamePlace; ++j) {
                const auto& a = *flats[i].face;
                const auto& b = *flats[j].face;
                if (a.reference.body == b.reference.body || Dot(a.feature->direction, b.feature->direction) > 0.0) {
                    continue;
                }
                const Vec3 line = Cross(g.way, a.feature->direction);
                const auto first = Reach(*a.feature, line);
                const auto second = Reach(*b.feature, line);
                const double length = std::min(first.second, second.second) - std::max(first.first, second.first);
                auto& best = longest[std::minmax(a.reference.body, b.reference.body)];
                if (length > std::get<0>(best) + kSamePlace && Meet(model.part, a.reference, b.reference, kSamePlace)) {
                    best = {length, a.reference, b.reference};
                }
            }
        }
        for (const auto& [bodies, pair] : longest) {
            const auto& [length, a, b] = pair;
            if (length <= 0.0) {
                continue;
            }
            Contributor step;
            step.kind = Kind::Contact;
            step.key = "contact:" + a.item + ":" + b.item;
            step.name = model.NameOf(a.body) + " lies on " + model.NameOf(b.body);
            step.on = {a, b};
            const auto first = NodeOf(a);
            const auto second = NodeOf(b);
            if (first && second) {
                Join(g, *first, *second, 1.0, AddStep(g, std::move(step)));
            }
        }
    }

    /// A pin tilts in its hole until it touches at both ends.
    void AddPlay() {
        for (const auto& hole : model.faces) {
            if (hole.feature->shape != Shape::Cylinder || !hole.feature->inside || !Square(hole.feature->direction, g.way)) {
                continue;
            }
            for (const auto& shaft : model.faces) {
                const auto fit = model.FitOf(hole, shaft);
                if (!fit) {
                    continue;
                }
                const auto first = Reach(*hole.feature, hole.feature->direction);
                const auto second = Reach(*shaft.feature, hole.feature->direction);
                const double length = std::min(first.second, second.second) - std::max(first.first, second.first);
                if (length < kSamePlace) {
                    continue;
                }
                Contributor step;
                step.kind = Kind::Clearance;
                step.key = "play:" + hole.reference.item + ":" + shaft.reference.item;
                step.name = "Tilt of " + model.NameOf(shaft.reference.body) + " in " + model.NameOf(hole.reference.body) + ", over " + Number(length);
                step.on = {hole.reference, shaft.reference};
                step.limits = Around(Tilt(fit->most, length));
                step.spread = Spread::Even;
                step.open = fit->open;
                const auto from = NodeOf(hole.reference);
                const auto to = NodeOf(shaft.reference);
                if (from && to) {
                    Join(g, *from, *to, 3.0, AddStep(g, std::move(step)));
                }
            }
        }
    }

    /// The step between two faces of one body that no size joins
    [[nodiscard]] Contributor FromModel(const Node& a, const Node& b) const {
        Contributor step;
        step.kind = Kind::Model;
        step.key = "model:" + a.body;
        step.nominal = Turn(a.at, b.at);
        step.on = {a.on.front(), b.on.front()};
        const auto general = model.GeneralOf(a.body);
        const double length = std::min(LengthOf(a.on.front()), LengthOf(b.on.front()));
        std::optional<double> limit;
        if (std::abs(step.nominal) > kSameAngle || a.isAxis || b.isAxis) {
            limit = model.GeneralAngleOf(a.body, length);
        } else if (const auto off = GeneralLength(general, std::abs(Dot(Sub(b.point, a.point), a.axis))); off && length > kSamePlace) {
            limit = Tilt(2.0 * *off, length); // As for a distance that is written
        }
        step.name = model.NameOf(a.body) + ": " + Number(std::abs(step.nominal)) + "\u00b0 from the model" +
                    (limit ? std::string(", ") + (general == GeneralTolerance::ByDecimals ? "general tolerance" : GeneralToleranceText(general)) : std::string());
        step.open = !limit;
        step.limits = Around(limit.value_or(0.0));
        return step;
    }

    [[nodiscard]] kernel::Result<AngleChain> Chain(const Reference& from, const Reference& to) {
        using Found = kernel::Result<AngleChain>;
        const auto first = NodeOf(from);
        const auto last = NodeOf(to);
        if (!first || !last) {
            return Found::Failure("There is no angle between these");
        }
        if (*first == *last) {
            return Found::Failure("Both lie in the same plane of one part");
        }
        auto path = Find(g, *first, [&](int index) { return index == *last; }, [this](const Node& a, const Node& b) { return FromModel(a, b); });
        if (!path) {
            return Found::Failure("No sizes and touching faces lead from one to the other, or a part between them can turn");
        }
        AngleChain out{std::move(path->steps), std::abs(Turn(At(g, *first).at, At(g, *last).at))};
        const bool isTurned = Sense(*first, *last) < 0.0;
        for (auto& step : out.steps) {
            if (isTurned) {
                step = Turned(std::move(step));
            }
            out.base -= step.nominal;
        }
        return Found::Success(std::move(out));
    }
};

std::optional<double> StackModel::Impl::GeneralAngleOf(const std::string& body, double leg) const {
    const auto it = layerOf.find(body);
    const auto& own = layers[it == layerOf.end() ? 0 : it->second].set;
    const auto& set = own.general == GeneralTolerance::None ? layers[0].set : own;
    if (set.general == GeneralTolerance::ByDecimals) {
        return set.byDecimals.angle > 0.0 ? std::optional(set.byDecimals.angle) : std::nullopt;
    }
    return GeneralAngle(set.general, leg);
}

kernel::Result<AngleChain> StackModel::Impl::ChainOfAngle(const Reference& from, const Reference& to) const {
    using Found = kernel::Result<AngleChain>;
    const Feature& first = *part.Find(from);
    const Feature& last = *part.Find(to);
    for (const auto* each : {&first, &last}) {
        if (each->shape != Shape::Plane && !IsAxis(*each)) {
            return Found::Failure("Only flat faces, holes, shafts and straight edges have an angle");
        }
    }
    if (!Parallel(first.direction, last.direction)) {
        return Angles(*this, Unit(Cross(first.direction, last.direction))).Chain(from, to);
    }
    // They can tilt to two sides. The one that allows more counts.
    const auto side = std::find_if(faces.begin(), faces.end(), [&](const Face& face) {
        return face.feature->shape == Shape::Plane && face.reference.body == from.body && Square(face.feature->direction, first.direction);
    });
    const Vec3 any = std::abs(first.direction.x) < 0.9 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0};
    const Vec3 axis = side == faces.end() ? Unit(Cross(first.direction, any)) : side->feature->direction;
    auto one = Angles(*this, axis).Chain(from, to);
    auto other = Angles(*this, Cross(first.direction, axis)).Chain(from, to);
    if (!one || !other) {
        return one ? std::move(other) : std::move(one);
    }
    const auto width = [](const AngleChain& chain) {
        double sum = 0.0;
        for (const auto& step : chain.steps) {
            sum += step.limits.Width();
        }
        return sum;
    };
    return width(other.value) > width(one.value) + 1.0e-9 ? std::move(other) : std::move(one);
}

bool HaveOnlyAnAngle(const PartFeatures& part, const Reference& from, const Reference& to) {
    const Feature* first = part.Find(from);
    const Feature* last = part.Find(to);
    const auto isUsable = [](const Feature* feature) { return feature && (feature->shape == Shape::Plane || IsAxis(*feature)); };
    if (!isUsable(first) || !isUsable(last)) {
        return false;
    }
    const bool isParallel = (first->shape == Shape::Plane) == (last->shape == Shape::Plane) ? Parallel(first->direction, last->direction)
                                                                                            : Square(first->direction, last->direction);
    return !isParallel;
}

} // namespace spark3d::mbd
