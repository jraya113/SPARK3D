#include "topology.hpp"

#include "vectors.hpp"

#include "spark3d/meshedit/mesh_edit.hpp"

#include <algorithm>
#include <limits>
#include <map>
#include <numeric>
#include <unordered_map>

namespace spark3d::meshedit {
namespace {

constexpr double kSharp = 0.766; // Cosine of 40 degrees
constexpr std::size_t kMaxExactRim = 220; // The best cover of a rim takes time with its length cubed

} // namespace

std::vector<Side> SidesOf(const Triangles& mesh) {
    std::vector<Side> sides;
    sides.reserve(mesh.corners.size() * 3);
    for (std::size_t t = 0; t < mesh.corners.size(); ++t) {
        for (std::size_t i = 0; i < 3; ++i) {
            const auto from = mesh.corners[t][i], to = mesh.corners[t][(i + 1) % 3];
            sides.push_back({EdgeKey(from, to), static_cast<std::uint32_t>(t), from, to});
        }
    }
    std::sort(sides.begin(), sides.end(),
              [](const Side& a, const Side& b) { return a.key != b.key ? a.key < b.key : a.triangle < b.triangle; });
    return sides;
}

std::vector<std::vector<std::uint32_t>> OpeningsOf(const Triangles& mesh) {
    const auto sides = SidesOf(mesh);
    std::multimap<std::uint32_t, std::uint32_t> next;
    for (std::size_t i = 0; i < sides.size();) {
        std::size_t end = i + 1;
        while (end < sides.size() && sides[end].key == sides[i].key) {
            ++end;
        }
        if (end - i == 1) {
            next.emplace(sides[i].from, sides[i].to);
        }
        i = end;
    }
    std::vector<std::vector<std::uint32_t>> loops;
    while (!next.empty()) {
        std::vector<std::uint32_t> path{next.begin()->first};
        std::unordered_map<std::uint32_t, std::size_t> seen{{path.front(), 0}};
        while (true) {
            const auto step = next.find(path.back());
            if (step == next.end()) {
                break; // Only where triangles face opposite ways
            }
            const auto to = step->second;
            next.erase(step);
            const auto before = seen.find(to);
            if (before == seen.end()) {
                seen.emplace(to, path.size());
                path.push_back(to);
                continue;
            }
            // Rims that touch in a point come apart here.
            const auto start = static_cast<std::ptrdiff_t>(before->second);
            std::vector<std::uint32_t> loop(path.begin() + start, path.end());
            for (std::size_t i = before->second + 1; i < path.size(); ++i) {
                seen.erase(path[i]);
            }
            path.resize(before->second + 1);
            if (loop.size() >= 3) {
                loops.push_back(std::move(loop));
            }
            if (path.size() == 1) {
                break;
            }
        }
    }
    return loops;
}

Pieces PiecesOf(const Triangles& mesh) {
    std::vector<int> parent(mesh.points.size());
    std::iota(parent.begin(), parent.end(), 0);
    const auto root = [&](std::uint32_t point) {
        auto i = static_cast<std::size_t>(point);
        while (parent[i] != static_cast<int>(i)) {
            parent[i] = parent[static_cast<std::size_t>(parent[i])];
            i = static_cast<std::size_t>(parent[i]);
        }
        return i;
    };
    for (const auto& c : mesh.corners) {
        const auto a = root(c[0]);
        parent[root(c[1])] = static_cast<int>(a);
        parent[root(c[2])] = static_cast<int>(a);
    }
    Pieces pieces;
    std::unordered_map<std::size_t, int> numbers;
    pieces.of.reserve(mesh.corners.size());
    for (const auto& c : mesh.corners) {
        pieces.of.push_back(numbers.try_emplace(root(c[0]), static_cast<int>(numbers.size())).first->second);
    }
    pieces.count = static_cast<int>(numbers.size());
    return pieces;
}

Triangles WithoutLoosePoints(const Triangles& mesh) {
    constexpr auto kNone = std::numeric_limits<std::uint32_t>::max();
    std::vector<std::uint32_t> place(mesh.points.size(), kNone);
    Triangles out;
    out.corners = mesh.corners;
    for (auto& c : out.corners) {
        for (auto& corner : c) {
            if (place[corner] == kNone) {
                place[corner] = static_cast<std::uint32_t>(out.points.size());
                out.points.push_back(mesh.points[corner]);
            }
            corner = place[corner];
        }
    }
    return out;
}

double MeanSide(const Triangles& mesh) {
    double sum = 0.0;
    for (const auto& c : mesh.corners) {
        sum += Distance(mesh.points[c[0]], mesh.points[c[1]]) + Distance(mesh.points[c[1]], mesh.points[c[2]]) +
               Distance(mesh.points[c[2]], mesh.points[c[0]]);
    }
    return mesh.corners.empty() ? 0.0 : sum / (3.0 * static_cast<double>(mesh.corners.size()));
}

double SizeOf(const Triangles& mesh) {
    if (mesh.points.empty()) {
        return 0.0;
    }
    Vec3 low = mesh.points.front(), high = low;
    for (const auto& p : mesh.points) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    return Distance(low, high);
}

Result<Triangles> Ready(const Triangles& mesh) {
    for (const auto& c : mesh.corners) {
        if (c[0] >= mesh.points.size() || c[1] >= mesh.points.size() || c[2] >= mesh.points.size()) {
            return Result<Triangles>::Failure("The mesh is damaged");
        }
    }
    auto joined = kernel::JoinCorners(mesh);
    if (joined.corners.empty()) {
        return Result<Triangles>::Failure("The mesh has no triangles");
    }
    return Result<Triangles>::Success(std::move(joined));
}

std::vector<std::array<std::uint32_t, 3>> Cover(const std::vector<Vec3>& points, const std::vector<std::uint32_t>& rim) {
    std::vector<std::array<std::uint32_t, 3>> out;
    const std::size_t n = rim.size();
    if (n < 3) {
        return out;
    }
    const auto at = [&](std::size_t i) -> const Vec3& { return points[rim[i]]; };
    if (n <= kMaxExactRim) {
        // The triangulation with the least area, found from short stretches of the rim to long ones.
        std::vector<double> least(n * n, 0.0);
        std::vector<std::size_t> middle(n * n, 0);
        for (std::size_t span = 2; span < n; ++span) {
            for (std::size_t i = 0; i + span < n; ++i) {
                const std::size_t k = i + span;
                double best = std::numeric_limits<double>::max();
                for (std::size_t j = i + 1; j < k; ++j) {
                    const double sides = Dot(at(j) - at(i), at(j) - at(i)) + Dot(at(k) - at(j), at(k) - at(j)) +
                                         Dot(at(i) - at(k), at(i) - at(k));
                    // A little weight on the sides avoids slivers where the area does not decide.
                    const double cost = least[i * n + j] + least[j * n + k] + Length(AreaVector(at(i), at(j), at(k))) +
                                        1.0e-3 * sides;
                    if (cost < best) {
                        best = cost;
                        middle[i * n + k] = j;
                    }
                }
                least[i * n + k] = best;
            }
        }
        std::vector<std::pair<std::size_t, std::size_t>> open{{0, n - 1}};
        while (!open.empty()) {
            const auto [i, k] = open.back();
            open.pop_back();
            if (k - i < 2) {
                continue;
            }
            const std::size_t j = middle[i * n + k];
            // The rim runs along its triangles, so the cover has to run against it.
            out.push_back({rim[k], rim[j], rim[i]});
            open.emplace_back(i, j);
            open.emplace_back(j, k);
        }
        return out;
    }
    // Long rims: cut off the corner with the shortest third side again and again.
    std::vector<std::size_t> before(n), after(n);
    std::multimap<double, std::size_t> corners;
    std::vector<std::multimap<double, std::size_t>::iterator> entry(n);
    const auto cost = [&](std::size_t i) {
        // A corner that points outwards from the opening would fold the cover over.
        return Distance(at(before[i]), at(after[i]));
    };
    for (std::size_t i = 0; i < n; ++i) {
        before[i] = (i + n - 1) % n;
        after[i] = (i + 1) % n;
    }
    for (std::size_t i = 0; i < n; ++i) {
        entry[i] = corners.emplace(cost(i), i);
    }
    for (std::size_t left = n; left > 3; --left) {
        const std::size_t i = corners.begin()->second;
        corners.erase(corners.begin());
        const std::size_t a = before[i], b = after[i];
        out.push_back({rim[b], rim[i], rim[a]});
        after[a] = b;
        before[b] = a;
        for (const auto changed : {a, b}) {
            corners.erase(entry[changed]);
            entry[changed] = corners.emplace(cost(changed), changed);
        }
    }
    const std::size_t i = corners.begin()->second;
    out.push_back({rim[after[i]], rim[i], rim[before[i]]});
    return out;
}

std::vector<std::uint64_t> SharpEdges(const Triangles& mesh, bool sharp) {
    const auto sides = SidesOf(mesh);
    const auto normal = [&](std::uint32_t t) {
        const auto& c = mesh.corners[t];
        return Unit(AreaVector(mesh.points[c[0]], mesh.points[c[1]], mesh.points[c[2]]));
    };
    std::vector<std::uint64_t> out;
    for (std::size_t i = 0; i < sides.size();) {
        std::size_t end = i + 1;
        while (end < sides.size() && sides[end].key == sides[i].key) {
            ++end;
        }
        if (end - i != 2 || (sharp && Dot(normal(sides[i].triangle), normal(sides[i + 1].triangle)) < kSharp)) {
            out.push_back(sides[i].key);
        }
        i = end;
    }
    return out;
}

MeshCheck CheckMesh(const Triangles& mesh) {
    MeshCheck check;
    const auto sides = SidesOf(mesh);
    for (std::size_t i = 0; i < sides.size();) {
        std::size_t end = i + 1;
        while (end < sides.size() && sides[end].key == sides[i].key) {
            ++end;
        }
        check.badEdges += end - i > 2 ? 1 : 0;
        check.turnedEdges += end - i == 2 && sides[i].from == sides[i + 1].from ? 1 : 0;
        i = end;
    }
    check.openings = static_cast<int>(OpeningsOf(mesh).size());
    check.pieces = PiecesOf(mesh).count;
    return check;
}

} // namespace spark3d::meshedit
