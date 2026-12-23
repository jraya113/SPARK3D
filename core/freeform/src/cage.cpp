#include "spark3d/freeform/cage.hpp"

#include "subdivision.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <set>

namespace spark3d::freeform {

using kernel::Vec3;

namespace {

constexpr int kMostFaces = 2000; // Each one becomes four faces of the body.
constexpr int kMostDivisions = 32;

std::size_t At(int index) {
    return static_cast<std::size_t>(index);
}

/// Puts points at the same place only once.
class PointList {
public:
    explicit PointList(Cage& cage) : cage_(cage) {}

    int operator()(int i, int j, int k, const Vec3& at) {
        const auto [found, isNew] = index_.try_emplace({i, j, k}, static_cast<int>(cage_.points.size()));
        if (isNew) {
            cage_.points.push_back(at);
        }
        return found->second;
    }

private:
    Cage& cage_;
    std::map<std::array<int, 3>, int> index_;
};

/// Moves the points so that the surface, and not the cage, goes through where they are now.
void PullToSurface(Cage& cage) {
    const auto wanted = cage.points;
    for (int round = 0; round < 60; ++round) {
        const auto at = SurfaceAt(cage);
        for (std::size_t i = 0; i < wanted.size(); ++i) {
            cage.points[i] = Plus(cage.points[i], Minus(wanted[i], at[i]));
        }
    }
}

/// Stretches a cage so that its surface has this size, with its middle where it was.
void StretchTo(Cage& cage, const Vec3& size) {
    constexpr double kFar = std::numeric_limits<double>::max();
    Vec3 low{kFar, kFar, kFar};
    Vec3 high{-kFar, -kFar, -kFar};
    for (const auto& patch : PatchesOf(cage)) {
        for (const double u : {0.0, 0.25, 0.5, 0.75, 1.0}) {
            for (const double v : {0.0, 0.25, 0.5, 0.75, 1.0}) {
                const Vec3 p = PointOn(patch, u, v);
                low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
                high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
            }
        }
    }
    const auto stretch = [](double value, double from, double to, double wanted) {
        const double middle = 0.5 * (from + to);
        return middle + (value - middle) * wanted / (to - from);
    };
    for (auto& p : cage.points) {
        p = {stretch(p.x, low.x, high.x, size.x), stretch(p.y, low.y, high.y, size.y), stretch(p.z, low.z, high.z, size.z)};
    }
}

bool IsSize(double value) {
    return std::isfinite(value) && value > 1.0e-3 && value < 1.0e6;
}

bool AreDivisions(int count, int least) {
    return count >= least && count <= kMostDivisions;
}

kernel::Result<Cage> WrongSize() {
    return kernel::Result<Cage>::Failure("The sizes of a form must be more than 0");
}

kernel::Result<Cage> WrongDivisions() {
    return kernel::Result<Cage>::Failure("A form can have up to " + std::to_string(kMostDivisions) + " faces in each direction");
}

} // namespace

std::vector<CageEdge> EdgesOf(const Cage& cage) {
    std::set<CageEdge> edges;
    for (const auto& face : cage.faces) {
        for (std::size_t i = 0; i < face.size(); ++i) {
            edges.insert(EdgeOf(face[i], face[(i + 1) % face.size()]));
        }
    }
    return {edges.begin(), edges.end()};
}

std::vector<Vec3> SurfaceAt(const Cage& given) {
    const bool isPlain = std::all_of(given.faces.begin(), given.faces.end(), [](const auto& f) { return f.size() == 4; });
    const Cage finer = isPlain ? Cage{} : Subdivide(given).cage; // Its first points are the old ones.
    const Cage& cage = isPlain ? given : finer;
    std::vector<Vec3> at(cage.points.size());
    const auto patches = PatchesOf(cage);
    for (std::size_t f = 0; f < patches.size(); ++f) {
        for (std::size_t i = 0; i < 4; ++i) {
            at[At(cage.faces[f][i])] = patches[f].Corner(i);
        }
    }
    at.resize(given.points.size());
    return at;
}

void PullThrough(Cage& cage, const std::map<int, Vec3>& places) {
    constexpr int kMostRounds = 80;
    constexpr double kStep = 1.5; // More than 1 gets there in half as many rounds.
    std::vector<Vec3> best;
    double least = std::numeric_limits<double>::max();
    for (int round = 0; round < kMostRounds; ++round) {
        const auto at = SurfaceAt(cage);
        double most = 0.0;
        for (const auto& [p, place] : places) {
            most = std::max(most, LengthOf(Minus(place, at[At(p)])));
        }
        if (most < least) {
            least = most;
            best = cage.points;
        }
        if (most < 1.0e-7 || most > 10.0 * least) {
            break;
        }
        for (const auto& [p, place] : places) {
            cage.points[At(p)] = Plus(cage.points[At(p)], Minus(place, at[At(p)]), kStep);
        }
    }
    cage.points = std::move(best);
}

kernel::Result<Cage> CageThrough(std::vector<Vec3> points, std::vector<std::vector<int>> faces, std::vector<CageEdge> sharp) {
    std::sort(sharp.begin(), sharp.end());
    Cage cage{std::move(points), std::move(faces), std::move(sharp)};
    if (const auto problem = CheckCage(cage); !problem.empty()) {
        return kernel::Result<Cage>::Failure(problem);
    }
    std::map<int, Vec3> places;
    for (std::size_t i = 0; i < cage.points.size(); ++i) {
        places.emplace(static_cast<int>(i), cage.points[i]);
    }
    PullThrough(cage, places);
    return kernel::Result<Cage>::Success(std::move(cage));
}

std::vector<Vec3> PointsOnBody(const Cage& cage) { return SurfaceAt(Subdivide(cage).cage); }

std::string CheckCage(const Cage& cage) {
    const std::string damaged = "The net of the form is damaged";
    if (cage.faces.empty()) {
        return "Nothing would be left of the form";
    }
    if (cage.faces.size() > static_cast<std::size_t>(kMostFaces)) {
        return "The form would have more than " + std::to_string(kMostFaces) + " faces";
    }
    for (const auto& p : cage.points) {
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            return damaged;
        }
    }
    std::set<std::array<int, 2>> directed;
    std::vector<std::vector<std::array<int, 2>>> sides(cage.points.size()); // The neighbors in each face at a point
    for (const auto& face : cage.faces) {
        if (face.size() < 3 || std::set<int>(face.begin(), face.end()).size() != face.size()) {
            return damaged;
        }
        for (std::size_t i = 0; i < face.size(); ++i) {
            const int p = face[i];
            const int next = face[(i + 1) % face.size()];
            if (p < 0 || At(p) >= cage.points.size() || next < 0 || At(next) >= cage.points.size()) {
                return damaged;
            }
            if (!directed.insert({p, next}).second) {
                return "Three faces of the form would meet at one edge";
            }
            sides[At(p)].push_back({face[(i + face.size() - 1) % face.size()], next});
        }
    }
    // The faces at a point have to follow each other around it.
    for (const auto& around : sides) {
        if (around.empty()) {
            return damaged; // A point without a face
        }
        std::map<int, int> before; // From the next neighbor to the previous one
        std::set<int> previous;
        for (const auto& [from, to] : around) {
            before[to] = from;
            previous.insert(from);
        }
        int start = around.front()[1];
        for (const auto& [from, to] : around) {
            if (!previous.contains(to)) {
                start = to; // Begins at a border.
            }
        }
        std::size_t seen = 0;
        for (int at = start; before.contains(at) && seen < around.size(); at = before.at(at)) {
            ++seen;
            if (before.at(at) == start) {
                break;
            }
        }
        if (seen != around.size()) {
            return "Parts of the form would touch at a single point";
        }
    }
    const auto edges = EdgesOf(cage);
    if (!std::is_sorted(cage.creases.begin(), cage.creases.end()) ||
        !std::includes(edges.begin(), edges.end(), cage.creases.begin(), cage.creases.end())) {
        return damaged;
    }
    if (std::any_of(cage.frozen.begin(), cage.frozen.end(), [&](int p) { return p < 0 || At(p) >= cage.points.size(); }) ||
        !std::is_sorted(cage.frozen.begin(), cage.frozen.end())) {
        return damaged;
    }
    if (cage.symmetry) {
        const auto& [origin, normal, x] = *cage.symmetry;
        const double size = LengthOf(normal);
        if (!std::isfinite(LengthOf(origin)) || !(size > 1.0e-6 && size < 1.0e6)) {
            return damaged;
        }
    }
    return {};
}

bool IsClosed(const Cage& cage) {
    std::size_t sides = 0;
    for (const auto& face : cage.faces) {
        sides += face.size();
    }
    return sides == 2 * EdgesOf(cage).size();
}

kernel::Result<Cage> MakeBox(double dx, double dy, double dz, const Divisions& divisions) {
    if (!IsSize(dx) || !IsSize(dy) || !IsSize(dz)) {
        return WrongSize();
    }
    const std::array<int, 3> n{divisions.first, divisions.second, divisions.third};
    if (!AreDivisions(n[0], 1) || !AreDivisions(n[1], 1) || !AreDivisions(n[2], 1)) {
        return WrongDivisions();
    }
    Cage cage;
    PointList point(cage);
    const auto at = [&](const std::array<int, 3>& i) {
        return point(i[0], i[1], i[2], {dx * (static_cast<double>(i[0]) / n[0] - 0.5), dy * (static_cast<double>(i[1]) / n[1] - 0.5), dz * i[2] / n[2]});
    };
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const std::size_t u = (axis + 1) % 3;
        const std::size_t v = (axis + 2) % 3;
        for (const bool top : {false, true}) {
            for (int i = 0; i < n[u]; ++i) {
                for (int j = 0; j < n[v]; ++j) {
                    std::vector<int> face;
                    for (const auto& [a, b] : {std::array{0, 0}, std::array{1, 0}, std::array{1, 1}, std::array{0, 1}}) {
                        std::array<int, 3> index{};
                        index[axis] = top ? n[axis] : 0;
                        index[u] = i + a;
                        index[v] = j + b;
                        face.push_back(at(index));
                    }
                    if (!top) {
                        std::reverse(face.begin(), face.end());
                    }
                    cage.faces.push_back(std::move(face));
                }
            }
        }
    }
    StretchTo(cage, {dx, dy, dz});
    return kernel::Result<Cage>::Success(std::move(cage));
}

kernel::Result<Cage> MakeCylinder(double radius, double height, bool sharp, const Divisions& divisions) {
    if (!IsSize(radius) || !IsSize(height)) {
        return WrongSize();
    }
    const int around = divisions.first + divisions.first % 2; // The ends need an even number.
    const int levels = divisions.second;
    if (!AreDivisions(around, 4) || !AreDivisions(levels, 1)) {
        return WrongDivisions();
    }
    Cage cage;
    PointList point(cage);
    const auto at = [&](int i, int level) {
        const double angle = 2.0 * std::numbers::pi * i / around;
        return point(i % around, level, 0, {radius * std::cos(angle), radius * std::sin(angle), height * level / levels});
    };
    for (int level = 0; level < levels; ++level) {
        for (int i = 0; i < around; ++i) {
            cage.faces.push_back({at(i, level), at(i + 1, level), at(i + 1, level + 1), at(i, level + 1)});
        }
    }
    const int bottom = point(0, 0, 1, {0.0, 0.0, 0.0});
    const int top = point(0, levels, 1, {0.0, 0.0, height});
    for (int i = 0; i < around; i += 2) {
        cage.faces.push_back({top, at(i, levels), at(i + 1, levels), at(i + 2, levels)});
        cage.faces.push_back({bottom, at(i + 2, 0), at(i + 1, 0), at(i, 0)});
    }
    if (sharp) {
        for (int i = 0; i < around; ++i) {
            cage.creases.push_back(EdgeOf(at(i, 0), at(i + 1, 0)));
            cage.creases.push_back(EdgeOf(at(i, levels), at(i + 1, levels)));
        }
        std::sort(cage.creases.begin(), cage.creases.end());
        PullToSurface(cage);
    } else {
        StretchTo(cage, {2.0 * radius, 2.0 * radius, height});
    }
    return kernel::Result<Cage>::Success(std::move(cage));
}

kernel::Result<Cage> MakeSphere(double radius) {
    if (!IsSize(radius)) {
        return WrongSize();
    }
    auto cage = MakeBox(2.0, 2.0, 2.0, {2, 2, 2});
    for (auto& p : cage.value.points) {
        const Vec3 from = Plus(p, {0.0, 0.0, -1.0}); // The box stands on the plane.
        p = Times(radius / std::sqrt(Dot(from, from)), from);
    }
    PullToSurface(cage.value);
    return cage;
}

kernel::Result<Cage> MakeTorus(double majorRadius, double minorRadius, const Divisions& divisions) {
    if (!IsSize(majorRadius) || !IsSize(minorRadius)) {
        return WrongSize();
    }
    if (minorRadius >= majorRadius) {
        return kernel::Result<Cage>::Failure("The tube must be thinner than the ring");
    }
    const int around = divisions.first;
    const int tube = divisions.second;
    if (!AreDivisions(around, 3) || !AreDivisions(tube, 3)) {
        return WrongDivisions();
    }
    Cage cage;
    PointList point(cage);
    const auto at = [&](int i, int j) {
        const double a = 2.0 * std::numbers::pi * i / around;
        const double b = 2.0 * std::numbers::pi * j / tube;
        const double r = majorRadius + minorRadius * std::cos(b);
        return point(i % around, j % tube, 0, {r * std::cos(a), r * std::sin(a), minorRadius * std::sin(b)});
    };
    for (int i = 0; i < around; ++i) {
        for (int j = 0; j < tube; ++j) {
            cage.faces.push_back({at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)});
        }
    }
    PullToSurface(cage);
    return kernel::Result<Cage>::Success(std::move(cage));
}

kernel::Result<Cage> MakePlane(double dx, double dy, const Divisions& divisions) {
    if (!IsSize(dx) || !IsSize(dy)) {
        return WrongSize();
    }
    if (!AreDivisions(divisions.first, 1) || !AreDivisions(divisions.second, 1)) {
        return WrongDivisions();
    }
    Cage cage;
    PointList point(cage);
    const auto at = [&](int i, int j) {
        return point(i, j, 0, {dx * (static_cast<double>(i) / divisions.first - 0.5), dy * (static_cast<double>(j) / divisions.second - 0.5), 0.0});
    };
    for (int i = 0; i < divisions.first; ++i) {
        for (int j = 0; j < divisions.second; ++j) {
            cage.faces.push_back({at(i, j), at(i + 1, j), at(i + 1, j + 1), at(i, j + 1)});
        }
    }
    return kernel::Result<Cage>::Success(std::move(cage));
}

} // namespace spark3d::freeform
