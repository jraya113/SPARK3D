#include "geometry.hpp"

#include <numeric>
#include <utility>

namespace spark3d::render {

namespace {

constexpr float kFar = std::numeric_limits<float>::max();
constexpr std::uint32_t kLeafSize = 4;
constexpr int kBins = 16;
constexpr int kStackSize = 96;

Vec3f Least(const Vec3f& a, const Vec3f& b) { return {std::min(a.x, b.x), std::min(a.y, b.y), std::min(a.z, b.z)}; }
Vec3f Most(const Vec3f& a, const Vec3f& b) { return {std::max(a.x, b.x), std::max(a.y, b.y), std::max(a.z, b.z)}; }
float Part(const Vec3f& a, int axis) { return axis == 0 ? a.x : axis == 1 ? a.y : a.z; }

} // namespace

struct Geometry::Box {
    Vec3f low{kFar, kFar, kFar};
    Vec3f high{-kFar, -kFar, -kFar};

    void Add(const Vec3f& p) {
        low = Least(low, p);
        high = Most(high, p);
    }
    void Add(const Box& b) {
        low = Least(low, b.low);
        high = Most(high, b.high);
    }
    [[nodiscard]] float Area() const {
        const Vec3f d = high - low;
        return d.x < 0.0F ? 0.0F : d.x * d.y + d.y * d.z + d.z * d.x;
    }
};

namespace {

/// Where the ray enters the box, or kFar when it misses.
float Enter(const Vec3f& low, const Vec3f& high, const Vec3f& from, const Vec3f& inverse, float limit) {
    const float x0 = (low.x - from.x) * inverse.x;
    const float x1 = (high.x - from.x) * inverse.x;
    const float y0 = (low.y - from.y) * inverse.y;
    const float y1 = (high.y - from.y) * inverse.y;
    const float z0 = (low.z - from.z) * inverse.z;
    const float z1 = (high.z - from.z) * inverse.z;
    const float near = std::max(std::max(std::min(x0, x1), std::min(y0, y1)), std::max(std::min(z0, z1), 0.0F));
    const float far = std::min(std::min(std::max(x0, x1), std::max(y0, y1)), std::min(std::max(z0, z1), limit));
    return near <= far * 1.0000004F ? near : kFar;
}

} // namespace

Geometry::Geometry(std::vector<std::shared_ptr<const Mesh>> meshes, bool ownTree) : meshes_(std::move(meshes)) {
    for (std::uint32_t m = 0; m < meshes_.size(); ++m) {
        for (std::uint32_t t = 0; t < meshes_[m]->triangles.size(); ++t) {
            sources_.push_back({m, t});
        }
    }
    Build(ownTree);
}

bool Geometry::Shows(const std::vector<Object>& objects) const {
    return std::equal(objects.begin(), objects.end(), meshes_.begin(), meshes_.end(),
                      [](const Object& object, const auto& mesh) { return object.mesh == mesh; });
}

void Geometry::Build(bool ownTree) {
    const auto count = static_cast<std::uint32_t>(sources_.size());
    if (count == 0) {
        return;
    }
    std::vector<Box> boxes(count);
    std::vector<Vec3f> middles(count);
    Box whole;
    for (std::uint32_t i = 0; i < count; ++i) {
        const Mesh& mesh = *meshes_[sources_[i].mesh];
        for (const std::uint32_t corner : mesh.triangles[sources_[i].triangle]) {
            boxes[i].Add(mesh.positions[corner]);
        }
        middles[i] = (boxes[i].low + boxes[i].high) * 0.5F;
        whole.Add(boxes[i]);
    }
    low_ = whole.low;
    high_ = whole.high;

    std::vector<std::uint32_t> order(count);
    std::iota(order.begin(), order.end(), 0U);
    if (!ownTree) {
        std::vector<std::array<Vec3f, 3>> corners(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            const Mesh& mesh = *meshes_[sources_[i].mesh];
            const auto& triangle = mesh.triangles[sources_[i].triangle];
            corners[i] = {mesh.positions[triangle[0]], mesh.positions[triangle[1]], mesh.positions[triangle[2]]};
        }
        fast_ = RayTree::Make(corners);
    }
    if (!fast_) {
        SortIntoNodes(boxes, middles, order);
    }

    std::vector<Source> sorted(count);
    triangles_.resize(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        sorted[i] = sources_[order[i]];
        const Mesh& mesh = *meshes_[sorted[i].mesh];
        const auto& corners = mesh.triangles[sorted[i].triangle];
        const Vec3f a = mesh.positions[corners[0]];
        triangles_[i] = {a, mesh.positions[corners[1]] - a, mesh.positions[corners[2]] - a};
    }
    sources_ = std::move(sorted);
}

/// Splits the triangles in two again and again, where rays have the least work.
void Geometry::SortIntoNodes(const std::vector<Box>& boxes, const std::vector<Vec3f>& middles, std::vector<std::uint32_t>& order) {
    const auto count = static_cast<std::uint32_t>(order.size());
    nodes_.reserve(2U * static_cast<std::size_t>(count));
    nodes_.push_back({low_, 0, high_, count});
    std::vector<std::pair<std::uint32_t, int>> todo{{0U, 0}};
    while (!todo.empty()) {
        const auto [index, depth] = todo.back();
        todo.pop_back();
        const Node node = nodes_[index];
        if (node.count <= kLeafSize || depth >= kStackSize - 2) {
            continue;
        }
        Box spread;
        for (std::uint32_t i = 0; i < node.count; ++i) {
            spread.Add(middles[order[node.first + i]]);
        }
        int bestAxis = -1;
        int bestBin = 0;
        float bestCost = static_cast<float>(node.count) * Box{node.low, node.high}.Area();
        for (int axis = 0; axis < 3; ++axis) {
            const float start = Part(spread.low, axis);
            const float width = Part(spread.high, axis) - start;
            if (width <= 0.0F) {
                continue;
            }
            std::array<Box, kBins> bins;
            std::array<int, kBins> counts{};
            for (std::uint32_t i = 0; i < node.count; ++i) {
                const std::uint32_t t = order[node.first + i];
                const int bin = std::min(kBins - 1, static_cast<int>((Part(middles[t], axis) - start) / width * static_cast<float>(kBins)));
                bins[static_cast<std::size_t>(bin)].Add(boxes[t]);
                ++counts[static_cast<std::size_t>(bin)];
            }
            std::array<float, kBins> right{};
            Box box;
            int number = 0;
            for (int bin = kBins - 1; bin > 0; --bin) {
                box.Add(bins[static_cast<std::size_t>(bin)]);
                number += counts[static_cast<std::size_t>(bin)];
                right[static_cast<std::size_t>(bin)] = box.Area() * static_cast<float>(number);
            }
            box = Box{};
            number = 0;
            for (int bin = 0; bin < kBins - 1; ++bin) {
                box.Add(bins[static_cast<std::size_t>(bin)]);
                number += counts[static_cast<std::size_t>(bin)];
                const float cost = box.Area() * static_cast<float>(number) + right[static_cast<std::size_t>(bin) + 1];
                if (number > 0 && number < static_cast<int>(node.count) && cost < bestCost) {
                    bestCost = cost;
                    bestAxis = axis;
                    bestBin = bin;
                }
            }
        }
        const auto begin = order.begin() + static_cast<std::ptrdiff_t>(node.first);
        const auto end = begin + static_cast<std::ptrdiff_t>(node.count);
        auto middle = begin;
        if (bestAxis >= 0) {
            const float start = Part(spread.low, bestAxis);
            const float width = Part(spread.high, bestAxis) - start;
            middle = std::partition(begin, end, [&](std::uint32_t t) {
                return std::min(kBins - 1, static_cast<int>((Part(middles[t], bestAxis) - start) / width * static_cast<float>(kBins))) <= bestBin;
            });
        } else if (node.count > 4 * kLeafSize) {
            middle = begin + static_cast<std::ptrdiff_t>(node.count / 2); // Triangles in one place
        }
        const auto leftCount = static_cast<std::uint32_t>(middle - begin);
        if (leftCount == 0 || leftCount == node.count) {
            continue;
        }
        const auto child = static_cast<std::uint32_t>(nodes_.size());
        for (int side = 0; side < 2; ++side) {
            const std::uint32_t first = side == 0 ? node.first : node.first + leftCount;
            const std::uint32_t number = side == 0 ? leftCount : node.count - leftCount;
            Box box;
            for (std::uint32_t i = 0; i < number; ++i) {
                box.Add(boxes[order[first + i]]);
            }
            nodes_.push_back({box.low, first, box.high, number});
            todo.emplace_back(child + static_cast<std::uint32_t>(side), depth + 1);
        }
        nodes_[index].first = child;
        nodes_[index].count = 0;
    }
}

template <bool Any>
Hit Geometry::Trace(const Ray& ray, float limit) const {
    Hit hit;
    hit.distance = limit;
    if (nodes_.empty()) {
        return hit;
    }
    const auto inverse = [](float d) { return 1.0F / (std::abs(d) > 1.0e-12F ? d : std::copysign(1.0e-12F, d)); };
    const Vec3f slope{inverse(ray.direction.x), inverse(ray.direction.y), inverse(ray.direction.z)};
    struct Waiting {
        std::uint32_t node;
        float enter;
    };
    std::array<Waiting, kStackSize> stack;
    std::size_t waiting = 0;
    std::uint32_t index = 0;
    if (Enter(nodes_[0].low, nodes_[0].high, ray.from, slope, limit) == kFar) {
        return hit;
    }
    for (;;) {
        const Node& node = nodes_[index];
        if (node.count > 0) {
            for (std::uint32_t i = node.first; i < node.first + node.count; ++i) {
                const Triangle& t = triangles_[i];
                const Vec3f p = Cross(ray.direction, t.ac);
                const float determinant = Dot(t.ab, p);
                if (determinant == 0.0F) {
                    continue;
                }
                const float scale = 1.0F / determinant;
                const Vec3f s = ray.from - t.a;
                const float u = Dot(s, p) * scale;
                if (u < 0.0F || u > 1.0F) {
                    continue;
                }
                const Vec3f q = Cross(s, t.ab);
                const float v = Dot(ray.direction, q) * scale;
                if (v < 0.0F || u + v > 1.0F) {
                    continue;
                }
                const float distance = Dot(t.ac, q) * scale;
                if (distance > 0.0F && distance < hit.distance) {
                    hit = {distance, u, v, i, true};
                    if constexpr (Any) {
                        return hit;
                    }
                }
            }
        } else {
            const Node& left = nodes_[node.first];
            const Node& right = nodes_[node.first + 1];
            const float enterLeft = Enter(left.low, left.high, ray.from, slope, hit.distance);
            const float enterRight = Enter(right.low, right.high, ray.from, slope, hit.distance);
            const bool leftFirst = enterLeft <= enterRight;
            const float near = leftFirst ? enterLeft : enterRight;
            const float far = leftFirst ? enterRight : enterLeft;
            if (near != kFar) {
                if (far != kFar) {
                    stack[waiting++] = {node.first + (leftFirst ? 1U : 0U), far};
                }
                index = node.first + (leftFirst ? 0U : 1U);
                continue;
            }
        }
        do {
            if (waiting == 0) {
                return hit;
            }
            --waiting;
        } while (stack[waiting].enter > hit.distance);
        index = stack[waiting].node;
    }
}

Hit Geometry::FirstHit(const Ray& ray, float limit) const {
    return fast_ ? fast_->FirstHit(ray, limit) : Trace<false>(ray, limit);
}

bool Geometry::IsBlocked(const Ray& ray, float limit) const {
    return fast_ ? fast_->IsBlocked(ray, limit) : Trace<true>(ray, limit).found;
}

Geometry::Place Geometry::PlaceOf(const Ray& ray, const Hit& hit) const {
    const Source source = sources_[hit.triangle];
    const Mesh& mesh = *meshes_[source.mesh];
    const Triangle& t = triangles_[hit.triangle];
    const auto& corners = mesh.triangles[source.triangle];
    Place place;
    place.mesh = source.mesh;
    place.face = mesh.faceOfTriangle.empty() ? 0 : mesh.faceOfTriangle[source.triangle];
    place.point = ray.from + ray.direction * hit.distance;
    place.flatNormal = Normalized(Cross(t.ab, t.ac));
    place.normal = Normalized(mesh.normals[corners[0]] * (1.0F - hit.u - hit.v) + mesh.normals[corners[1]] * hit.u +
                              mesh.normals[corners[2]] * hit.v);
    if (Dot(place.normal, place.normal) < 0.5F) {
        place.normal = place.flatNormal;
    }
    return place;
}

EdgeRounding::EdgeRounding(const Geometry& geometry, const std::vector<Object>& objects, float radius) : radius_(radius) {
    if (radius_ <= 0.0F) {
        return;
    }
    cell_ = std::max(2.0F * radius_, geometry.Radius() / 256.0F);
    for (std::uint32_t m = 0; m < objects.size(); ++m) {
        for (const auto& edge : objects[m].mesh->sharpEdges) {
            const int steps = 1 + static_cast<int>(Length(edge.to - edge.from) / cell_);
            for (int i = 0; i < steps; ++i) {
                Geometry::Box box;
                box.Add(Mix(edge.from, edge.to, static_cast<float>(i) / static_cast<float>(steps)));
                box.Add(Mix(edge.from, edge.to, static_cast<float>(i + 1) / static_cast<float>(steps)));
                const Vec3f margin{radius_, radius_, radius_};
                const auto low = CellOf(box.low - margin);
                const auto high = CellOf(box.high + margin);
                for (int x = low[0]; x <= high[0]; ++x) {
                    for (int y = low[1]; y <= high[1]; ++y) {
                        for (int z = low[2]; z <= high[2]; ++z) {
                            auto& pieces = cells_[KeyOf({x, y, z})];
                            if (pieces.empty() || pieces.back().edge != &edge) {
                                pieces.push_back({&edge, m});
                            }
                        }
                    }
                }
            }
        }
    }
}

std::array<int, 3> EdgeRounding::CellOf(const Vec3f& point) const {
    return {static_cast<int>(std::floor(point.x / cell_)), static_cast<int>(std::floor(point.y / cell_)),
            static_cast<int>(std::floor(point.z / cell_))};
}

std::uint64_t EdgeRounding::KeyOf(const std::array<int, 3>& cell) {
    std::uint64_t key = 0;
    for (const int part : cell) {
        key = (key << 21U) | (static_cast<std::uint64_t>(static_cast<std::int64_t>(part)) & 0x1fffffU);
    }
    return key;
}

Vec3f EdgeRounding::Bend(const Geometry::Place& place) const {
    if (cells_.empty()) {
        return place.normal;
    }
    const auto found = cells_.find(KeyOf(CellOf(place.point)));
    if (found == cells_.end()) {
        return place.normal;
    }
    struct Near {
        int edge = 0;
        float distance = 0.0F;
        Vec3f other;
    };
    std::array<Near, 6> nearest;
    std::size_t count = 0;
    for (const Piece& piece : found->second) {
        if (piece.mesh != place.mesh) {
            continue;
        }
        const auto& edge = *piece.edge;
        const Vec3f along = edge.to - edge.from;
        const float t = std::clamp(Dot(place.point - edge.from, along) / std::max(1.0e-12F, Dot(along, along)), 0.0F, 1.0F);
        const float distance = Length(place.point - (edge.from + along * t));
        if (distance >= radius_) {
            continue;
        }
        const float toA = Dot(place.normal, edge.normalA);
        const float toB = Dot(place.normal, edge.normalB);
        if (std::max(toA, toB) < 0.7F) {
            continue; // Another face passes by
        }
        const Near item{edge.edge, distance, toA > toB ? edge.normalB : edge.normalA};
        std::size_t place2 = 0;
        while (place2 < count && nearest[place2].edge != item.edge) {
            ++place2;
        }
        if (place2 == count) {
            if (count == nearest.size()) {
                continue;
            }
            nearest[count++] = item;
        } else if (distance < nearest[place2].distance) {
            nearest[place2] = item;
        }
    }
    Vec3f sum = place.normal;
    for (std::size_t i = 0; i < count; ++i) {
        const float weight = 1.0F - nearest[i].distance / radius_;
        sum += nearest[i].other * weight;
    }
    return Dot(sum, sum) > 1.0e-6F ? Normalized(sum) : place.normal;
}

} // namespace spark3d::render
