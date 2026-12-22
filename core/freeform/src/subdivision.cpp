#include "subdivision.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::freeform {

using kernel::Vec3;

namespace {

std::size_t At(int index) {
    return static_cast<std::size_t>(index);
}

/// The points before and after one in a face.
std::array<int, 2> Neighbors(const std::vector<int>& face, int point) {
    const auto n = face.size();
    const auto i = static_cast<std::size_t>(std::find(face.begin(), face.end(), point) - face.begin());
    return {face[(i + n - 1) % n], face[(i + 1) % n]};
}

/// The points of a Bézier curve of degree 3 as one of degree 5.
std::array<Vec3, 6> Raised(const std::array<Vec3, 4>& c) {
    std::array<Vec3, 6> out{};
    constexpr std::array<std::array<double, 4>, 6> kWeights{{{10, 0, 0, 0}, {4, 6, 0, 0}, {1, 6, 3, 0}, {0, 3, 6, 1}, {0, 0, 6, 4}, {0, 0, 0, 10}}};
    for (std::size_t i = 0; i < out.size(); ++i) {
        for (std::size_t j = 0; j < c.size(); ++j) {
            out[i] = Plus(out[i], c[j], 0.1 * kWeights[i][j]);
        }
    }
    return out;
}

/// The points of a Bézier curve of degree 3 as one of degree 4.
std::array<Vec3, 5> Border(const Vec3& a, const Vec3& b, const Vec3& c, const Vec3& d) {
    return {a, Plus(Times(0.25, a), b, 0.75), Times(0.5, Plus(b, c)), Plus(Times(0.75, c), d, 0.25), d};
}

void Raise(Patch& patch) {
    if (patch.degree == 5) {
        return;
    }
    auto& p = patch.p;
    for (std::size_t i = 0; i < 4; ++i) {
        p[i] = Raised({p[i][0], p[i][1], p[i][2], p[i][3]});
    }
    for (std::size_t j = 0; j < 6; ++j) {
        const auto column = Raised({p[0][j], p[1][j], p[2][j], p[3][j]});
        for (std::size_t i = 0; i < 6; ++i) {
            p[i][j] = column[i];
        }
    }
    patch.degree = 5;
}

/// Makes neighbors run into each other smoothly at all edges that begin at a point where not four
/// faces meet. Along such an edge C(u), the slopes A and B of both patches across it have to add up
/// to c(u) C'(u), with one function c for the whole edge. At the point itself they already do.
void RemoveKinks(const Cage& cage, const Net& net, std::vector<Patch>& patches) {
    const auto isOdd = [&](int p) { return KindOf(net, p) == PointKind::Smooth && net.FacesAt(p).size() != 4; };
    /// A point of a patch, counted along the edge from `from` to `to`, and inwards from it.
    const auto pointOf = [&](int f, int from, int to, std::size_t along, std::size_t in) -> Vec3& {
        const auto& face = cage.faces[At(f)];
        const auto start = static_cast<std::size_t>(std::find(face.begin(), face.end(), from) - face.begin());
        const bool ahead = face[(start + 1) % 4] == to;
        const std::size_t k = ahead ? along : 5 - along;
        auto& p = patches[At(f)].p;
        switch (ahead ? start : (start + 3) % 4) {
        case 0: return p[k][in];
        case 1: return p[5 - in][k];
        case 2: return p[5 - k][5 - in];
        default: return p[in][5 - k];
        }
    };
    /// The border of a patch between two points, in the direction of its face.
    const auto sideOf = [&](int f, int from, int to) -> std::array<Vec3, 5>& {
        const auto& face = cage.faces[At(f)];
        const auto start = static_cast<std::size_t>(std::find(face.begin(), face.end(), from) - face.begin());
        return patches[At(f)].sides[face[(start + 1) % 4] == to ? start : (start + 3) % 4];
    };
    /// What A + B has to be, as 5 times the points of a curve of degree 5.
    const auto wanted = [&](int f, int from, int to) {
        const bool ahead = Neighbors(cage.faces[At(f)], from)[1] == to;
        auto c = sideOf(f, from, to);
        if (!ahead) {
            std::reverse(c.begin(), c.end());
        }
        const auto bend = [&](int p) { return isOdd(p) ? 2.0 * std::cos(2.0 * std::numbers::pi / static_cast<double>(net.FacesAt(p).size())) : 0.0; };
        const double c0 = bend(from);
        const double c1 = bend(to);
        std::array<Vec3, 4> slope{};
        for (std::size_t i = 0; i < 4; ++i) {
            slope[i] = Times(4.0, Minus(c[i + 1], c[i]));
        }
        // c(u) = c0 (1-u)^2 + c1 u^2, so that each end only matters for its own point.
        const std::array<Vec3, 6> out{Times(c0, slope[0]),
                                      Times(0.6 * c0, slope[1]),
                                      Plus(Times(0.3 * c0, slope[2]), slope[0], 0.1 * c1),
                                      Plus(Times(0.1 * c0, slope[3]), slope[1], 0.3 * c1),
                                      Times(0.6 * c1, slope[2]),
                                      Times(c1, slope[3])};
        return out;
    };
    /// What is missing in the sum of the points beside an edge.
    const auto missing = [&](int f, int g, int from, int to, std::size_t k) {
        const Vec3 sum = Plus(pointOf(f, from, to, k, 1), pointOf(g, from, to, k, 1));
        return Minus(Plus(Times(0.2, wanted(f, from, to)[k]), pointOf(f, from, to, k, 0), 2.0), sum);
    };

    const int count = static_cast<int>(cage.points.size());
    for (int p = 0; p < count; ++p) {
        if (isOdd(p)) {
            for (const int f : net.FacesAt(p)) {
                Raise(patches[At(f)]);
            }
        }
    }
    for (int p = 0; p < count; ++p) {
        if (!isOdd(p)) {
            continue;
        }
        // Each patch has one point beside this one that both of its edges use, so all of them have
        // to be found together: x[i-1] + x[i] = r[i] around the point.
        std::vector<int> faces;
        std::vector<int> ends; // Of the edge before each face
        int current = net.FacesAt(p).front();
        int end = Neighbors(cage.faces[At(current)], p)[1];
        const std::size_t n = net.FacesAt(p).size();
        for (std::size_t i = 0; i < n; ++i) {
            faces.push_back(current);
            ends.push_back(end);
            end = Neighbors(cage.faces[At(current)], p)[0];
            const auto& two = net.EdgeBetween(p, end).faces;
            current = two[0] == current ? two[1] : two[0];
        }
        std::vector<Vec3> r;
        for (std::size_t i = 0; i < n; ++i) {
            r.push_back(missing(faces[(i + n - 1) % n], faces[i], p, ends[i], 1));
        }
        const auto sign = [](std::size_t i) { return i % 2 == 0 ? 1.0 : -1.0; };
        if (n % 2 == 0) {
            // Around an even number of faces this only works when the r[i] with alternating signs add up
            // to nothing. The edges can bend a little more or less at this point to make it so.
            Vec3 part{};
            for (std::size_t i = 0; i < n; ++i) {
                part = Plus(part, r[i], sign(i) / static_cast<double>(n));
            }
            const double c0 = 2.0 * std::cos(2.0 * std::numbers::pi / static_cast<double>(n));
            for (std::size_t i = 0; i < n; ++i) {
                r[i] = Plus(r[i], part, -sign(i));
                const Vec3 bend = Times(-sign(i) / (0.48 * c0), part);
                for (const int f : {faces[(i + n - 1) % n], faces[i]}) {
                    auto& middle = sideOf(f, p, ends[i])[2];
                    middle = Plus(middle, bend);
                    for (const std::size_t k : {std::size_t{2}, std::size_t{3}}) {
                        auto& border = pointOf(f, p, ends[i], k, 0);
                        border = Plus(border, bend, 0.6);
                    }
                }
            }
        }
        std::vector<Vec3> x(n);
        for (std::size_t i = 1; i < n; ++i) {
            x[i] = Minus(r[i], x[i - 1]);
        }
        Vec3 shift{};
        if (n % 2 == 1) {
            shift = Times(0.5, Minus(r[0], x[n - 1]));
        } else {
            for (std::size_t i = 0; i < n; ++i) {
                shift = Plus(shift, x[i], -sign(i) / static_cast<double>(n));
            }
        }
        for (std::size_t i = 0; i < n; ++i) {
            auto& inside = pointOf(faces[i], p, ends[i], 1, 1);
            inside = Plus(inside, Plus(x[i], shift, sign(i)));
        }
    }
    for (const auto& edge : net.Edges()) {
        const auto [from, to] = edge.points;
        if (edge.sharp || (!isOdd(from) && !isOdd(to))) {
            continue;
        }
        for (const std::size_t k : {std::size_t{2}, std::size_t{3}}) {
            const Vec3 half = Times(0.5, missing(edge.faces[0], edge.faces[1], from, to, k));
            for (const int f : edge.faces) {
                auto& inside = pointOf(f, from, to, k, 1);
                inside = Plus(inside, half);
            }
        }
    }
}

/// The ends of the two sharp edges at a point of the kind Crease.
std::array<int, 2> SharpNeighbors(const Net& net, int point) {
    std::array<int, 2> ends{point, point};
    std::size_t found = 0;
    for (const int e : net.EdgesAt(point)) {
        const auto& edge = net.Edges()[At(e)];
        if (edge.sharp && found < ends.size()) {
            ends[found++] = edge.points[0] == point ? edge.points[1] : edge.points[0];
        }
    }
    return ends;
}

} // namespace

Net::Net(const Cage& cage) : facesAt_(cage.points.size()), edgesAt_(cage.points.size()) {
    std::map<CageEdge, std::vector<int>> faces;
    for (std::size_t f = 0; f < cage.faces.size(); ++f) {
        const auto& face = cage.faces[f];
        for (std::size_t i = 0; i < face.size(); ++i) {
            faces[EdgeOf(face[i], face[(i + 1) % face.size()])].push_back(static_cast<int>(f));
            facesAt_[At(face[i])].push_back(static_cast<int>(f));
        }
    }
    for (auto& [points, touching] : faces) {
        const int index = static_cast<int>(edges_.size());
        index_[points] = index;
        const bool sharp = touching.size() < 2 || std::binary_search(cage.creases.begin(), cage.creases.end(), points);
        edges_.push_back({points, std::move(touching), sharp});
        for (const int point : points) {
            edgesAt_[At(point)].push_back(index);
        }
    }
}

int Net::SharpCount(int point) const {
    const auto& at = EdgesAt(point);
    return static_cast<int>(std::count_if(at.begin(), at.end(), [&](int e) { return edges_[At(e)].sharp; }));
}

PointKind KindOf(const Net& net, int point) {
    const int sharp = net.SharpCount(point);
    if (sharp > 2 || net.FacesAt(point).size() == 1) {
        return PointKind::Corner;
    }
    return sharp == 2 ? PointKind::Crease : PointKind::Smooth;
}

Subdivided Subdivide(const Cage& cage) {
    const Net net(cage);
    Subdivided out;
    const int pointCount = static_cast<int>(cage.points.size());
    const int faceCount = static_cast<int>(cage.faces.size());

    std::vector<Vec3> centers;
    for (const auto& face : cage.faces) {
        Vec3 sum{};
        for (const int p : face) {
            sum = Plus(sum, cage.points[At(p)]);
        }
        centers.push_back(Times(1.0 / static_cast<double>(face.size()), sum));
    }

    // The old points come first, then one for each face, then one for each edge.
    for (int p = 0; p < pointCount; ++p) {
        const Vec3& old = cage.points[At(p)];
        const auto kind = KindOf(net, p);
        if (kind == PointKind::Corner) {
            out.cage.points.push_back(old);
        } else if (kind == PointKind::Crease) {
            const auto [a, b] = SharpNeighbors(net, p);
            out.cage.points.push_back(Plus(Times(0.75, old), Plus(cage.points[At(a)], cage.points[At(b)]), 0.125));
        } else {
            const double n = static_cast<double>(net.FacesAt(p).size());
            Vec3 sum{};
            for (const int f : net.FacesAt(p)) {
                sum = Plus(sum, centers[At(f)]);
            }
            for (const int e : net.EdgesAt(p)) {
                const auto& ends = net.Edges()[At(e)].points;
                sum = Plus(sum, cage.points[At(ends[0] == p ? ends[1] : ends[0])]);
            }
            out.cage.points.push_back(Plus(Times((n - 2.0) / n, old), sum, 1.0 / (n * n)));
        }
    }
    out.cage.points.insert(out.cage.points.end(), centers.begin(), centers.end());
    for (const auto& edge : net.Edges()) {
        const Vec3 ends = Plus(cage.points[At(edge.points[0])], cage.points[At(edge.points[1])]);
        out.cage.points.push_back(edge.sharp ? Times(0.5, ends)
                                             : Times(0.25, Plus(ends, Plus(centers[At(edge.faces[0])], centers[At(edge.faces[1])]))));
    }
    const auto middle = [&](int edge) { return pointCount + faceCount + edge; };

    for (int f = 0; f < faceCount; ++f) {
        const auto& face = cage.faces[At(f)];
        for (const int p : face) {
            const auto [before, after] = Neighbors(face, p);
            out.cage.faces.push_back({p, middle(net.EdgeIndex(p, after)), pointCount + f, middle(net.EdgeIndex(before, p))});
            out.faceOf.push_back(f);
        }
    }
    for (std::size_t e = 0; e < net.Edges().size(); ++e) {
        const auto& edge = net.Edges()[e];
        for (const int p : edge.points) {
            const auto half = EdgeOf(p, middle(static_cast<int>(e)));
            out.edgeOf[half] = static_cast<int>(e);
            if (edge.sharp && edge.faces.size() > 1) {
                out.cage.creases.push_back(half);
            }
        }
    }
    std::sort(out.cage.creases.begin(), out.cage.creases.end());
    return out;
}

std::vector<Patch> PatchesOf(const Cage& cage) {
    const Net net(cage);
    const auto pointAt = [&](int p) -> const Vec3& { return cage.points[At(p)]; };

    // The inner point of a face near one of its corners.
    const auto inner = [&](int f, int p) {
        const auto& face = cage.faces[At(f)];
        const auto [before, after] = Neighbors(face, p);
        const auto i = static_cast<std::size_t>(std::find(face.begin(), face.end(), p) - face.begin());
        double n = static_cast<double>(net.FacesAt(p).size());
        const auto kind = KindOf(net, p);
        if (kind != PointKind::Smooth) {
            // Only the faces up to the next sharp edge on both sides count, as half of a full round.
            int sector = 1;
            for (const int first : {before, after}) {
                int across = first;
                int current = f;
                while (!net.EdgeBetween(p, across).sharp && sector <= static_cast<int>(net.FacesAt(p).size())) {
                    const auto& two = net.EdgeBetween(p, across).faces;
                    current = two[0] == current ? two[1] : two[0];
                    const auto [a, b] = Neighbors(cage.faces[At(current)], p);
                    across = a == across ? b : a;
                    ++sector;
                }
            }
            n = kind == PointKind::Corner && sector == 1 ? 4.0 : 2.0 * sector;
        }
        const Vec3 sides = Plus(pointAt(before), pointAt(after));
        return Times(1.0 / (n + 5.0), Plus(Plus(Times(n, pointAt(p)), sides, 2.0), pointAt(face[(i + 2) % 4])));
    };
    std::vector<std::array<Vec3, 4>> inside(cage.faces.size());
    for (std::size_t f = 0; f < cage.faces.size(); ++f) {
        for (std::size_t i = 0; i < 4; ++i) {
            inside[f][i] = inner(static_cast<int>(f), cage.faces[f][i]);
        }
    }

    // Where the surface touches each point, and the border points beside it along each edge.
    std::vector<Vec3> corner(cage.points.size());
    std::map<std::array<int, 2>, Vec3> beside; // From the first point towards the second
    for (int p = 0; p < static_cast<int>(cage.points.size()); ++p) {
        const auto insideOf = [&](int f) {
            const auto& face = cage.faces[At(f)];
            return inside[At(f)][static_cast<std::size_t>(std::find(face.begin(), face.end(), p) - face.begin())];
        };
        const auto kind = KindOf(net, p);
        if (kind == PointKind::Smooth) {
            // Around the point in order, so that all border points lie in one plane with it.
            std::vector<int> ring;
            std::vector<int> faces;
            int current = net.FacesAt(p).front();
            int next = Neighbors(cage.faces[At(current)], p)[1];
            const std::size_t count = net.FacesAt(p).size();
            for (std::size_t i = 0; i < count; ++i) {
                ring.push_back(next);
                faces.push_back(current);
                next = Neighbors(cage.faces[At(current)], p)[0];
                const auto& two = net.EdgeBetween(p, next).faces;
                current = two[0] == current ? two[1] : two[0];
            }
            const double n = static_cast<double>(count);
            const double round = 2.0 * std::numbers::pi / n;
            std::vector<Vec3> middles;
            std::vector<Vec3> centers;
            Vec3 sum{};
            for (std::size_t i = 0; i < count; ++i) {
                middles.push_back(Times(0.5, Plus(pointAt(p), pointAt(ring[i]))));
                Vec3 center{};
                for (const int q : cage.faces[At(faces[i])]) {
                    center = Plus(center, pointAt(q), 0.25);
                }
                centers.push_back(center);
                sum = Plus(sum, Plus(middles.back(), center));
            }
            corner[At(p)] = Plus(Times((n - 3.0) / (n + 5.0), pointAt(p)), sum, 4.0 / (n * (n + 5.0)));
            const double half = std::cos(0.5 * round);
            const double sigma = 1.0 / std::sqrt(4.0 + half * half);
            const double lambda = (5.0 + std::cos(round) + half * std::sqrt(18.0 + 2.0 * std::cos(round))) / 16.0;
            for (std::size_t i = 0; i < count; ++i) {
                Vec3 tangent{};
                for (std::size_t k = 0; k < count; ++k) {
                    const double turn = round * (static_cast<double>(k) - static_cast<double>(i));
                    tangent = Plus(tangent, middles[k], (1.0 - sigma * half) * std::cos(turn));
                    tangent = Plus(tangent, centers[k], 2.0 * sigma * std::cos(turn + 0.5 * round));
                }
                beside[{p, ring[i]}] = Plus(corner[At(p)], tangent, 2.0 / 3.0 * lambda * 2.0 / n);
            }
            continue;
        }
        const auto [a, b] = SharpNeighbors(net, p);
        corner[At(p)] = kind == PointKind::Corner ? pointAt(p)
                                                  : Times(1.0 / 6.0, Plus(Times(4.0, pointAt(p)), Plus(pointAt(a), pointAt(b))));
        for (const int e : net.EdgesAt(p)) {
            const auto& edge = net.Edges()[At(e)];
            const int other = edge.points[0] == p ? edge.points[1] : edge.points[0];
            beside[{p, other}] = edge.sharp ? Times(1.0 / 3.0, Plus(Times(2.0, pointAt(p)), pointAt(other)))
                                            : Times(0.5, Plus(insideOf(edge.faces[0]), insideOf(edge.faces[1])));
        }
    }

    std::vector<Patch> patches;
    for (std::size_t f = 0; f < cage.faces.size(); ++f) {
        const auto& q = cage.faces[f];
        Patch patch;
        auto& p = patch.p;
        p[0][0] = corner[At(q[0])];
        p[3][0] = corner[At(q[1])];
        p[3][3] = corner[At(q[2])];
        p[0][3] = corner[At(q[3])];
        p[1][0] = beside.at({q[0], q[1]});
        p[2][0] = beside.at({q[1], q[0]});
        p[3][1] = beside.at({q[1], q[2]});
        p[3][2] = beside.at({q[2], q[1]});
        p[2][3] = beside.at({q[2], q[3]});
        p[1][3] = beside.at({q[3], q[2]});
        p[0][2] = beside.at({q[3], q[0]});
        p[0][1] = beside.at({q[0], q[3]});
        p[1][1] = inside[f][0];
        p[2][1] = inside[f][1];
        p[2][2] = inside[f][2];
        p[1][2] = inside[f][3];
        patch.sides = {Border(p[0][0], p[1][0], p[2][0], p[3][0]), Border(p[3][0], p[3][1], p[3][2], p[3][3]),
                       Border(p[3][3], p[2][3], p[1][3], p[0][3]), Border(p[0][3], p[0][2], p[0][1], p[0][0])};
        patches.push_back(patch);
    }
    RemoveKinks(cage, net, patches);
    return patches;
}

Vec3 PointOn(const Patch& patch, double u, double v) {
    const auto weights = [&](double t) { // Those of Bernstein
        std::array<double, 6> w{1.0};
        for (std::size_t n = 1; n <= static_cast<std::size_t>(patch.degree); ++n) {
            for (std::size_t i = n; i > 0; --i) {
                w[i] = (1.0 - t) * w[i] + t * w[i - 1];
            }
            w[0] *= 1.0 - t;
        }
        return w;
    };
    const auto a = weights(u);
    const auto b = weights(v);
    Vec3 sum{};
    for (std::size_t i = 0; i < a.size(); ++i) {
        for (std::size_t j = 0; j < b.size(); ++j) {
            sum = Plus(sum, patch.p[i][j], a[i] * b[j]);
        }
    }
    return sum;
}

} // namespace spark3d::freeform
