#include "spark3d/mbd/checks.hpp"
#include "stack_model.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Distances at an angle to the sizes that are written on the parts, such as from hole to hole across a plate. Each
// size along one of two or three directions that are square to each other counts by the part of it that points along
// the distance.
namespace spark3d::mbd {

namespace {

/// What is known about the place of a point from planes and axes that it lies on.
class Located {
public:
    /// Its distance from the zero point along `way` is `at`.
    void Add(const Vec3& way, double at) {
        Vec3 rest = way;
        for (const auto& [direction, value] : known_) {
            const double part = Dot(way, direction);
            rest = Sub(rest, Mul(direction, part));
            at -= part * value;
        }
        if (const double length = Length(rest); length > kSameWay) {
            known_.emplace_back(Mul(rest, 1.0 / length), at / length);
        }
    }
    void Add(const Feature& datum) {
        if (datum.shape == Shape::Plane) {
            Add(datum.direction, Dot(datum.point, datum.direction));
        } else if (datum.HasAxis() || datum.shape == Shape::StraightEdge) {
            const Vec3 side = Unit(Cross(datum.direction, std::abs(datum.direction.x) < 0.9 ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0}));
            for (const auto& way : {side, Cross(datum.direction, side)}) {
                Add(way, Dot(datum.point, way));
            }
        }
    }
    /// Nothing when it can still move along `way`.
    [[nodiscard]] std::optional<double> Along(const Vec3& way) const {
        Vec3 rest = way;
        double at = 0.0;
        for (const auto& [direction, value] : known_) {
            const double part = Dot(way, direction);
            rest = Sub(rest, Mul(direction, part));
            at += part * value;
        }
        return Length(rest) < kSameWay ? std::optional(at) : std::nullopt;
    }

private:
    std::vector<std::pair<Vec3, double>> known_; // Square to each other
};

using Triad = std::array<Vec3, 3>;

/// Directions that are square to each other, as most faces of the model have them. Those with the largest faces come
/// first. None of them is the way itself.
std::vector<Triad> Triads(const std::vector<Face>& faces, const Vec3& way) {
    constexpr std::size_t kMost = 6;
    std::vector<std::pair<double, Vec3>> directions; // With the area of their faces
    for (const auto& face : faces) {
        if (face.feature->shape != Shape::Plane) {
            continue;
        }
        const Vec3& normal = face.feature->direction;
        const auto same = std::find_if(directions.begin(), directions.end(), [&](const auto& each) { return Parallel(each.second, normal); });
        if (same == directions.end()) {
            directions.emplace_back(face.feature->area, normal);
        } else {
            same->first += face.feature->area;
        }
    }
    std::stable_sort(directions.begin(), directions.end(), [](const auto& a, const auto& b) { return a.first > b.first * (1.0 + 1.0e-9); });
    std::vector<Triad> out;
    for (std::size_t i = 0; i < directions.size(); ++i) {
        for (std::size_t j = i + 1; j < directions.size() && out.size() < kMost; ++j) {
            const Vec3& a = directions[i].second;
            const Vec3& b = directions[j].second;
            if (!Square(a, b)) {
                continue;
            }
            const Triad next{a, b, Cross(a, b)};
            const auto has = [](const Triad& triad, const Vec3& direction) {
                return std::any_of(triad.begin(), triad.end(), [&](const Vec3& each) { return Parallel(each, direction); });
            };
            const bool isKnown = std::any_of(out.begin(), out.end(), [&](const Triad& each) { return has(each, a) && has(each, b); });
            if (!isKnown && !has(next, way)) {
                out.push_back(next);
            }
        }
    }
    return out;
}

/// The part of a step that points along the distance.
Contributor Scaled(Contributor step, double factor) {
    if (factor < 0.0) {
        step = Turned(std::move(step));
        factor = -factor;
    }
    step.nominal *= factor;
    step.limits = {step.limits.upper * factor, step.limits.lower * factor};
    step.factor *= factor;
    return step;
}

/// A round zone and the play of a pin go to all sides at once, so their parts do not add up like those of two sizes.
bool Unite(std::vector<Contributor>& chain, const Contributor& step) {
    if ((step.kind != Kind::Geometric && step.kind != Kind::Clearance) || step.factor <= 0.0) {
        return false;
    }
    const auto same = std::find_if(chain.begin(), chain.end(), [&](const auto& each) { return each.key == step.key && each.on == step.on; });
    if (same == chain.end()) {
        return false;
    }
    const double factor = std::hypot(same->factor, step.factor);
    const double larger = factor / same->factor;
    same->limits = {same->limits.upper * larger, same->limits.lower * larger};
    same->factor = factor;
    return true;
}

auto Models(const std::vector<Contributor>& chain) {
    return std::count_if(chain.begin(), chain.end(), [](const auto& each) { return each.kind == Kind::Model; });
}

} // namespace

std::optional<int> StackModel::Impl::CornerOf(Graph& g, const Layer& layer, const std::vector<std::string>& letters, const DatumFaces& datums) const {
    Located corner;
    std::string key = layer.prefix + ":";
    std::vector<Reference> on;
    for (const auto& name : letters) {
        const auto letter = datums.find(DatumLetter(name));
        const Feature* datum = letter == datums.end() ? nullptr : part.Find(letter->second.front());
        if (!datum) {
            return std::nullopt;
        }
        corner.Add(*datum);
        key += letter->first + ",";
        on.push_back(letter->second.front());
        const auto at = corner.Along(g.way);
        if (!at) {
            continue;
        }
        const auto known = g.corners.find(key);
        if (known != g.corners.end()) {
            return known->second;
        }
        Node node;
        node.body = on.front().body;
        node.at = *at;
        node.on = on;
        node.isCorner = true;
        return g.corners[key] = AddNode(g, std::move(node));
    }
    return std::nullopt;
}

std::optional<std::vector<Contributor>> StackModel::Impl::SlantedChain(const Graph& g, int from, int to) const {
    // The sizes in other directions lead to axes and to the corners of datums, which have a place in every direction.
    const auto node = [&](int index) -> const Node& { return g.nodes[static_cast<std::size_t>(index)]; };
    const auto isPlace = [&](int index) { return !node(index).isExact && (node(index).isAxis || node(index).isCorner); };
    const auto fill = [this](const Node& a, const Node& b) { return FromModel(a, b); };
    const auto start = Find(g, from, isPlace, fill);
    const auto end = Find(g, to, isPlace, fill);
    if (!start || !end || start->end == end->end) {
        return std::nullopt;
    }
    const auto inGraph = [this](Graph& h, const Node& place) {
        std::optional<int> out;
        for (std::size_t i = 0; i < place.on.size() && !out; ++i) {
            out = NodeOf(h, place.on[i]);
        }
        return out;
    };
    std::optional<std::vector<Contributor>> best;
    for (const auto& triad : Triads(faces, g.way)) {
        auto chain = start->steps;
        bool isWhole = true;
        for (const auto& direction : triad) {
            const double factor = Dot(g.way, direction);
            if (std::abs(factor) < kSameWay) {
                continue;
            }
            Graph& h = GraphFor(direction);
            const auto a = inGraph(h, node(start->end));
            const auto b = inGraph(h, node(end->end));
            const auto steps = a && b ? (*a == *b ? std::optional(std::vector<Contributor>{}) : Chain(h, *a, *b)) : std::nullopt;
            isWhole = steps.has_value();
            if (!isWhole) {
                break;
            }
            for (const auto& step : *steps) {
                if (auto scaled = Scaled(step, factor); !Unite(chain, scaled)) {
                    chain.push_back(std::move(scaled));
                }
            }
        }
        if (!isWhole) {
            continue;
        }
        for (auto step = end->steps.rbegin(); step != end->steps.rend(); ++step) {
            chain.push_back(Turned(*step));
        }
        double length = 0.0;
        for (const auto& step : chain) {
            length += step.nominal;
        }
        const bool isRight = std::abs(length - (node(to).at - node(from).at)) < 10.0 * kSamePlace;
        if (isRight && (!best || Models(chain) < Models(*best))) {
            best = std::move(chain);
        }
    }
    return best;
}

} // namespace spark3d::mbd
