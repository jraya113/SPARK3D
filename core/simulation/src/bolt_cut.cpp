#include "bolt_cut.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numbers>
#include <set>

namespace spark3d::simulation {

namespace {

/// How far along the axis the faces go, and how far they are from it.
struct Shank {
    double begin = 0.0;
    double end = 0.0;
    double radius = 0.0;
};

Shank ShankOf(const meshing::VolumeMesh& mesh, const std::vector<int>& faces, const FaceFrame& frame) {
    Shank shank;
    std::size_t count = 0;
    for (const int f : faces) {
        for (const int n : mesh.faces[static_cast<std::size_t>(f)].nodes) {
            const Vec3 r = Minus(mesh.nodes[static_cast<std::size_t>(n)], frame.center);
            const double along = Dot(r, frame.axis);
            shank.begin = count == 0 ? along : std::min(shank.begin, along);
            shank.end = count == 0 ? along : std::max(shank.end, along);
            shank.radius += Length(Minus(r, Times(frame.axis, along)));
            ++count;
        }
    }
    shank.radius /= static_cast<double>(std::max<std::size_t>(count, 1));
    return shank;
}

/// Elements belong to the side on which their middle is. `area` is that of the cut, seen along the axis.
BoltCut CutAt(const meshing::VolumeMesh& mesh, const MeshPart& part, const FaceFrame& frame, double place, double& area) {
    constexpr std::size_t sides[4][3] = {{0, 1, 2}, {0, 3, 1}, {1, 3, 2}, {2, 3, 0}};
    constexpr std::size_t between[4][3] = {{4, 5, 6}, {7, 8, 4}, {8, 9, 5}, {9, 7, 6}}; // The nodes in the middle of the edges of each side
    std::map<std::array<int, 3>, std::pair<bool, std::size_t>> open; // Sides that have not found their neighbor
    std::set<int> nodes;
    std::vector<bool> isUpper(part.elements.end - part.elements.begin);
    area = 0.0;
    for (std::size_t e = part.elements.begin; e < part.elements.end; ++e) {
        const auto& element = mesh.elements[e];
        Vec3 middle;
        for (std::size_t i = 0; i < 4; ++i) {
            middle = Plus(middle, Times(mesh.nodes[static_cast<std::size_t>(element[i])], 0.25));
        }
        const bool upper = Dot(Minus(middle, frame.center), frame.axis) > place;
        isUpper[e - part.elements.begin] = upper;
        for (std::size_t s = 0; s < 4; ++s) {
            const std::array<int, 3> corners{element[sides[s][0]], element[sides[s][1]], element[sides[s][2]]};
            auto key = corners;
            std::ranges::sort(key);
            const auto [found, isNew] = open.try_emplace(key, upper, e);
            if (isNew) {
                continue;
            }
            if (found->second.first != upper) {
                nodes.insert(corners.begin(), corners.end());
                for (const std::size_t m : between[s]) {
                    nodes.insert(element[m]);
                }
                const auto at = [&mesh, &corners](std::size_t i) { return mesh.nodes[static_cast<std::size_t>(corners[i])]; };
                const double seen = 0.5 * Dot(Cross(Minus(at(1), at(0)), Minus(at(2), at(0))), frame.axis);
                area += std::abs(seen);
            }
            open.erase(found);
        }
    }
    BoltCut cut;
    cut.nodes.assign(nodes.begin(), nodes.end());
    for (std::size_t e = part.elements.begin; e < part.elements.end; ++e) {
        const auto& element = mesh.elements[e];
        if (isUpper[e - part.elements.begin] && std::ranges::any_of(element, [&nodes](int n) { return nodes.contains(n); })) {
            cut.upper.push_back(e);
        }
    }
    return cut;
}

} // namespace

std::string CutBolt(const meshing::VolumeMesh& mesh, const std::vector<MeshPart>& parts, const std::vector<int>& faces, const FaceFrame& frame,
                    const std::function<bool(int)>& taken, BoltCut& cut) {
    if (!frame.round) {
        return "Pick the round shank of the bolt";
    }
    const auto first = static_cast<std::size_t>(faces.front());
    const auto part = std::ranges::find_if(parts, [first](const MeshPart& p) { return first >= p.faces.begin && first < p.faces.end; });
    if (part == parts.end()) {
        return "Pick the round shank of the bolt";
    }
    const Shank shank = ShankOf(mesh, faces, frame);
    const double full = std::numbers::pi * shank.radius * shank.radius;
    bool isBolt = false;
    for (const double share : {0.5, 0.4, 0.6, 0.3, 0.7, 0.2, 0.8}) {
        double area = 0.0;
        cut = CutAt(mesh, *part, frame, std::lerp(shank.begin, shank.end, share), area);
        // The cut follows the sides of the elements, so it is only about as large as the shank.
        if (cut.nodes.empty() || area > 1.4 * full || area < 0.6 * full) {
            continue;
        }
        isBolt = true;
        if (std::ranges::none_of(cut.nodes, taken)) {
            return {};
        }
    }
    return isBolt ? "The whole shank is held by supports or by other parts. It needs a free length between its head and its nut"
                  : "Pick the round shank of a bolt that is a part of its own. This face is on something wider";
}

} // namespace spark3d::simulation
