// What stays the same in a cage: a side that mirrors the other, and parts that are frozen.
#include "cage_symmetry.hpp"

#include "cage_join.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>

namespace spark3d::freeform {

using kernel::Vec3;
using Out = kernel::Result<Cage>;

namespace {

std::size_t At(int index) {
    return static_cast<std::size_t>(index);
}

using Place = std::array<double, 3>;

Place PlaceOf(const Cage& cage, int point) {
    const Vec3& p = cage.points[At(point)];
    return {p.x, p.y, p.z};
}

bool IsAlike(const Cage& cage, const Mirror& mirror) {
    std::vector<int> across;
    for (int p = 0; p < static_cast<int>(cage.points.size()); ++p) {
        across.push_back(mirror.PointAcross(p));
        if (across.back() < 0) {
            return false;
        }
    }
    std::set<std::set<int>> faces;
    for (const auto& face : cage.faces) {
        faces.emplace(face.begin(), face.end());
    }
    const auto edges = std::set<CageEdge>(cage.creases.begin(), cage.creases.end());
    return std::all_of(cage.faces.begin(), cage.faces.end(),
                       [&](const auto& face) {
                           std::set<int> other;
                           for (const int p : face) {
                               other.insert(across[At(p)]);
                           }
                           return faces.contains(other);
                       }) &&
           std::all_of(edges.begin(), edges.end(), [&](const CageEdge& e) { return edges.contains(EdgeOf(across[At(e[0])], across[At(e[1])])); });
}

/// The side in front of the plane, and its mirror image behind it.
Out Doubled(Cage cage, const Mirror& mirror) {
    // A point close to the plane goes onto it, because a cut beside it would leave a narrow face there.
    constexpr double kClose = 0.35;
    std::set<int> close;
    for (const auto& [a, b] : EdgesOf(cage)) {
        const double from = mirror.HeightOf(cage.points[At(a)]);
        const double to = mirror.HeightOf(cage.points[At(b)]);
        if (from * to < 0.0 && std::min(std::abs(from), std::abs(to)) < kClose * std::abs(from - to)) {
            close.insert(std::abs(from) < std::abs(to) ? a : b);
        }
    }
    std::vector<int> side(cage.points.size());
    for (std::size_t p = 0; p < side.size(); ++p) {
        const double height = mirror.HeightOf(cage.points[p]);
        side[p] = std::abs(height) <= mirror.Reach() || close.contains(static_cast<int>(p)) ? 0 : height > 0.0 ? 1 : -1;
        if (side[p] == 0) {
            cage.points[p] = Times(0.5, Plus(cage.points[p], mirror(cage.points[p])));
        }
    }
    std::map<CageEdge, int> cut; // Edges through the plane get a point there.
    for (const auto& [a, b] : EdgesOf(cage)) {
        if (side[At(a)] * side[At(b)] < 0) {
            const double from = mirror.HeightOf(cage.points[At(a)]);
            const double to = mirror.HeightOf(cage.points[At(b)]);
            cut[{a, b}] = static_cast<int>(cage.points.size());
            cage.points.push_back(Plus(cage.points[At(a)], Minus(cage.points[At(b)], cage.points[At(a)]), from / (from - to)));
            side.push_back(0);
        }
    }
    std::vector<std::vector<int>> kept;
    for (const auto& old : cage.faces) {
        std::vector<int> face;
        int changes = 0;
        for (std::size_t i = 0; i < old.size(); ++i) {
            const int next = old[(i + 1) % old.size()];
            if (side[At(old[i])] >= 0) {
                face.push_back(old[i]);
            }
            if (const auto on = cut.find(EdgeOf(old[i], next)); on != cut.end()) {
                face.push_back(on->second);
            }
            changes += side[At(old[i])] <= 0 && side[At(next)] > 0 ? 1 : 0;
        }
        const bool inFront = std::any_of(face.begin(), face.end(), [&](int p) { return side[At(p)] > 0; });
        if (changes > 1) {
            return Out::Failure("The plane would cut a face of the form more than once");
        }
        if (inFront && face.size() > 2) {
            kept.push_back(std::move(face));
        }
    }
    if (kept.empty()) {
        return Out::Failure("The form lies on the other side of the plane");
    }
    std::vector<int> image(cage.points.size());
    const std::size_t count = cage.points.size();
    for (std::size_t p = 0; p < count; ++p) {
        image[p] = side[p] == 0 ? static_cast<int>(p) : static_cast<int>(cage.points.size());
        if (side[p] != 0) {
            cage.points.push_back(mirror(cage.points[p]));
        }
    }
    cage.faces = kept;
    for (const auto& face : kept) {
        std::vector<int> other;
        std::transform(face.rbegin(), face.rend(), std::back_inserter(other), [&](int p) { return image[At(p)]; });
        cage.faces.push_back(std::move(other));
    }
    std::vector<CageEdge> creases;
    for (const auto& [a, b] : cage.creases) {
        const auto on = cut.find({a, b});
        int from = a;
        int to = b;
        if (on != cut.end()) {
            (side[At(a)] < 0 ? from : to) = on->second;
        }
        if (side[At(from)] >= 0 && side[At(to)] >= 0) {
            creases.push_back(EdgeOf(from, to));
            creases.push_back(EdgeOf(image[At(from)], image[At(to)]));
        }
    }
    cage.creases = std::move(creases);
    if (std::any_of(cage.frozen.begin(), cage.frozen.end(), [&](int p) { return side[At(p)] < 0; })) {
        return Out::Failure("A part of the form on that side is frozen");
    }
    Tidy(cage);
    return Out::Success(std::move(cage));
}

std::set<int> Around(const Cage& cage, const CageSelection& selection) {
    const auto own = PointsOf(cage, selection);
    std::set<int> all = own;
    for (const auto& face : cage.faces) {
        if (std::any_of(face.begin(), face.end(), [&](int p) { return own.contains(p); })) {
            all.insert(face.begin(), face.end());
        }
    }
    return all;
}

} // namespace

Mirror::Mirror(const Cage& cage, const kernel::Plane3& plane) : cage_(cage), origin_(plane.origin), normal_(UnitOf(plane.normal)) {
    Vec3 low = cage.points.front();
    Vec3 high = low;
    for (const auto& p : cage.points) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    const Vec3 size = Minus(high, low);
    reach_ = 1.0e-5 * std::sqrt(Dot(size, size)) + 1.0e-7;
}

int Mirror::PointAcross(int point) const {
    const Vec3 wanted = (*this)(cage_.points[At(point)]);
    for (std::size_t i = 0; i < cage_.points.size(); ++i) {
        const Vec3 apart = Minus(cage_.points[i], wanted);
        if (Dot(apart, apart) < reach_ * reach_) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

std::optional<CageSelection> Mirror::Across(const CageSelection& selection) const {
    CageSelection out;
    for (const int f : selection.faces) {
        std::set<int> wanted;
        for (const int p : cage_.faces[At(f)]) {
            wanted.insert(PointAcross(p));
        }
        const auto found = std::find_if(cage_.faces.begin(), cage_.faces.end(),
                                        [&](const auto& face) { return std::set<int>(face.begin(), face.end()) == wanted; });
        if (found == cage_.faces.end()) {
            return std::nullopt;
        }
        out.faces.push_back(static_cast<int>(found - cage_.faces.begin()));
    }
    const auto edges = EdgesOf(cage_);
    for (const auto& edge : selection.edges) {
        const auto across = EdgeOf(PointAcross(edge[0]), PointAcross(edge[1]));
        if (!std::binary_search(edges.begin(), edges.end(), across)) {
            return std::nullopt;
        }
        out.edges.push_back(across);
    }
    return out;
}

Moves OnBothSides(Moves moves, const Mirror* mirror) {
    if (!mirror) {
        return moves;
    }
    std::map<int, std::vector<Vec3>> wanted;
    for (const auto& [p, place] : moves) {
        wanted[p].push_back(place);
        if (const int other = mirror->PointAcross(p); other >= 0) {
            wanted[other].push_back((*mirror)(place));
        }
    }
    for (const auto& [p, places] : wanted) {
        Vec3 sum{};
        for (const auto& place : places) {
            sum = Plus(sum, place);
        }
        moves[p] = Times(1.0 / static_cast<double>(places.size()), sum);
    }
    return moves;
}

Out SetSymmetry(const Cage& cage, const CageEdit& edit) {
    Out out = Out::Success(cage);
    if (!edit.mirror) {
        if (!cage.symmetry) {
            return Out::Failure("The form has no lasting symmetry");
        }
        out.value.symmetry.reset();
        return out;
    }
    auto plane = *edit.mirror;
    if (edit.keepOtherSide) {
        plane.normal = Times(-1.0, plane.normal);
    }
    const Mirror mirror(cage, plane);
    if (!IsAlike(cage, mirror)) {
        out = Doubled(cage, mirror);
        if (!out) {
            return out;
        }
        if (const auto problem = CheckCage(out.value); !problem.empty()) {
            return Out::Failure(problem);
        }
        Cage before = cage;
        before.symmetry.reset();
        if (const auto problem = CarryOver(before, out.value); !problem.empty()) {
            return Out::Failure(problem);
        }
    }
    out.value.symmetry = plane;
    return out;
}

std::vector<int> Frozen(const Cage& cage, const CageSelection& selection, const CageSelection& across) {
    std::set<int> points(cage.frozen.begin(), cage.frozen.end());
    points.merge(Around(cage, selection));
    points.merge(Around(cage, across));
    return {points.begin(), points.end()};
}

std::vector<int> Unfrozen(const Cage& cage, const CageSelection& selection, const CageSelection& across) {
    std::set<int> points(cage.frozen.begin(), cage.frozen.end());
    for (const auto* parts : {&selection, &across}) {
        for (const int p : PointsOf(cage, *parts)) {
            points.erase(p);
        }
    }
    return {points.begin(), points.end()};
}

std::string CarryOver(const Cage& before, Cage& after) {
    if (before.symmetry) {
        if (!IsAlike(after, Mirror(after, *before.symmetry))) {
            return "This would make the two sides of the form different. Turn its symmetry off first";
        }
        after.symmetry = before.symmetry;
    }
    after.frozen.clear();
    if (before.frozen.empty()) {
        return {};
    }
    // Points can have other numbers now, but frozen ones are where they were.
    std::set<Place> places;
    for (const int p : before.frozen) {
        places.insert(PlaceOf(before, p));
    }
    const auto partsOf = [&](const Cage& cage) {
        std::set<std::set<Place>> parts; // Frozen faces and sharp edges
        const auto add = [&](const auto& points) {
            std::set<Place> part;
            for (const int p : points) {
                part.insert(PlaceOf(cage, p));
            }
            if (std::includes(places.begin(), places.end(), part.begin(), part.end())) {
                parts.insert(std::move(part));
            }
        };
        std::for_each(cage.faces.begin(), cage.faces.end(), add);
        std::for_each(cage.creases.begin(), cage.creases.end(), add);
        return parts;
    };
    for (int p = 0; p < static_cast<int>(after.points.size()); ++p) {
        if (places.contains(PlaceOf(after, p))) {
            after.frozen.push_back(p);
        }
    }
    if (partsOf(before) != partsOf(after)) {
        return "A part of the form that this would change is frozen";
    }
    return {};
}

Cage RefineAll(const Cage& cage) {
    auto finer = Subdivide(cage);
    std::vector<bool> isFrozen(cage.faces.size());
    for (std::size_t f = 0; f < isFrozen.size(); ++f) {
        isFrozen[f] = std::all_of(cage.faces[f].begin(), cage.faces[f].end(),
                                  [&](int p) { return std::binary_search(cage.frozen.begin(), cage.frozen.end(), p); });
    }
    std::set<int> frozen;
    for (std::size_t f = 0; f < finer.cage.faces.size(); ++f) {
        if (isFrozen[At(finer.faceOf[f])]) {
            frozen.insert(finer.cage.faces[f].begin(), finer.cage.faces[f].end());
        }
    }
    finer.cage.frozen.assign(frozen.begin(), frozen.end());
    finer.cage.symmetry = cage.symmetry;
    return std::move(finer.cage);
}

} // namespace spark3d::freeform
