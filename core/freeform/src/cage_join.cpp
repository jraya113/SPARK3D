// Bridges between openings of a cage, filled holes, and points that become one.
#include "cage_join.hpp"

#include "subdivision.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace spark3d::freeform {

using kernel::Vec3;
using Out = kernel::Result<Cage>;

namespace {

constexpr int kMostSegments = 20;

std::size_t At(int index) {
    return static_cast<std::size_t>(index);
}

double LengthOf(const Vec3& v) {
    return std::sqrt(Dot(v, v));
}

Vec3 UnitOf(const Vec3& v) {
    const double length = LengthOf(v);
    return length > 1.0e-9 ? Times(1.0 / length, v) : Vec3{};
}

/// A run of edges that new faces can grow from. It runs the way that the new faces go around.
struct Rim {
    std::vector<int> points; // A closed one does not repeat its first point.
    bool closed = false;
    Vec3 middle{};
    Vec3 outward{}; // Where new faces leave to, of length 1

    [[nodiscard]] std::size_t EdgeCount() const { return closed ? points.size() : points.size() - 1; }
    [[nodiscard]] std::set<CageEdge> Edges() const {
        std::set<CageEdge> edges;
        for (std::size_t i = 0; i < EdgeCount(); ++i) {
            edges.insert(EdgeOf(points[i], points[(i + 1) % points.size()]));
        }
        return edges;
    }
};

using Rims = kernel::Result<std::vector<Rim>>;

/// Puts single edges, each from its first point to its second, together to rims.
Rims RimsOf(const Cage& cage, const Net& net, const std::vector<std::array<int, 2>>& sides) {
    std::map<int, int> next;
    std::set<int> ends;
    for (const auto& [a, b] : sides) {
        if (!next.emplace(a, b).second || !ends.insert(b).second) {
            return Rims::Failure("The selected faces must not touch at a single point only");
        }
    }
    std::vector<Rim> rims;
    const auto follow = [&](int start) {
        Rim rim;
        rim.points.push_back(start);
        for (auto at = next.find(start); at != next.end(); at = next.find(rim.points.back())) {
            const int to = at->second;
            next.erase(at);
            if (to == start) {
                rim.closed = true;
                break;
            }
            rim.points.push_back(to);
        }
        rims.push_back(std::move(rim));
    };
    for (const auto& [a, b] : sides) {
        if (!ends.contains(a)) {
            follow(a);
        }
    }
    while (!next.empty()) {
        follow(next.begin()->first);
    }
    for (auto& rim : rims) {
        for (const int p : rim.points) {
            rim.middle = Plus(rim.middle, cage.points[At(p)], 1.0 / static_cast<double>(rim.points.size()));
        }
        Vec3 sum{};
        for (std::size_t i = 0; i < rim.EdgeCount(); ++i) {
            const int a = rim.points[i];
            const int b = rim.points[(i + 1) % rim.points.size()];
            const Vec3 from = Minus(cage.points[At(a)], rim.middle);
            const Vec3 to = Minus(cage.points[At(b)], rim.middle);
            if (rim.closed) {
                sum = Plus(sum, Cross(from, to));
                continue;
            }
            // Away from the face at the edge, and along its surface
            for (const int f : net.EdgeBetween(a, b).faces) {
                const auto& face = cage.faces[At(f)];
                Vec3 normal{};
                for (std::size_t k = 0; k < face.size(); ++k) {
                    normal = Plus(normal, Cross(Minus(cage.points[At(face[k])], rim.middle),
                                                Minus(cage.points[At(face[(k + 1) % face.size()])], rim.middle)));
                }
                sum = Plus(sum, Cross(UnitOf(normal), Minus(from, to)));
            }
        }
        rim.outward = UnitOf(sum);
    }
    return Rims::Success(std::move(rims));
}

/// The rims of a selection: the outlines of its faces, or the open edges that are selected. With
/// `whole`, an open edge stands for the entire opening that it lies on.
Rims RimsOf(const Cage& cage, const Net& net, const CageSelection& selection, bool whole) {
    std::vector<std::array<int, 2>> sides;
    if (!selection.faces.empty()) {
        if (!selection.edges.empty()) {
            return Rims::Failure("Select either faces or open edges of the form");
        }
        const std::set<int> faces(selection.faces.begin(), selection.faces.end());
        for (const int f : faces) {
            const auto& face = cage.faces[At(f)];
            for (std::size_t i = 0; i < face.size(); ++i) {
                const int a = face[i];
                const int b = face[(i + 1) % face.size()];
                const auto& two = net.EdgeBetween(a, b).faces;
                if (two.size() == 2 && !faces.contains(two[0] == f ? two[1] : two[0])) {
                    sides.push_back({a, b});
                } else if (two.size() == 1) {
                    return Rims::Failure("Select faces that do not lie at an open edge, or select the open edges");
                }
            }
        }
        return RimsOf(cage, net, sides);
    }
    std::map<int, int> open; // Every open edge, as a new face would go along it
    for (const auto& face : cage.faces) {
        for (std::size_t i = 0; i < face.size(); ++i) {
            const int a = face[i];
            const int b = face[(i + 1) % face.size()];
            if (net.EdgeBetween(a, b).faces.size() == 1) {
                open[b] = a;
            }
        }
    }
    std::set<std::array<int, 2>> wanted;
    for (const auto& [a, b] : selection.edges) {
        if (net.EdgeBetween(a, b).faces.size() != 1) {
            return Rims::Failure("Select open edges of the form, where a face is missing");
        }
        int from = open.contains(a) && open.at(a) == b ? a : b;
        while (wanted.insert({from, open.at(from)}).second && whole) {
            from = open.at(from);
        }
    }
    sides.assign(wanted.begin(), wanted.end());
    return RimsOf(cage, net, sides);
}

/// Turns the direction `from` into the direction `to`. Opposite ones turn in the plane of `along`.
Vec3 TurnedFromTo(const Vec3& v, const Vec3& from, const Vec3& to, const Vec3& along) {
    Vec3 axis = Cross(from, to);
    const double cosine = Dot(from, to);
    double sine = LengthOf(axis);
    if (sine < 1.0e-6) {
        if (cosine >= 0.0) {
            return v;
        }
        axis = Cross(to, along);
        if (LengthOf(axis) < 1.0e-6 * (1.0 + LengthOf(along))) {
            axis = Cross(to, std::abs(to.x) < 0.8 ? Vec3{1, 0, 0} : Vec3{0, 1, 0});
        }
        sine = 0.0;
    }
    axis = UnitOf(axis);
    return Plus(Plus(Times(cosine, v), Cross(axis, v), sine), axis, (1.0 - cosine) * Dot(axis, v));
}

/// The points of `b` that belong to the points of `a`, in their order. A closed rim starts where
/// the bridge is twisted least.
kernel::Result<std::vector<int>> PartnersOf(const Cage& cage, const Rim& a, const Rim& b) {
    using Partners = kernel::Result<std::vector<int>>;
    if (a.closed != b.closed) {
        return Partners::Failure("One side goes all the way around and the other does not");
    }
    if (a.EdgeCount() != b.EdgeCount()) {
        return Partners::Failure("Both sides need the same number of edges, but they have " + std::to_string(a.EdgeCount()) + " and " +
                                 std::to_string(b.EdgeCount()) + ". Add edge loops to the one with fewer");
    }
    std::vector<int> partners(b.points.rbegin(), b.points.rend());
    if (!a.closed) {
        return Partners::Success(std::move(partners));
    }
    const Vec3 along = Minus(b.middle, a.middle);
    std::vector<Vec3> turned;
    for (const int p : partners) {
        turned.push_back(TurnedFromTo(Minus(cage.points[At(p)], b.middle), Times(-1.0, b.outward), a.outward, along));
    }
    std::size_t best = 0;
    double least = std::numeric_limits<double>::max();
    const std::size_t n = partners.size();
    for (std::size_t shift = 0; shift < n; ++shift) {
        double sum = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            const Vec3 apart = Minus(Minus(cage.points[At(a.points[i])], a.middle), turned[(i + shift) % n]);
            sum += Dot(apart, apart);
        }
        if (sum < least * (1.0 - 1.0e-9)) {
            least = sum;
            best = shift;
        }
    }
    std::rotate(partners.begin(), partners.begin() + static_cast<std::ptrdiff_t>(best), partners.end());
    return Partners::Success(std::move(partners));
}

using RimPairs = std::vector<std::pair<Rim, Rim>>;

/// Which rims to join. A mirror joins the pair on the other side too, or the only selected rim with
/// the one across from it.
kernel::Result<RimPairs> PairsOf(const Cage& cage, const CageEdit& edit, const CageSelection& across) {
    using Pairs = kernel::Result<RimPairs>;
    const Net net(cage);
    auto here = RimsOf(cage, net, edit.selection, edit.wholeOpenings);
    if (!here) {
        return Pairs::Failure(here.error);
    }
    std::vector<Rim> there;
    if (!across.IsEmpty()) {
        auto found = RimsOf(cage, net, across, edit.wholeOpenings);
        if (!found) {
            return Pairs::Failure(found.error);
        }
        there = std::move(found.value);
    }
    const auto edgesOf = [](const std::vector<Rim>& rims) {
        std::set<CageEdge> edges;
        for (const auto& rim : rims) {
            edges.merge(rim.Edges());
        }
        return edges;
    };
    const bool same = there.empty() || edgesOf(here.value) == edgesOf(there);
    if (here.value.size() == 1 && there.size() == 1 && !same) {
        return Pairs::Success({{here.value[0], there[0]}});
    }
    if (here.value.size() != 2) {
        return Pairs::Failure(here.value.size() < 2 ? "Select two sides that lie apart: faces, or open edges"
                                                    : "Select only two sides, which are now " + std::to_string(here.value.size()));
    }
    RimPairs pairs{{here.value[0], here.value[1]}};
    if (!same) {
        if (there.size() != 2) {
            return Pairs::Failure("The form has nothing that matches on the other side of the plane");
        }
        pairs.emplace_back(there[0], there[1]);
    }
    return Pairs::Success(std::move(pairs));
}

void RemoveFaces(Cage& cage, const CageSelection& selection, const CageSelection& across) {
    std::set<int> faces(selection.faces.begin(), selection.faces.end());
    faces.insert(across.faces.begin(), across.faces.end());
    for (auto f = faces.rbegin(); f != faces.rend(); ++f) {
        cage.faces.erase(cage.faces.begin() + *f);
    }
}

/// A net of four-sided faces over a hole with an even number of edges, at least six.
void FillWithNet(Cage& cage, const std::vector<int>& rim) {
    const std::size_t n = rim.size();
    const std::size_t wide = n / 4;
    const std::size_t high = n / 2 - wide;
    const auto place = [&](std::size_t i) { return cage.points[At(rim[i % n])]; };
    // The corners of the net go to where the hole turns most.
    std::size_t start = 0;
    double most = -1.0;
    for (std::size_t s = 0; s < n; ++s) {
        double turn = 0.0;
        for (const std::size_t corner : {s, s + wide, s + wide + high, s + 2 * wide + high}) {
            const Vec3 in = UnitOf(Minus(place(corner), place(corner + n - 1)));
            const Vec3 out = UnitOf(Minus(place(corner + 1), place(corner)));
            turn += 1.0 - Dot(in, out);
        }
        if (turn > most + 1.0e-9) {
            most = turn;
            start = s;
        }
    }
    const auto low = [&](std::size_t i) { return rim[(start + i) % n]; };
    const auto right = [&](std::size_t j) { return rim[(start + wide + j) % n]; };
    const auto top = [&](std::size_t i) { return rim[(start + 2 * wide + high - i) % n]; };
    const auto left = [&](std::size_t j) { return rim[(start + 2 * n - j) % n]; };
    std::vector<std::vector<int>> net(wide + 1, std::vector<int>(high + 1));
    for (std::size_t i = 0; i <= wide; ++i) {
        for (std::size_t j = 0; j <= high; ++j) {
            if (j == 0 || j == high) {
                net[i][j] = j == 0 ? low(i) : top(i);
            } else if (i == 0 || i == wide) {
                net[i][j] = i == 0 ? left(j) : right(j);
            } else { // Coons: between the four sides, without counting the corners twice
                const double u = static_cast<double>(i) / static_cast<double>(wide);
                const double v = static_cast<double>(j) / static_cast<double>(high);
                Vec3 at{};
                for (const auto& [point, weight] : {std::pair{low(i), 1.0 - v}, {top(i), v}, {left(j), 1.0 - u}, {right(j), u},
                                                    {low(0), (u - 1.0) * (1.0 - v)}, {low(wide), -u * (1.0 - v)},
                                                    {top(0), (u - 1.0) * v}, {top(wide), -u * v}}) {
                    at = Plus(at, cage.points[At(point)], weight);
                }
                net[i][j] = static_cast<int>(cage.points.size());
                cage.points.push_back(at);
            }
        }
    }
    for (std::size_t i = 0; i < wide; ++i) {
        for (std::size_t j = 0; j < high; ++j) {
            cage.faces.push_back({net[i][j], net[i + 1][j], net[i + 1][j + 1], net[i][j + 1]});
        }
    }
}

/// Makes points into one. Each group ends in the middle of its points.
class Merger {
public:
    explicit Merger(const Cage& cage) : group_(cage.points.size()) { std::iota(group_.begin(), group_.end(), 0); }

    void Join(int a, int b) { group_[At(GroupOf(a))] = GroupOf(b); }

    /// `kept` are the points that alone say where their group ends, if it has any of them.
    [[nodiscard]] Out Apply(Cage cage, const std::set<int>& kept) {
        std::map<int, std::vector<int>> members;
        for (std::size_t p = 0; p < group_.size(); ++p) {
            members[GroupOf(static_cast<int>(p))].push_back(static_cast<int>(p));
        }
        for (const auto& [first, points] : members) {
            std::vector<int> counted;
            std::copy_if(points.begin(), points.end(), std::back_inserter(counted), [&](int p) { return kept.contains(p); });
            const auto& from = counted.empty() ? points : counted;
            if (points.size() > 1) {
                Vec3 middle{};
                for (const int p : from) {
                    middle = Plus(middle, cage.points[At(p)], 1.0 / static_cast<double>(from.size()));
                }
                cage.points[At(first)] = middle;
            }
        }
        std::vector<std::vector<int>> faces;
        for (const auto& old : cage.faces) {
            std::vector<int> face;
            for (const int p : old) {
                if (const int now = GroupOf(p); face.empty() || face.back() != now) {
                    face.push_back(now);
                }
            }
            while (face.size() > 1 && face.front() == face.back()) {
                face.pop_back();
            }
            if (std::set<int>(face.begin(), face.end()).size() != face.size()) {
                return Out::Failure("A face of the form would touch itself");
            }
            if (face.size() > 2) {
                faces.push_back(std::move(face));
            }
        }
        cage.faces = std::move(faces);
        std::vector<CageEdge> creases;
        for (const auto& [a, b] : cage.creases) {
            if (GroupOf(a) != GroupOf(b)) {
                creases.push_back(EdgeOf(GroupOf(a), GroupOf(b)));
            }
        }
        cage.creases = std::move(creases);
        Tidy(cage);
        return Out::Success(std::move(cage));
    }

private:
    int GroupOf(int point) {
        while (group_[At(point)] != point) {
            group_[At(point)] = group_[At(group_[At(point)])];
            point = group_[At(point)];
        }
        return point;
    }

    std::vector<int> group_;
};

} // namespace

Out Bridge(const Cage& cage, const CageEdit& edit, const CageSelection& across) {
    if (edit.segments < 1 || edit.segments > kMostSegments) {
        return Out::Failure("A bridge has 1 to " + std::to_string(kMostSegments) + " rows of faces");
    }
    if (!(edit.arch >= 0.0 && edit.arch <= 10.0)) {
        return Out::Failure("The arch of a bridge goes from 0 to 10");
    }
    const auto pairs = PairsOf(cage, edit, across);
    if (!pairs) {
        return Out::Failure(pairs.error);
    }
    Cage changed = cage;
    for (const auto& [a, b] : pairs.value) {
        const auto partners = PartnersOf(cage, a, b);
        if (!partners) {
            return Out::Failure(partners.error);
        }
        // Every row leaves its side straight and bends over to the other one.
        std::vector<std::vector<int>> rows{a.points};
        for (int s = 1; s < edit.segments; ++s) {
            const double t = static_cast<double>(s) / edit.segments;
            std::vector<int> row;
            for (std::size_t i = 0; i < a.points.size(); ++i) {
                const Vec3 from = cage.points[At(a.points[i])];
                const Vec3 to = cage.points[At(partners.value[i])];
                const double pull = edit.arch * LengthOf(Minus(to, from));
                Vec3 at = Plus(from, Minus(to, from), t * t * (3.0 - 2.0 * t));
                at = Plus(at, a.outward, pull * t * (1.0 - t) * (1.0 - t));
                at = Plus(at, b.outward, pull * t * t * (1.0 - t));
                row.push_back(static_cast<int>(changed.points.size()));
                changed.points.push_back(at);
            }
            rows.push_back(std::move(row));
        }
        rows.push_back(partners.value);
        for (std::size_t s = 0; s + 1 < rows.size(); ++s) {
            for (std::size_t i = 0; i < a.EdgeCount(); ++i) {
                const std::size_t j = (i + 1) % a.points.size();
                std::vector<int> face{rows[s][i], rows[s][j], rows[s + 1][j], rows[s + 1][i]};
                face.erase(std::unique(face.begin(), face.end()), face.end()); // Both sides can start at one point.
                if (face.front() == face.back()) {
                    face.pop_back();
                }
                changed.faces.push_back(std::move(face));
            }
        }
    }
    RemoveFaces(changed, edit.selection, across);
    Tidy(changed);
    return Out::Success(std::move(changed));
}

Out Fill(const Cage& cage, const CageEdit& edit, const CageSelection& across) {
    if (!edit.selection.faces.empty()) {
        return Out::Failure("Select an open edge of each hole to fill");
    }
    CageSelection all = edit.selection;
    all.edges.insert(all.edges.end(), across.edges.begin(), across.edges.end());
    const auto rims = RimsOf(cage, Net(cage), all, true);
    if (!rims) {
        return Out::Failure(rims.error);
    }
    Cage changed = cage;
    for (const auto& rim : rims.value) {
        if (rim.points.size() >= 6 && rim.points.size() % 2 == 0) {
            FillWithNet(changed, rim.points);
        } else {
            changed.faces.push_back(rim.points);
        }
    }
    return Out::Success(std::move(changed));
}

Out Weld(const Cage& cage, const CageEdit& edit, const CageSelection& across) {
    if (!edit.selection.faces.empty()) {
        return Out::Failure("Select open edges of the form to weld");
    }
    const auto pairs = PairsOf(cage, edit, across);
    if (!pairs) {
        return Out::Failure(pairs.error);
    }
    Merger merger(cage);
    for (const auto& [a, b] : pairs.value) {
        const auto partners = PartnersOf(cage, a, b);
        if (!partners) {
            return Out::Failure(partners.error);
        }
        for (std::size_t i = 0; i < a.points.size(); ++i) {
            merger.Join(a.points[i], partners.value[i]);
        }
    }
    return merger.Apply(cage, {});
}

Out Collapse(const Cage& cage, const CageEdit& edit, const CageSelection& across) {
    Merger merger(cage);
    for (const auto* selection : {&edit.selection, &across}) {
        for (const auto& [a, b] : selection->edges) {
            merger.Join(a, b);
        }
        for (const int f : selection->faces) {
            for (const int p : cage.faces[At(f)]) {
                merger.Join(p, cage.faces[At(f)].front());
            }
        }
    }
    std::set<int> border; // The outline of an open form keeps its place.
    const Net net(cage);
    for (const auto& edge : net.Edges()) {
        if (edge.faces.size() == 1) {
            border.insert(edge.points.begin(), edge.points.end());
        }
    }
    return merger.Apply(cage, border);
}

} // namespace spark3d::freeform
