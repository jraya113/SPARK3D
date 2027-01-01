#include "cell_body.hpp"

#include "in_parallel.hpp"
#include "integrate.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <numeric>
#include <unordered_map>
#include <utility>

namespace spark3d::simulation {

namespace {

using Corners = std::array<Vec3, 3>;
constexpr std::size_t kNowhere = std::numeric_limits<std::size_t>::max();

/// The outside of the mesh as flat triangles. Curved ones are cut into 16.
std::vector<Corners> FlatTriangles(const meshing::VolumeMesh& mesh) {
    std::vector<Corners> out;
    const auto at = [&mesh](int node) { return mesh.nodes[static_cast<std::size_t>(node)]; };
    for (const auto& face : mesh.faces) {
        for (const auto& t : face.triangles) {
            bool curved = false;
            for (std::size_t i = 0; i < 3; ++i) {
                const Vec3 a = at(t[i]);
                const Vec3 b = at(t[(i + 1) % 3]);
                curved = curved || Length(Minus(at(t[i + 3]), Times(Plus(a, b), 0.5))) > 1.0e-9 * Length(Minus(b, a));
            }
            const int parts = curved ? 4 : 1;
            const auto point = [&](int i, int j) {
                const double u = static_cast<double>(i) / parts;
                const double v = static_cast<double>(j) / parts;
                return PointIn(mesh, t, {1.0 - u - v, u, v}, 1.0).at;
            };
            for (int i = 0; i < parts; ++i) {
                for (int j = 0; i + j < parts; ++j) {
                    out.push_back({point(i, j), point(i + 1, j), point(i, j + 1)});
                    if (i + j + 1 < parts) {
                        out.push_back({point(i + 1, j), point(i + 1, j + 1), point(i, j + 1)});
                    }
                }
            }
        }
    }
    return out;
}

double Distance(const Vec3& p, const Corners& t) {
    const Vec3 normal = Cross(Minus(t[1], t[0]), Minus(t[2], t[0]));
    const double size = Length(normal);
    double nearest = std::numeric_limits<double>::max();
    bool over = size > 0.0;
    for (std::size_t i = 0; i < 3; ++i) {
        const Vec3 edge = Minus(t[(i + 1) % 3], t[i]);
        const Vec3 away = Minus(p, t[i]);
        over = over && Dot(Cross(normal, edge), away) >= 0.0;
        const double length = Dot(edge, edge);
        const double share = length > 0.0 ? std::clamp(Dot(away, edge) / length, 0.0, 1.0) : 0.0;
        nearest = std::min(nearest, Length(Minus(away, Times(edge, share))));
    }
    return over ? std::abs(Dot(Minus(p, t[0]), normal)) / size : nearest;
}

/// Takes the small steps out of the cut surfaces. The outside of the body stays, and where a cut
/// meets it, points only move along it.
void SmoothCuts(const CellBody& body, kernel::Triangles& mesh) {
    const double half = 0.5 * body.size;
    const std::array<int, 3> points{2 * body.count[0] + 1, 2 * body.count[1] + 1, 2 * body.count[2] + 1};
    const auto depthAt = [&](const Vec3& p) {
        const auto v = Values(Times(Minus(p, body.corner), 1.0 / half));
        std::array<int, 3> low{};
        std::array<double, 3> share{};
        for (std::size_t i = 0; i < 3; ++i) {
            low[i] = std::clamp(static_cast<int>(std::floor(v[i])), 0, points[i] - 2);
            share[i] = std::clamp(v[i] - low[i], 0.0, 1.0);
        }
        double sum = 0.0;
        for (int k = 0; k < 8; ++k) {
            const auto at = static_cast<std::size_t>(low[0] + (k & 1)) +
                            static_cast<std::size_t>(points[0]) * (static_cast<std::size_t>(low[1] + (k >> 1 & 1)) + static_cast<std::size_t>(points[1]) * static_cast<std::size_t>(low[2] + (k >> 2)));
            sum += ((k & 1) != 0 ? share[0] : 1.0 - share[0]) * ((k >> 1 & 1) != 0 ? share[1] : 1.0 - share[1]) * ((k >> 2) != 0 ? share[2] : 1.0 - share[2]) * static_cast<double>(body.depth[at]);
        }
        return sum;
    };
    enum class Moves : std::uint8_t { No, Along, Freely };
    std::vector<Moves> moves(mesh.points.size(), Moves::No);
    const auto outward = [&](const Vec3& p) {
        const double d = 0.5 * half;
        return Unit({depthAt({p.x - d, p.y, p.z}) - depthAt({p.x + d, p.y, p.z}), depthAt({p.x, p.y - d, p.z}) - depthAt({p.x, p.y + d, p.z}),
                     depthAt({p.x, p.y, p.z - d}) - depthAt({p.x, p.y, p.z + d})});
    };
    ForAll(moves.size(), [&](std::size_t i) {
        Vec3& p = mesh.points[i];
        const double depth = depthAt(p);
        moves[i] = depth > 0.7 * half ? Moves::Freely : depth > 0.05 * half ? Moves::Along : Moves::No;
        if (moves[i] == Moves::Along) { // Next to the outside, so it goes there and leaves a sharp edge.
            p = Plus(p, Times(outward(p), depth));
        }
    });
    for (int ring = 0; ring < 2; ++ring) {
        const auto before = moves;
        for (const auto& t : mesh.corners) {
            if (std::any_of(t.begin(), t.end(), [&before, ring](std::uint32_t c) { return before[c] == Moves::Freely || (ring > 0 && before[c] == Moves::Along); })) {
                for (const auto c : t) {
                    moves[c] = moves[c] == Moves::No ? Moves::Along : moves[c];
                }
            }
        }
    }
    std::vector<Vec3> normals(mesh.points.size()); // Of the outside
    ForAll(normals.size(), [&](std::size_t i) {
        if (moves[i] == Moves::Along) {
            normals[i] = outward(mesh.points[i]);
        }
    });
    std::vector<Vec3> sums(mesh.points.size());
    std::vector<int> counts(mesh.points.size());
    // One step in and one out, so that ribs do not get thinner
    for (int round = 0; round < 200; ++round) {
        std::fill(sums.begin(), sums.end(), Vec3{});
        std::fill(counts.begin(), counts.end(), 0);
        for (const auto& t : mesh.corners) {
            for (std::size_t i = 0; i < 3; ++i) {
                sums[t[i]] = Plus(sums[t[i]], Plus(mesh.points[t[(i + 1) % 3]], mesh.points[t[(i + 2) % 3]]));
                counts[t[i]] += 2;
            }
        }
        const double factor = round % 2 == 0 ? 0.5 : -0.51;
        ForAll(moves.size(), [&](std::size_t i) {
            if (moves[i] == Moves::No || counts[i] == 0) {
                return;
            }
            Vec3 step = Times(Minus(Times(sums[i], 1.0 / counts[i]), mesh.points[i]), factor);
            if (moves[i] == Moves::Along) {
                step = Minus(step, Times(normals[i], Dot(step, normals[i])));
            }
            mesh.points[i] = Plus(mesh.points[i], step);
        });
    }
    ForAll(moves.size(), [&](std::size_t i) { // Nothing may stick out of the body.
        if (moves[i] != Moves::No) {
            if (const double depth = depthAt(mesh.points[i]); depth < 0.0 || moves[i] == Moves::Along) {
                mesh.points[i] = Plus(mesh.points[i], Times(outward(mesh.points[i]), depth));
            }
        }
    });
}

} // namespace

int CellBody::CellAt(int x, int y, int z) const {
    if (x < 0 || y < 0 || z < 0 || x >= count[0] || y >= count[1] || z >= count[2]) {
        return -1;
    }
    return cellAt[static_cast<std::size_t>(x) + static_cast<std::size_t>(count[0]) * (static_cast<std::size_t>(y) + static_cast<std::size_t>(count[1]) * static_cast<std::size_t>(z))];
}

CellBody DivideIntoCells(const meshing::VolumeMesh& mesh, double size) {
    CellBody out;
    out.size = size;
    std::array<double, 3> low{1.0e300, 1.0e300, 1.0e300};
    std::array<double, 3> high{-1.0e300, -1.0e300, -1.0e300};
    for (const auto& node : mesh.nodes) {
        const auto v = Values(node);
        for (std::size_t i = 0; i < 3; ++i) {
            low[i] = std::min(low[i], v[i]);
            high[i] = std::max(high[i], v[i]);
        }
    }
    std::array<double, 3> start{};
    std::array<int, 3> points{};
    for (std::size_t i = 0; i < 3; ++i) {
        out.count[i] = static_cast<int>(std::ceil((high[i] - low[i]) / size - 1.0e-6)) + 2;
        start[i] = 0.5 * (low[i] + high[i]) - 0.5 * size * out.count[i];
        points[i] = 2 * out.count[i] + 1;
    }
    out.corner = {start[0], start[1], start[2]};
    const double half = 0.5 * size;
    const auto index = [&points](int x, int y, int z) {
        return static_cast<std::size_t>(x) + static_cast<std::size_t>(points[0]) * (static_cast<std::size_t>(y) + static_cast<std::size_t>(points[1]) * static_cast<std::size_t>(z));
    };
    const auto rows = static_cast<std::size_t>(points[1]) * static_cast<std::size_t>(points[2]);
    out.depth.assign(rows * static_cast<std::size_t>(points[0]), static_cast<float>(size));
    std::vector<std::vector<double>> crossings(rows); // Where each row along X goes through the outside
    for (const auto& t : FlatTriangles(mesh)) {
        std::array<int, 3> from{};
        std::array<int, 3> to{};
        for (std::size_t i = 0; i < 3; ++i) {
            const std::array v{Values(t[0])[i], Values(t[1])[i], Values(t[2])[i]};
            from[i] = std::max(0, static_cast<int>(std::ceil((*std::min_element(v.begin(), v.end()) - size - start[i]) / half)));
            to[i] = std::min(points[i] - 1, static_cast<int>(std::floor((*std::max_element(v.begin(), v.end()) + size - start[i]) / half)));
        }
        const Vec3 normal = Cross(Minus(t[1], t[0]), Minus(t[2], t[0]));
        for (int z = from[2]; z <= to[2]; ++z) {
            for (int y = from[1]; y <= to[1]; ++y) {
                // Rows are moved by next to nothing, so that none goes along an edge.
                const double py = start[1] + half * (y + 1.37e-6);
                const double pz = start[2] + half * (z + 2.91e-6);
                int turns = 0;
                for (std::size_t i = 0; i < 3; ++i) {
                    const Vec3& a = t[i];
                    const Vec3& b = t[(i + 1) % 3];
                    if ((a.z > pz) != (b.z > pz)) {
                        const bool up = b.z > a.z;
                        const double side = (b.y - a.y) * (pz - a.z) - (py - a.y) * (b.z - a.z);
                        turns += (up ? side > 0.0 : side < 0.0) ? 1 : 0;
                    }
                }
                if (turns % 2 == 1 && normal.x != 0.0) {
                    crossings[static_cast<std::size_t>(y) + static_cast<std::size_t>(points[1]) * static_cast<std::size_t>(z)].push_back(
                        t[0].x - (normal.y * (py - t[0].y) + normal.z * (pz - t[0].z)) / normal.x);
                }
                for (int x = from[0]; x <= to[0]; ++x) {
                    float& known = out.depth[index(x, y, z)];
                    known = std::min(known, static_cast<float>(Distance({start[0] + half * x, start[1] + half * y, start[2] + half * z}, t)));
                }
            }
        }
    }
    ForAll(rows, [&](std::size_t row) {
        auto& at = crossings[row];
        std::sort(at.begin(), at.end());
        std::size_t passed = 0;
        for (int x = 0; x < points[0]; ++x) {
            while (passed < at.size() && at[passed] < start[0] + half * x) {
                ++passed;
            }
            if (passed % 2 == 0) {
                float& depth = out.depth[row * static_cast<std::size_t>(points[0]) + static_cast<std::size_t>(x)];
                depth = -depth;
            }
        }
    });
    out.cellAt.assign(static_cast<std::size_t>(out.count[0]) * static_cast<std::size_t>(out.count[1]) * static_cast<std::size_t>(out.count[2]), -1);
    int place = 0;
    for (int z = 0; z < out.count[2]; ++z) {
        for (int y = 0; y < out.count[1]; ++y) {
            for (int x = 0; x < out.count[0]; ++x, ++place) {
                double sum = 0.0;
                for (int i = 0; i < 27; ++i) {
                    const int dx = i % 3;
                    const int dy = i / 3 % 3;
                    const int dz = i / 9;
                    const double weight = (dx == 1 ? 0.5 : 0.25) * (dy == 1 ? 0.5 : 0.25) * (dz == 1 ? 0.5 : 0.25);
                    sum += weight * std::clamp(0.5 + static_cast<double>(out.depth[index(2 * x + dx, 2 * y + dy, 2 * z + dz)]) / half, 0.0, 1.0);
                }
                if (sum > 0.15) {
                    out.cellAt[static_cast<std::size_t>(place)] = static_cast<int>(out.cells.size());
                    out.cells.push_back(place);
                    out.filled.push_back(sum);
                }
            }
        }
    }
    return out;
}

namespace {

/// Makes the surface where a field passes a value
class SurfaceFinding {
public:
    SurfaceFinding(const CellBody& body, const std::vector<double>& values, double limit, double reach)
        : body_(body), values_(values), limit_(limit), reach_(reach) {}

    kernel::Triangles Run();

private:
    std::size_t CellIndex(int x, int y, int z);
    void SmoothField();
    kernel::Vec3 Place(std::size_t i);
    unsigned int Between(std::size_t a, std::size_t b);
    void MakeTriangles();
    void DivideCube(int x, int y, int z);

    const CellBody& body_;
    const std::vector<double>& values_;
    double limit_;
    double reach_;
    std::array<int, 3> points_;
    std::size_t nx_ = 0;
    std::size_t ny_ = 0;
    std::vector<double> all_;
    std::vector<float> field_;
    kernel::Triangles out_;
    std::unordered_map<std::uint64_t, std::uint32_t> known_; // The point on the line between two others
    double half_ = 0.0;
    std::array<std::size_t, 3> next_;
};

kernel::Triangles SurfaceFinding::Run() {
    points_ = std::array<int, 3>{2 * body_.count[0] + 1, 2 * body_.count[1] + 1, 2 * body_.count[2] + 1};
    nx_ = static_cast<std::size_t>(points_[0]);
    ny_ = static_cast<std::size_t>(points_[1]);
    // The values go on for two cells outside of the body, so that the cut meets the outside cleanly.
    all_ = std::vector<double>(body_.cellAt.size(), -1.0);
    for (std::size_t c = 0; c < body_.cells.size(); ++c) {
        all_[static_cast<std::size_t>(body_.cells[c])] = values_[c];
    }
    SmoothField();

    half_ = 0.5 * body_.size;
    next_ = std::array<std::size_t, 3>{1, nx_, nx_ * ny_};
    MakeTriangles();
    SmoothCuts(body_, out_);
    return out_;
}

std::size_t SurfaceFinding::CellIndex(int x, int y, int z) {
    return x < 0 || y < 0 || z < 0 || x >= body_.count[0] || y >= body_.count[1] || z >= body_.count[2]
               ? kNowhere
               : static_cast<std::size_t>(x) +
                     static_cast<std::size_t>(body_.count[0]) *
                         (static_cast<std::size_t>(y) + static_cast<std::size_t>(body_.count[1]) * static_cast<std::size_t>(z));
}

void SurfaceFinding::SmoothField() {
    for (int pass = 0; pass < 2; ++pass) {
        const auto before = all_;
        ForAll(all_.size(), [&](std::size_t i) {
            if (before[i] >= 0.0) {
                return;
            }
            const int x = static_cast<int>(i) % body_.count[0];
            const int y = static_cast<int>(i) / body_.count[0] % body_.count[1];
            const int z = static_cast<int>(i) / body_.count[0] / body_.count[1];
            double sum = 0.0;
            double weight = 0.0;
            for (int k = 0; k < 27; ++k) {
                const int dx = k % 3 - 1;
                const int dy = k / 3 % 3 - 1;
                const int dz = k / 9 - 1;
                const std::size_t other = CellIndex(x + dx, y + dy, z + dz);
                if (other != kNowhere && before[other] >= 0.0) {
                    const double share = 1.0 / (dx * dx + dy * dy + dz * dz);
                    sum += share * before[other];
                    weight += share;
                }
            }
            all_[i] = weight > 0.0 ? sum / weight : -1.0;
        });
    }
    field_ = std::vector<float>(body_.depth);
    ForAll(field_.size(), [&](std::size_t i) {
        if (static_cast<double>(field_[i]) <= -0.99 * body_.size) {
            return;
        }
        const std::array<int, 3> at{static_cast<int>(i % nx_), static_cast<int>(i / nx_ % ny_), static_cast<int>(i / nx_ / ny_)};
        double sum = 0.0;
        int found = 0;
        for (int k = 0; k < 8; ++k) { // A point between cells takes the mean of them.
            const std::size_t cell = CellIndex((at[0] - (k & 1)) / 2 - (at[0] == 0 ? 1 : 0), (at[1] - (k >> 1 & 1)) / 2 - (at[1] == 0 ? 1 : 0),
                                               (at[2] - (k >> 2)) / 2 - (at[2] == 0 ? 1 : 0));
            if (cell != kNowhere && all_[cell] >= 0.0) {
                sum += all_[cell];
                ++found;
            }
        }
        const double inside = found > 0 ? (sum / found - limit_) * reach_ : -body_.size;
        field_[i] = static_cast<float>(std::min(static_cast<double>(field_[i]), inside));
    });
}

kernel::Vec3 SurfaceFinding::Place(std::size_t i) {
    return Plus(body_.corner, {half_ * static_cast<double>(i % nx_), half_ * static_cast<double>(i / nx_ % ny_),
                               half_ * static_cast<double>(i / nx_ / ny_)});
}

unsigned int SurfaceFinding::Between(std::size_t a, std::size_t b) {
    const auto key = static_cast<std::uint64_t>(std::min(a, b)) << 32U | static_cast<std::uint64_t>(std::max(a, b));
    const auto [it, isNew] = known_.try_emplace(key, static_cast<std::uint32_t>(out_.points.size()));
    if (isNew) {
        const double fa = field_[a];
        const double share = std::clamp(fa / (fa - static_cast<double>(field_[b])), 0.01, 0.99);
        out_.points.push_back(Plus(Times(Place(a), 1.0 - share), Times(Place(b), share)));
    }
    return it->second;
}

void SurfaceFinding::MakeTriangles() {
    for (int z = 0; z + 1 < points_[2]; ++z) {
        for (int y = 0; y + 1 < points_[1]; ++y) {
            for (int x = 0; x + 1 < points_[0]; ++x) {
                DivideCube(x, y, z);
            }
        }
    }
}

void SurfaceFinding::DivideCube(int x, int y, int z) {
    const std::size_t first = static_cast<std::size_t>(x) + nx_ * (static_cast<std::size_t>(y) + ny_ * static_cast<std::size_t>(z));
    int inside = 0;
    for (std::size_t k = 0; k < 8; ++k) {
        inside += field_[first + (k & 1U) * next_[0] + (k >> 1U & 1U) * next_[1] + (k >> 2U) * next_[2]] > 0.0F ? 1 : 0;
    }
    if (inside == 0 || inside == 8) {
        return;
    }
    std::array<std::size_t, 3> order{0, 1, 2};
    do { // Six tetrahedra fill the cube, one for each way along its edges.
        std::array<std::size_t, 4> in{};
        std::array<std::size_t, 4> away{};
        std::size_t ins = 0;
        std::size_t outs = 0;
        std::size_t corner = first;
        for (std::size_t i = 0; i < 4; ++i) {
            corner += i > 0 ? next_[order[i - 1]] : 0;
            (field_[corner] > 0.0F ? in[ins++] : away[outs++]) = corner;
        }
        if (ins == 0 || outs == 0) {
            continue;
        }
        Vec3 outward;
        for (std::size_t i = 0; i < 4; ++i) {
            outward = i < outs ? Plus(outward, Times(Place(away[i]), 1.0 / static_cast<double>(outs))) : outward;
            outward = i < ins ? Minus(outward, Times(Place(in[i]), 1.0 / static_cast<double>(ins))) : outward;
        }
        const auto add = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
            const Vec3 normal = Cross(Minus(out_.points[b], out_.points[a]), Minus(out_.points[c], out_.points[a]));
            out_.corners.push_back(Dot(normal, outward) < 0.0 ? std::array{a, c, b} : std::array{a, b, c});
        };
        if (ins == 2) {
            const auto a = Between(in[0], away[0]);
            const auto b = Between(in[0], away[1]);
            const auto c = Between(in[1], away[1]);
            const auto d = Between(in[1], away[0]);
            add(a, b, c);
            add(a, c, d);
        } else {
            const std::size_t alone = ins == 1 ? in[0] : away[0];
            const auto& others = ins == 1 ? away : in;
            add(Between(alone, others[0]), Between(alone, others[1]), Between(alone, others[2]));
        }
    } while (std::next_permutation(order.begin(), order.end()));
}

} // namespace

kernel::Triangles SurfaceAbove(const CellBody& body, const std::vector<double>& values, double limit, double reach) {
    return SurfaceFinding(body, values, limit, reach).Run();
}

kernel::Triangles LargestPiece(const kernel::Triangles& surface, double& volume, bool& hollow) {
    std::vector<std::uint32_t> root(surface.points.size());
    std::iota(root.begin(), root.end(), 0U);
    const auto find = [&root](std::uint32_t i) {
        while (root[i] != i) {
            root[i] = root[root[i]];
            i = root[i];
        }
        return i;
    };
    for (const auto& t : surface.corners) {
        root[find(t[1])] = find(t[0]);
        root[find(t[2])] = find(t[0]);
    }
    std::vector<double> volumes(root.size(), 0.0);
    for (const auto& t : surface.corners) {
        volumes[find(t[0])] += Dot(surface.points[t[0]], Cross(surface.points[t[1]], surface.points[t[2]])) / 6.0;
    }
    const auto largest = static_cast<std::uint32_t>(std::max_element(volumes.begin(), volumes.end()) - volumes.begin());
    kernel::Triangles out;
    std::vector<std::uint32_t> placed(root.size(), std::numeric_limits<std::uint32_t>::max());
    volume = 0.0;
    hollow = false;
    for (std::uint32_t i = 0; i < volumes.size(); ++i) {
        volume += i == largest || volumes[i] < 0.0 ? volumes[i] : 0.0;
        hollow = hollow || volumes[i] < 0.0;
    }
    for (auto t : surface.corners) {
        if (const auto piece = find(t[0]); piece != largest && volumes[piece] > 0.0) {
            continue;
        }
        for (auto& corner : t) {
            auto& at = placed[corner];
            if (at == std::numeric_limits<std::uint32_t>::max()) {
                at = static_cast<std::uint32_t>(out.points.size());
                out.points.push_back(surface.points[corner]);
            }
            corner = at;
        }
        out.corners.push_back(t);
    }
    return out;
}

} // namespace spark3d::simulation
