#include "topology.hpp"
#include "vectors.hpp"

#include "spark3d/meshedit/distance_field.hpp"
#include "spark3d/meshedit/mesh_edit.hpp"

#include <algorithm>
#include <limits>
#include <numeric>
#include <queue>
#include <set>

namespace spark3d::meshedit {
namespace {

using Out = Result<Triangles>;
using Index = std::uint32_t;

void KeepOnly(Triangles& mesh, const std::vector<bool>& keep) {
    std::size_t at = 0;
    for (std::size_t t = 0; t < mesh.corners.size(); ++t) {
        if (keep[t]) {
            mesh.corners[at++] = mesh.corners[t];
        }
    }
    mesh.corners.resize(at);
}

int RemoveDoubles(Triangles& mesh) {
    std::vector<bool> keep(mesh.corners.size(), true);
    std::set<std::array<Index, 3>> seen;
    for (std::size_t t = 0; t < mesh.corners.size(); ++t) {
        auto sorted = mesh.corners[t];
        std::sort(sorted.begin(), sorted.end());
        keep[t] = seen.insert(sorted).second;
    }
    const auto before = mesh.corners.size();
    KeepOnly(mesh, keep);
    return static_cast<int>(before - mesh.corners.size());
}

/// Edges with more than two triangles: those that hang loose go first, then the smallest.
int RemoveFlaps(Triangles& mesh) {
    int removed = 0;
    for (int round = 0; round < 20; ++round) {
        const auto sides = SidesOf(mesh);
        std::vector<int> loose(mesh.corners.size(), 0);
        std::vector<std::pair<std::size_t, std::size_t>> crowded;
        for (std::size_t i = 0; i < sides.size();) {
            std::size_t end = i + 1;
            while (end < sides.size() && sides[end].key == sides[i].key) {
                ++end;
            }
            if (end - i == 1) {
                ++loose[sides[i].triangle];
            } else if (end - i > 2) {
                crowded.emplace_back(i, end);
            }
            i = end;
        }
        if (crowded.empty()) {
            break;
        }
        std::vector<bool> keep(mesh.corners.size(), true);
        const auto area = [&](Index t) {
            const auto& c = mesh.corners[t];
            return Length(AreaVector(mesh.points[c[0]], mesh.points[c[1]], mesh.points[c[2]]));
        };
        for (const auto& [first, last] : crowded) {
            std::vector<Index> here;
            for (std::size_t i = first; i < last; ++i) {
                if (keep[sides[i].triangle]) {
                    here.push_back(sides[i].triangle);
                }
            }
            std::sort(here.begin(), here.end(), [&](Index a, Index b) {
                return loose[a] != loose[b] ? loose[a] > loose[b] : area(a) != area(b) ? area(a) < area(b) : a < b;
            });
            for (std::size_t i = 0; i + 2 < here.size(); ++i) {
                keep[here[i]] = false;
                ++removed;
            }
        }
        KeepOnly(mesh, keep);
    }
    return removed;
}

double Volume(const Triangles& mesh, const std::vector<Index>& triangles) {
    double sum = 0.0;
    for (const auto t : triangles) {
        const auto& c = mesh.corners[t];
        sum += Dot(mesh.points[c[0]], Cross(mesh.points[c[1]], mesh.points[c[2]])) / 6.0;
    }
    return sum;
}

/// Turns the triangles of each piece the same way, and pieces that were mixed or alone outwards.
int TurnOutwards(Triangles& mesh) {
    const auto sides = SidesOf(mesh);
    struct Link {
        Index other;
        bool same; // Both run along the edge in the same direction, so one has to turn
    };
    std::vector<std::vector<Link>> links(mesh.corners.size());
    for (std::size_t i = 0; i + 1 < sides.size(); ++i) {
        if (sides[i].key == sides[i + 1].key) {
            const bool same = sides[i].from == sides[i + 1].from;
            links[sides[i].triangle].push_back({sides[i + 1].triangle, same});
            links[sides[i + 1].triangle].push_back({sides[i].triangle, same});
        }
    }
    int turned = 0;
    std::vector<int> state(mesh.corners.size(), -1);
    std::vector<std::vector<Index>> pieces;
    std::vector<bool> mixed;
    for (std::size_t start = 0; start < state.size(); ++start) {
        if (state[start] >= 0) {
            continue;
        }
        std::vector<Index> piece{static_cast<Index>(start)};
        state[start] = 0;
        std::size_t flipped = 0;
        for (std::size_t i = 0; i < piece.size(); ++i) {
            for (const auto& link : links[piece[i]]) {
                if (state[link.other] < 0) {
                    state[link.other] = link.same ? 1 - state[piece[i]] : state[piece[i]];
                    flipped += state[link.other] == 1 ? 1 : 0;
                    piece.push_back(link.other);
                }
            }
        }
        for (const auto t : piece) {
            if (state[t] == 1) {
                std::swap(mesh.corners[t][1], mesh.corners[t][2]);
            }
        }
        mixed.push_back(flipped > 0);
        pieces.push_back(std::move(piece));
    }
    // One piece is always a body. Of several, a piece that faces inwards can be a hollow space, so a
    // piece that was in order stays when another one encloses it.
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        bool turn = Volume(mesh, pieces[i]) < 0.0;
        if (turn && !mixed[i] && pieces.size() > 1 && pieces.size() <= 200) {
            Triangles others;
            others.points = mesh.points;
            for (std::size_t j = 0; j < pieces.size(); ++j) {
                for (const auto t : pieces[j]) {
                    if (j != i) {
                        others.corners.push_back(mesh.corners[t]);
                    }
                }
            }
            turn = std::abs(DistanceField(others).Winding(mesh.points[mesh.corners[pieces[i].front()][0]])) < 0.5;
        }
        if (turn) {
            for (const auto t : pieces[i]) {
                std::swap(mesh.corners[t][1], mesh.corners[t][2]);
            }
        }
        turned += turn || mixed[i] ? 1 : 0;
    }
    return turned;
}

/// Covers a rim with triangles of about the size of those around it, that run on smoothly from them.
void FillSmoothly(Triangles& mesh, const std::vector<Index>& rim) {
    const auto cover = Cover(mesh.points, rim);
    double length = 0.0;
    for (std::size_t i = 0; i < rim.size(); ++i) {
        length += Distance(mesh.points[rim[i]], mesh.points[rim[(i + 1) % rim.size()]]);
    }
    length /= static_cast<double>(rim.size());
    Triangles patch;
    patch.points = mesh.points;
    patch.corners = cover;
    if (rim.size() > 4) {
        patch = Remesh(WithoutLoosePoints(patch), {length, 6, false, true, false});
    } else {
        patch = WithoutLoosePoints(patch);
    }
    // The rim kept its very points, so equal places are equal points.
    const auto before = [](const Vec3& a, const Vec3& b) {
        return a.x != b.x ? a.x < b.x : a.y != b.y ? a.y < b.y : a.z < b.z;
    };
    std::vector<Index> sorted = rim;
    std::sort(sorted.begin(), sorted.end(), [&](Index a, Index b) { return before(mesh.points[a], mesh.points[b]); });
    std::vector<Index> place;
    std::vector<Index> fresh;
    for (const auto& p : patch.points) {
        const auto found = std::lower_bound(sorted.begin(), sorted.end(), p,
                                            [&](Index a, const Vec3& b) { return before(mesh.points[a], b); });
        if (found != sorted.end() && !before(p, mesh.points[*found])) {
            place.push_back(*found);
            continue;
        }
        place.push_back(static_cast<Index>(mesh.points.size()));
        fresh.push_back(place.back());
        mesh.points.push_back(p);
    }
    const std::size_t old = mesh.corners.size();
    for (const auto& c : patch.corners) {
        mesh.corners.push_back({place[c[0]], place[c[1]], place[c[2]]});
    }
    if (fresh.empty()) {
        return;
    }
    // The patch with two rows of triangles around it says how the surface has to run on.
    std::vector<bool> near(mesh.points.size(), false);
    for (const auto p : rim) {
        near[p] = true;
    }
    std::vector<bool> taken(old, false);
    for (int row = 0; row < 2; ++row) {
        std::vector<bool> next = near;
        for (std::size_t t = 0; t < old; ++t) {
            const auto& c = mesh.corners[t];
            if (near[c[0]] || near[c[1]] || near[c[2]]) {
                taken[t] = true;
                next[c[0]] = next[c[1]] = next[c[2]] = true;
            }
        }
        near = std::move(next);
    }
    Triangles part;
    std::vector<Index> to(mesh.points.size(), std::numeric_limits<Index>::max());
    std::vector<Index> from;
    std::vector<bool> fixed;
    const Index firstFresh = fresh.front(); // Fresh points come last
    for (std::size_t t = 0; t < mesh.corners.size(); ++t) {
        if (t < old && !taken[t]) {
            continue;
        }
        auto c = mesh.corners[t];
        for (auto& corner : c) {
            if (to[corner] == std::numeric_limits<Index>::max()) {
                to[corner] = static_cast<Index>(part.points.size());
                part.points.push_back(mesh.points[corner]);
                from.push_back(corner);
                fixed.push_back(corner < firstFresh);
            }
            corner = to[corner];
        }
        part.corners.push_back(c);
    }
    // The outer rim of this part has no neighbors outside, so its bends mean nothing. They do not change.
    Fair(part, fixed);
    for (std::size_t i = 0; i < from.size(); ++i) {
        mesh.points[from[i]] = part.points[i];
    }
}

double DistanceToRim(const Triangles& mesh, const std::vector<Index>& rim, const Vec3& p) {
    double least = std::numeric_limits<double>::max();
    for (std::size_t i = 0; i < rim.size(); ++i) {
        const Vec3 a = mesh.points[rim[i]], ab = mesh.points[rim[(i + 1) % rim.size()]] - a;
        const double length = Dot(ab, ab);
        const double t = length > 0.0 ? std::clamp(Dot(p - a, ab) / length, 0.0, 1.0) : 0.0;
        least = std::min(least, Distance(p, a + ab * t));
    }
    return least;
}

} // namespace

Out RepairMesh(const Triangles& mesh, RepairReport* report) {
    auto ready = Ready(mesh);
    if (!ready) {
        return ready;
    }
    auto& fixed = ready.value;
    RepairReport done;
    done.removedTriangles = static_cast<int>(mesh.corners.size() - fixed.corners.size());
    done.removedTriangles += RemoveDoubles(fixed) + RemoveFlaps(fixed);
    done.turnedPieces = TurnOutwards(fixed);
    // Covering one opening can leave another where rims touch.
    for (int round = 0; round < 4; ++round) {
        const auto rims = OpeningsOf(fixed);
        if (rims.empty()) {
            break;
        }
        for (const auto& rim : rims) {
            FillSmoothly(fixed, rim);
            ++done.closedOpenings;
        }
        done.removedTriangles += RemoveDoubles(fixed) + RemoveFlaps(fixed);
    }
    fixed = WithoutLoosePoints(fixed);
    if (fixed.corners.empty()) {
        return Out::Failure("The mesh has only double or loose triangles");
    }
    // A piece that was open can only now be told inside from outside.
    done.turnedPieces += TurnOutwards(fixed);
    if (!CheckMesh(fixed).Closed()) {
        return Out::Failure("This mesh is too damaged for a simple repair. Use Rebuild");
    }
    if (report != nullptr) {
        *report = done;
    }
    return ready;
}

Out EraseAndFill(const Triangles& mesh, const std::vector<Vec3>& points, double radius) {
    auto ready = Ready(mesh);
    if (!ready) {
        return ready;
    }
    auto& out = ready.value;
    if (points.empty()) {
        return Out::Failure("Click a place on the mesh");
    }
    if (!(radius >= 0.0) || radius > SizeOf(out)) {
        return Out::Failure("Enter a radius that fits the mesh");
    }
    std::vector<std::vector<Index>> openBefore = OpeningsOf(out);
    std::vector<bool> keep(out.corners.size(), true);
    if (radius > 0.0) {
        const DistanceField field(out);
        std::vector<std::vector<Index>> around(out.points.size());
        for (std::size_t t = 0; t < out.corners.size(); ++t) {
            for (const auto corner : out.corners[t]) {
                around[corner].push_back(static_cast<Index>(t));
            }
        }
        for (const auto& p : points) {
            // From the triangle under the click to its neighbors, so that another wall nearby stays.
            const auto start = static_cast<Index>(field.NearestTo(p).triangle);
            std::vector<Index> open{start};
            keep[start] = false;
            for (std::size_t i = 0; i < open.size(); ++i) {
                for (const auto corner : out.corners[open[i]]) {
                    if (Distance(out.points[corner], p) > radius) {
                        continue;
                    }
                    for (const auto next : around[corner]) {
                        const auto& c = out.corners[next];
                        const bool inside = std::all_of(c.begin(), c.end(), [&](Index q) {
                            return Distance(out.points[q], p) <= radius;
                        });
                        if (keep[next] && inside) {
                            keep[next] = false;
                            open.push_back(next);
                        }
                    }
                }
            }
        }
    }
    const std::size_t left = static_cast<std::size_t>(std::count(keep.begin(), keep.end(), true));
    if (left < 4) {
        return Out::Failure("Nothing would be left of the mesh. Enter a smaller radius");
    }
    KeepOnly(out, keep);
    const auto rims = OpeningsOf(out);
    if (rims.empty()) {
        return Out::Failure("The mesh has no opening here");
    }
    std::set<std::size_t> chosen;
    if (radius > 0.0) {
        // The openings that were there before stay, unless the erased part reaches them.
        std::set<std::vector<Index>> old;
        const auto sorted = [](std::vector<Index> rim) {
            std::sort(rim.begin(), rim.end());
            return rim;
        };
        for (const auto& rim : openBefore) {
            old.insert(sorted(rim));
        }
        for (std::size_t i = 0; i < rims.size(); ++i) {
            if (old.count(sorted(rims[i])) == 0) {
                chosen.insert(i);
            }
        }
    } else {
        for (const auto& p : points) {
            std::size_t best = 0;
            double least = std::numeric_limits<double>::max();
            for (std::size_t i = 0; i < rims.size(); ++i) {
                const double distance = DistanceToRim(out, rims[i], p);
                if (distance < least) {
                    least = distance;
                    best = i;
                }
            }
            chosen.insert(best);
        }
    }
    for (const auto i : chosen) {
        FillSmoothly(out, rims[i]);
    }
    out = WithoutLoosePoints(out);
    return ready;
}

Out BridgeOpenings(const Triangles& mesh, const Vec3& first, const Vec3& second) {
    auto ready = Ready(mesh);
    if (!ready) {
        return ready;
    }
    auto& out = ready.value;
    const auto rims = OpeningsOf(out);
    if (rims.size() < 2) {
        return Out::Failure("The mesh needs two openings for a bridge");
    }
    const auto nearest = [&](const Vec3& p, std::size_t without) {
        std::size_t best = rims.size();
        double least = std::numeric_limits<double>::max();
        for (std::size_t i = 0; i < rims.size(); ++i) {
            const double distance = i == without ? least : DistanceToRim(out, rims[i], p);
            if (distance < least) {
                least = distance;
                best = i;
            }
        }
        return best;
    };
    const auto one = nearest(first, rims.size());
    if (one == nearest(second, rims.size())) {
        return Out::Failure("Both points are at the same opening");
    }
    const auto& a = rims[one];
    // Seen from the bridge, the second rim runs the other way around.
    std::vector<Index> b = rims[nearest(second, one)];
    std::reverse(b.begin(), b.end());
    const auto at = [&](const std::vector<Index>& rim, std::size_t i) -> const Vec3& {
        return out.points[rim[i % rim.size()]];
    };
    // The turn of the second rim with the least distance between points that belong together.
    std::size_t turn = 0;
    double least = std::numeric_limits<double>::max();
    const std::size_t samples = std::min<std::size_t>(64, std::max(a.size(), b.size()));
    for (std::size_t offset = 0; offset < b.size(); ++offset) {
        double sum = 0.0;
        for (std::size_t i = 0; i < samples; ++i) {
            sum += Distance(at(a, i * a.size() / samples), at(b, offset + i * b.size() / samples));
        }
        if (sum < least) {
            least = sum;
            turn = offset;
        }
    }
    std::size_t i = 0, j = 0;
    while (i < a.size() || j < b.size()) {
        const Index pa = a[i % a.size()], pb = b[(turn + j) % b.size()];
        const Index nextA = a[(i + 1) % a.size()], nextB = b[(turn + j + 1) % b.size()];
        const bool stepA = j >= b.size() || (i < a.size() && Distance(out.points[nextA], out.points[pb]) <=
                                                                 Distance(out.points[pa], out.points[nextB]));
        // The triangles run against the rims.
        out.corners.push_back(stepA ? std::array<Index, 3>{nextA, pa, pb} : std::array<Index, 3>{pa, pb, nextB});
        (stepA ? i : j) += 1;
    }
    return ready;
}

} // namespace spark3d::meshedit
