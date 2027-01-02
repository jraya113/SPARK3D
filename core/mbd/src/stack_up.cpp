#include "spark3d/mbd/component_annotations.hpp"
#include "spark3d/mbd/stack_up.hpp"

#include "spark3d/mbd/checks.hpp"
#include "stack_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <queue>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::mbd {

namespace {

constexpr const char* kNotParallel = "These are not parallel, so there is no single distance between them";

Contributor Turned(Contributor step) {
    step.nominal = -step.nominal;
    step.limits = {-step.limits.lower, -step.limits.upper};
    return step;
}

} // namespace

void StackModel::Impl::Read(const document::ICommandSession& session, const AnnotationSet& set) {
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
                layers.push_back({OnBody(std::move(own.value), file, session, body.id), body.id, false});
            }
        }
        names[body.id] = name;
    }
}

std::string StackModel::Impl::NameOf(const std::string& body) const {
    const auto it = names.find(body);
    return it == names.end() ? body : it->second;
}

std::string StackModel::Impl::TextOf(const Layer& layer, const Annotation& item) const {
    const std::string text = Describe(item, part);
    return layer.own ? text : NameOf(layer.prefix) + ": " + text;
}

GeneralTolerance StackModel::Impl::GeneralOf(const std::string& body) const {
    const auto it = layerOf.find(body);
    const auto own = it == layerOf.end() ? GeneralTolerance::None : layers[it->second].set.general;
    return own == GeneralTolerance::None ? layers[0].set.general : own;
}

int StackModel::Impl::AddNode(Graph& g, Node node) {
    g.nodes.push_back(std::move(node));
    g.links.emplace_back();
    return static_cast<int>(g.nodes.size()) - 1;
}

void StackModel::Impl::Join(Graph& g, int a, int b, double cost, int step) {
    g.links[static_cast<std::size_t>(a)].push_back({b, cost, step, true});
    g.links[static_cast<std::size_t>(b)].push_back({a, cost, step, false});
}

int StackModel::Impl::AddStep(Graph& g, Contributor step) {
    g.steps.push_back(std::move(step));
    return static_cast<int>(g.steps.size()) - 1;
}

int StackModel::Impl::NodeFor(Graph& g, const Reference& reference, bool isAxis, const Vec3& point, const Vec3& axis) {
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

std::optional<int> StackModel::Impl::NodeOf(Graph& g, const Reference& reference) const {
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

Graph& StackModel::Impl::GraphFor(const Vec3& way) const {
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

Contributor StackModel::Impl::FromModel(const Node& a, const Node& b) const {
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

std::optional<std::vector<Contributor>> StackModel::Impl::Chain(const Graph& g, int from, int to) const {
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

StackModel::StackModel(const document::ICommandSession& session, const PartFeatures& part, const AnnotationSet& set)
    : impl_(std::make_unique<Impl>(part)) {
    impl_->Read(session, set);
}

StackModel::~StackModel() = default;

namespace {

/// The direction of the distance between two faces, holes or edges, from the first to the second one.
kernel::Result<Vec3> WayBetween(const Feature& from, const Feature& to) {
    using Found = kernel::Result<Vec3>;
    const auto isLine = [](const Feature& feature) { return feature.HasAxis() || feature.shape == Shape::StraightEdge || feature.shape == Shape::Torus; };
    const bool flatFrom = from.shape == Shape::Plane;
    const bool flatTo = to.shape == Shape::Plane;
    if ((!flatFrom && !isLine(from)) || (!flatTo && !isLine(to))) {
        return Found::Failure("Only flat faces, holes, shafts and straight or round edges can be used");
    }
    Vec3 way{};
    if (flatFrom || flatTo) {
        way = flatFrom ? from.direction : to.direction;
        const bool good = flatFrom && flatTo ? Parallel(from.direction, to.direction) : Square(from.direction, to.direction);
        if (!good) {
            return Found::Failure(kNotParallel);
        }
    } else {
        if (!Parallel(from.direction, to.direction)) {
            return Found::Failure(kNotParallel);
        }
        const Vec3 between = Sub(to.point, from.point);
        const Vec3 across = Sub(between, Mul(from.direction, Dot(between, from.direction)));
        if (Length(across) < kSamePlace) {
            return Found::Failure("Both have the same axis. Pick faces with a distance between them");
        }
        way = Unit(across);
    }
    if (Dot(Sub(to.point, from.point), way) < 0.0) {
        way = Mul(way, -1.0);
    }
    return Found::Success(way);
}

/// Takes over what the question says about the sizes, and says what is missing in the chain.
void Prepare(const StackUp& stack, StackResult& out) {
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
}

} // namespace

StackResult StackModel::Solve(const StackUp& stack) const {
    StackResult out;
    const auto fail = [&](std::string why) {
        out.problem = std::move(why);
        return out;
    };
    const Feature* from = impl_->part.Find(stack.from);
    const Feature* to = impl_->part.Find(stack.to);
    if (!from || !to) {
        return fail("Pick two faces, holes or edges");
    }
    const auto way = WayBetween(*from, *to);
    if (!way) {
        return fail(way.error);
    }
    Graph& graph = impl_->GraphFor(way.value);
    const auto first = impl_->NodeOf(graph, stack.from);
    const auto last = impl_->NodeOf(graph, stack.to);
    if (!first || !last) {
        return fail(kNotParallel);
    }
    if (*first == *last) {
        return fail("Both lie in the same plane of one part");
    }
    auto chain = impl_->Chain(graph, *first, *last);
    if (!chain) {
        return fail("No sizes and touching faces lead from one to the other. The parts between them have to touch, or a pin has to sit in a hole");
    }
    out.chain = std::move(*chain);
    Prepare(stack, out);
    WorkOut(stack, out);
    return out;
}

} // namespace spark3d::mbd
