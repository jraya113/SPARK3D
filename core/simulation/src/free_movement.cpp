// Whether a part can still move as a whole.
#include "free_movement.hpp"

#include "contact_search.hpp"
#include "vec.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <numeric>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::simulation {

using meshing::VolumeMesh;

namespace {

/// Finds a direction in which a matrix without negative eigenvalues is zero, or nothing.
std::vector<double> FreeDirection(std::vector<std::vector<double>> a) {
    const std::size_t n = a.size();
    std::vector<double> first(n);
    for (std::size_t i = 0; i < n; ++i) {
        first[i] = a[i][i];
    }
    std::vector<std::size_t> order; // The rows that have been taken away
    std::vector<bool> done(n, false);
    while (order.size() < n) {
        std::size_t best = n;
        double most = 1.0e-8;
        for (std::size_t i = 0; i < n; ++i) {
            const double share = first[i] > 0.0 ? a[i][i] / first[i] : 0.0;
            if (!done[i] && share > most) {
                most = share;
                best = i;
            }
        }
        if (best == n) {
            break;
        }
        done[best] = true;
        order.push_back(best);
        for (std::size_t i = 0; i < n; ++i) {
            if (!done[i] && a[i][best] != 0.0) {
                const double factor = a[i][best] / a[best][best];
                for (std::size_t k = 0; k < n; ++k) {
                    if (!done[k]) {
                        a[i][k] -= factor * a[best][k];
                    }
                }
            }
        }
    }
    const auto open = std::find(done.begin(), done.end(), false);
    if (open == done.end()) {
        return {};
    }
    std::vector<double> x(n, 0.0);
    x[static_cast<std::size_t>(open - done.begin())] = 1.0;
    for (auto it = order.rbegin(); it != order.rend(); ++it) {
        double sum = 0.0;
        for (std::size_t k = 0; k < n; ++k) {
            sum += k == *it ? 0.0 : a[*it][k] * x[k];
        }
        x[*it] = -sum / a[*it][*it];
    }
    return x;
}

std::string AxisName(const Vec3& d) {
    constexpr const char* names[] = {"X", "Y", "Z"};
    const auto v = Values(Unit(d));
    for (std::size_t i = 0; i < 3; ++i) {
        if (std::abs(v[i]) > 0.95) {
            return std::string("the ") + names[i] + " direction";
        }
    }
    return "a slanted direction";
}

/// The number of the separate piece that each node belongs to.
std::vector<int> PiecesOf(const VolumeMesh& mesh, const std::vector<PrintMesh::Wedge>& wedges, int& count) {
    std::vector<int> parent(mesh.nodes.size());
    std::iota(parent.begin(), parent.end(), 0);
    const auto root = [&parent](int n) {
        while (parent[static_cast<std::size_t>(n)] != n) {
            auto& up = parent[static_cast<std::size_t>(n)];
            up = parent[static_cast<std::size_t>(up)];
            n = up;
        }
        return n;
    };
    const auto join = [&](const auto& elements) {
        for (const auto& e : elements) {
            for (const int n : e) {
                parent[static_cast<std::size_t>(root(n))] = root(e[0]);
            }
        }
    };
    join(mesh.elements);
    join(wedges);
    std::vector<int> number(parent.size(), -1);
    std::vector<int> piece(parent.size());
    count = 0;
    for (std::size_t n = 0; n < parent.size(); ++n) {
        auto& id = number[static_cast<std::size_t>(root(static_cast<int>(n)))];
        if (id < 0) {
            id = count++;
        }
        piece[n] = id;
    }
    return piece;
}

} // namespace

std::string FreeMovement(const VolumeMesh& mesh, const std::vector<PrintMesh::Wedge>& wedges, const std::map<int, Hold>& holds) {
    int pieces = 0;
    const auto pieceOf = PiecesOf(mesh, wedges, pieces);
    for (int piece = 0; piece < pieces; ++piece) {
        Vec3 center;
        double count = 0.0;
        double reach = 0.0;
        for (std::size_t n = 0; n < mesh.nodes.size(); ++n) {
            if (pieceOf[n] == piece) {
                center = Plus(center, mesh.nodes[n]);
                count += 1.0;
            }
        }
        center = Times(center, 1.0 / count);
        for (std::size_t n = 0; n < mesh.nodes.size(); ++n) {
            if (pieceOf[n] == piece) {
                reach = std::max(reach, Length(Minus(mesh.nodes[n], center)));
            }
        }
        Matrix<6> held{};
        double rows = 0.0;
        for (const auto& [node, hold] : holds) {
            if (pieceOf[static_cast<std::size_t>(node)] != piece) {
                continue;
            }
            const Vec3 arm = Times(Minus(mesh.nodes[static_cast<std::size_t>(node)], center), 1.0 / reach);
            for (const auto& d : hold.directions) {
                const Vec3 turn = Cross(arm, d);
                const std::array<double, 6> row{d.x, d.y, d.z, turn.x, turn.y, turn.z};
                for (std::size_t i = 0; i < 6; ++i) {
                    for (std::size_t k = 0; k < 6; ++k) {
                        held[i][k] += row[i] * row[k];
                    }
                }
                rows += 1.0;
            }
        }
        const std::string who = pieces > 1 ? "One of the separate pieces of the body" : "The part";
        if (rows == 0.0) {
            return who + " is not held by any support";
        }
        const auto modes = EigenOf(held);
        if (modes.values[0] > 1.0e-9 * rows) {
            continue;
        }
        const auto& m = modes.vectors[0];
        const Vec3 slide{m[0], m[1], m[2]};
        const Vec3 turn{m[3], m[4], m[5]};
        return Length(turn) > 0.3 ? who + " can still turn around " + AxisName(turn) + ". Add a support that stops it"
                                  : who + " can still slide in " + AxisName(slide) + ". Add a support that stops it";
    }
    return {};
}

std::string FreeMovement(const VolumeMesh& mesh, const std::map<int, Hold>& holds, const std::vector<TouchingParts>& touching,
                         const std::vector<MeshPart>& parts) {
    int count = 0;
    const auto pieceOf = PiecesOf(mesh, {}, count);
    const auto pieces = static_cast<std::size_t>(count);
    std::vector<Vec3> centers(pieces);
    std::vector<double> nodes(pieces, 0.0);
    std::vector<double> reaches(pieces, 0.0);
    std::vector<std::string> names(pieces);
    const auto piece = [&pieceOf](std::size_t node) { return static_cast<std::size_t>(pieceOf[node]); };
    for (const auto& part : parts) {
        for (std::size_t n = part.nodes.begin; n < part.nodes.end; ++n) {
            centers[piece(n)] = Plus(centers[piece(n)], mesh.nodes[n]);
            nodes[piece(n)] += 1.0;
            names[piece(n)] = part.name;
        }
    }
    for (std::size_t p = 0; p < pieces; ++p) {
        centers[p] = Times(centers[p], 1.0 / nodes[p]);
    }
    for (std::size_t n = 0; n < mesh.nodes.size(); ++n) {
        reaches[piece(n)] = std::max(reaches[piece(n)], Length(Minus(mesh.nodes[n], centers[piece(n)])));
    }
    std::vector<std::vector<double>> held(6 * pieces, std::vector<double>(6 * pieces, 0.0));
    // How far a node moves in a direction when its piece moves or turns by one
    using Row = std::vector<std::pair<std::size_t, double>>;
    const auto take = [&](Row& row, int node, const Vec3& d, double factor) {
        const auto n = static_cast<std::size_t>(node);
        const auto p = piece(n);
        const Vec3 turn = Cross(Times(Minus(mesh.nodes[n], centers[p]), 1.0 / reaches[p]), d);
        const std::array<double, 6> values{d.x, d.y, d.z, turn.x, turn.y, turn.z};
        for (std::size_t i = 0; i < 6; ++i) {
            row.emplace_back(6 * p + i, factor * values[i]);
        }
    };
    const auto add = [&held](const Row& row, double weight) {
        for (const auto& [i, a] : row) {
            for (const auto& [k, b] : row) {
                held[i][k] += weight * a * b;
            }
        }
    };
    std::vector<bool> supported(pieces, false);
    for (const auto& [node, hold] : holds) {
        for (const auto& d : hold.directions) {
            Row row;
            take(row, node, d, 1.0);
            add(row, 1.0 / nodes[piece(static_cast<std::size_t>(node))]);
            supported[piece(static_cast<std::size_t>(node))] = true;
        }
    }
    for (const auto& pair : touching) {
        for (const auto& touch : pair.nodes) {
            for (const Vec3& axis : {Vec3{1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, 0, 1}}) {
                Row row;
                take(row, touch.node, axis, 1.0);
                for (std::size_t i = 0; i < 6; ++i) {
                    take(row, (*touch.on)[i], axis, -touch.shape[i]);
                }
                add(row, 1.0 / static_cast<double>(pair.nodes.size()));
            }
            supported[piece(static_cast<std::size_t>(touch.node))] = true;
            supported[piece(static_cast<std::size_t>((*touch.on)[0]))] = true;
        }
    }
    for (std::size_t p = 0; p < pieces; ++p) {
        if (!supported[p]) {
            return names[p] + " touches no other part and is not held by any support. Move it against another part, make the contact distance larger, or take it out of the study";
        }
    }
    const auto free = FreeDirection(std::move(held));
    if (free.empty()) {
        return {};
    }
    std::size_t most = 0;
    for (std::size_t i = 0; i < free.size(); ++i) {
        most = std::abs(free[i]) > std::abs(free[most]) ? i : most;
    }
    const std::size_t p = most / 6;
    const Vec3 slide{free[6 * p], free[6 * p + 1], free[6 * p + 2]};
    const Vec3 turn{free[6 * p + 3], free[6 * p + 4], free[6 * p + 5]};
    return Length(turn) > 0.3 * Length(slide) ? names[p] + " can still turn around " + AxisName(turn) + ". Add a support that stops it"
                                              : names[p] + " can still slide in " + AxisName(slide) + ". Add a support that stops it";
}

} // namespace spark3d::simulation
