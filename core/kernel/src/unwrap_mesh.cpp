#include "unwrap_parts.hpp"

#include <BRepBuilderAPI_Copy.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <map>
#include <utility>
#include <vector>

// Lays a face flat that bends in two directions, by its triangles.
namespace spark3d::kernel::unwrapping {

namespace {

constexpr double kCorner = 0.35;   // A border of a mesh that turns more than this, in radians, has a corner
constexpr double kChord = 1.0e-3;  // How far a triangle may leave its face, as a share of the size of the faces
constexpr double kBend = 0.15;     // The most that the mesh turns from one triangle to the next, in radians
constexpr int kRounds = 80;        // Of making a mesh rigid
constexpr int kSteps = 25;         // Of the solver in each round

/// The faces as triangles that share their nodes along shared edges, seen from outside.
struct Mesh {
    std::vector<gp_Pnt> at;
    std::vector<std::array<int, 3>> triangles;
    std::vector<std::array<P2, 3>> uv; // Of the triangles of the first face, which come first
};

Mesh MeshOf(const std::vector<TopoDS_Face>& faces, double size) {
    TopoDS_Compound all;
    BRep_Builder().MakeCompound(all);
    for (const TopoDS_Face& face : faces) {
        BRep_Builder().Add(all, face);
    }
    const TopoDS_Shape copy = BRepBuilderAPI_Copy(all).Shape(); // Meshing writes to the shape it is given.
    BRepMesh_IncrementalMesh(copy, kChord * size, false, kBend, false);
    Mesh mesh;
    std::map<std::array<long long, 3>, int> known;
    const double grid = 1.0e-7 * size;
    bool isFirst = true;
    for (TopoDS_Iterator face(copy); face.More(); face.Next(), isFirst = false) {
        TopLoc_Location location;
        const Handle(Poly_Triangulation) triangulation = BRep_Tool::Triangulation(TopoDS::Face(face.Value()), location);
        if (triangulation.IsNull()) {
            return {};
        }
        std::vector<int> ids;
        for (int i = 1; i <= triangulation->NbNodes(); ++i) {
            const gp_Pnt p = triangulation->Node(i).Transformed(location.Transformation());
            const auto [place, isNew] =
                known.try_emplace({std::llround(p.X() / grid), std::llround(p.Y() / grid), std::llround(p.Z() / grid)},
                                  static_cast<int>(mesh.at.size()));
            if (isNew) {
                mesh.at.push_back(p);
            }
            ids.push_back(place->second);
        }
        for (int i = 1; i <= triangulation->NbTriangles(); ++i) {
            int a = 0, b = 0, c = 0;
            triangulation->Triangle(i).Get(a, b, c);
            if (face.Value().Orientation() == TopAbs_REVERSED) {
                std::swap(b, c);
            }
            // The triangles at the tip of a cone or the pole of a sphere have no size.
            if (ids[a - 1] == ids[b - 1] || ids[b - 1] == ids[c - 1] || ids[c - 1] == ids[a - 1]) {
                continue;
            }
            mesh.triangles.push_back({ids[a - 1], ids[b - 1], ids[c - 1]});
            if (isFirst && triangulation->HasUVNodes()) {
                mesh.uv.push_back(
                    {triangulation->UVNode(a).XY(), triangulation->UVNode(b).XY(), triangulation->UVNode(c).XY()});
            }
        }
    }
    return mesh;
}

/// The open borders of a mesh, each a closed chain of nodes with the mesh on its left. Empty when the
/// mesh is not a sheet that can lie flat: it is closed, goes around like a ring, or branches.
std::vector<std::vector<int>> BordersOf(const Mesh& mesh) {
    std::map<std::pair<int, int>, int> sides;
    for (const auto& triangle : mesh.triangles) {
        for (int k = 0; k < 3; ++k) {
            if (++sides[{triangle[k], triangle[(k + 1) % 3]}] > 1) {
                return {};
            }
        }
    }
    std::map<int, int> next;
    int nodes = 0, previous = -1;
    for (const auto& [side, count] : sides) {
        nodes += side.first != previous ? 1 : 0;
        previous = side.first;
        if (!sides.contains({side.second, side.first}) && !next.emplace(side.first, side.second).second) {
            return {};
        }
    }
    const int edges = static_cast<int>(sides.size() + next.size()) / 2;
    std::vector<std::vector<int>> borders;
    while (!next.empty()) {
        std::vector<int> chain{next.begin()->first};
        for (auto step = next.begin(); step != next.end(); step = next.find(chain.back())) {
            chain.push_back(step->second);
            next.erase(step);
        }
        if (chain.back() != chain.front()) {
            return {};
        }
        chain.pop_back();
        borders.push_back(std::move(chain));
    }
    // Euler's rule for a sheet with holes and no handles.
    if (nodes - edges + static_cast<int>(mesh.triangles.size()) != 2 - static_cast<int>(borders.size())) {
        return {};
    }
    return borders;
}

/// Solves A x = b by conjugate gradients, from the `x` that is given.
template <typename Apply>
void Solve(const Apply& apply, const std::vector<double>& b, const std::vector<double>& diagonal,
           std::vector<double>& x, double accuracy, int most) {
    const std::size_t n = x.size();
    std::vector<double> r(n), z(n), p(n), q(n);
    apply(x, q);
    double rz = 0.0, start = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        r[i] = b[i] - q[i];
        p[i] = z[i] = r[i] / diagonal[i];
        rz += r[i] * z[i];
        start += r[i] * r[i];
    }
    for (int round = 0; round < most && rz > 0.0; ++round) {
        apply(p, q);
        double pq = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            pq += p[i] * q[i];
        }
        if (pq <= 0.0) {
            return;
        }
        const double alpha = rz / pq;
        double next = 0.0, left = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            x[i] += alpha * p[i];
            r[i] -= alpha * q[i];
            z[i] = r[i] / diagonal[i];
            next += r[i] * z[i];
            left += r[i] * r[i];
        }
        if (left < accuracy * accuracy * start) {
            return;
        }
        for (std::size_t i = 0; i < n; ++i) {
            p[i] = z[i] + next / rz * p[i];
        }
        rz = next;
    }
}

/// Lays a mesh flat with as little stretch as possible
class Flattening {
public:
    Flattening(const Mesh& mesh, const std::vector<std::vector<int>>& borders) : mesh_(mesh), borders_(borders) {}

    std::vector<double> Run();

private:
    struct Side {
        std::size_t i, j; // Where X of its two nodes is. Y comes next
        double weight;    // Half the cotangent of the angle opposite
        P2 rest;          // From j to i in the triangle by itself, flat
    };

    void ReadTriangles();
    void Laplace(const std::vector<double>& x, std::vector<double>& out);
    double SignedArea(const std::vector<double>& x, std::size_t t);
    int Flipped(const std::vector<double>& x);
    void SolveFirst();
    void Conformal(const std::vector<double>& x, std::vector<double>& out);
    void Improve();

    const Mesh& mesh_;
    const std::vector<std::vector<int>>& borders_;
    std::size_t n_ = 0;
    std::size_t count_ = 0;
    std::vector<Side> corners_; // Three for every triangle
    std::map<std::pair<int, int>, double> joined_;
    double area_ = 0.0;
    std::vector<std::pair<std::size_t, double>> beside_;
    std::vector<std::size_t> rows_;
    std::vector<double> diagonal_;
    int pinA_ = 0;
    int pinB_ = 0;
    std::vector<double> flat_;
    std::vector<double> rigid_;
    std::vector<double> wanted_;
    int allowed_ = 0;
};

std::vector<double> Flattening::Run() {
    n_ = 2 * mesh_.at.size();
    count_ = mesh_.triangles.size();
    ReadTriangles();
    // Row by row: beside every node, where X of each neighbor is and the weight of the edge to it.
    rows_ = std::vector<std::size_t>(mesh_.at.size() + 1, 0);
    diagonal_ = std::vector<double>(n_, 0.0);
    for (const auto& [ends, weight] : joined_) {
        beside_.emplace_back(2 * static_cast<std::size_t>(ends.second), weight);
        rows_[static_cast<std::size_t>(ends.first) + 1] = beside_.size();
        diagonal_[2 * static_cast<std::size_t>(ends.first)] += weight;
    }
    for (std::size_t row = 0; row < mesh_.at.size(); ++row) {
        rows_[row + 1] = std::max(rows_[row + 1], rows_[row]);
        diagonal_[2 * row] = diagonal_[2 * row + 1] = std::max(diagonal_[2 * row], 1.0e-9);
    }

    SolveFirst();

    // Lengths: every triangle turns to where it fits best, then the nodes move to where the turned
    // triangles want them, and so on.
    rigid_ = flat_;
    wanted_ = std::vector<double>(n_);
    allowed_ = Flipped(flat_);
    Improve();
    return flat_;
}

void Flattening::ReadTriangles() {
    for (const auto& nodes : mesh_.triangles) {
        const gp_Vec ab(mesh_.at[nodes[0]], mesh_.at[nodes[1]]);
        const gp_Vec ac(mesh_.at[nodes[0]], mesh_.at[nodes[2]]);
        const double base = std::max(ab.Magnitude(), 1.0e-300);
        const P2 rest[3] = {P2(0.0, 0.0), P2(base, 0.0), P2(ab.Dot(ac) / base, ab.Crossed(ac).Magnitude() / base)};
        area_ += 0.5 * ab.Crossed(ac).Magnitude();
        for (int k = 0; k < 3; ++k) {
            const int i = (k + 1) % 3;
            const int j = (k + 2) % 3;
            const P2 one = rest[i] - rest[k];
            const P2 other = rest[j] - rest[k];
            const double weight =
                0.5 * one.Dot(other) / std::max(one.Crossed(other), 1.0e-9 * one.Modulus() * other.Modulus());
            corners_.push_back({2 * static_cast<std::size_t>(nodes[i]), 2 * static_cast<std::size_t>(nodes[j]), weight,
                                rest[i] - rest[j]});
            joined_[{nodes[i], nodes[j]}] += weight;
            joined_[{nodes[j], nodes[i]}] += weight;
        }
    }
}

void Flattening::Laplace(const std::vector<double>& x, std::vector<double>& out) {
    for (std::size_t row = 0; row < mesh_.at.size(); ++row) {
        double dx = 0.0;
        double dy = 0.0;
        for (std::size_t k = rows_[row]; k < rows_[row + 1]; ++k) {
            dx += beside_[k].second * (x[2 * row] - x[beside_[k].first]);
            dy += beside_[k].second * (x[2 * row + 1] - x[beside_[k].first + 1]);
        }
        out[2 * row] = dx;
        out[2 * row + 1] = dy;
    }
}

double Flattening::SignedArea(const std::vector<double>& x, std::size_t t) {
    const Side& one = corners_[3 * t + 2];   // From the first node to the second
    const Side& other = corners_[3 * t + 1]; // From the third to the first
    return 0.5 * ((x[one.j] - x[one.i]) * (x[other.i + 1] - x[other.j + 1]) -
                  (x[other.i] - x[other.j]) * (x[one.j + 1] - x[one.i + 1]));
}

int Flattening::Flipped(const std::vector<double>& x) {
    int found = 0;
    for (std::size_t t = 0; t < count_; ++t) {
        found += SignedArea(x, t) <= 0.0 ? 1 : 0;
    }
    return found;
}

void Flattening::SolveFirst() {
    // Angles: the energy of the stretch minus the area is least for a map that keeps angles. Two nodes
    // far apart on the border hold the map in place.
    pinA_ = borders_[0][0];
    pinB_ = pinA_;
    for (int pass = 0; pass < 2; ++pass) {
        std::swap(pinA_, pinB_);
        for (const auto& border : borders_) {
            for (const int node : border) {
                if (mesh_.at[node].Distance(mesh_.at[pinA_]) > mesh_.at[pinB_].Distance(mesh_.at[pinA_])) {
                    pinB_ = node;
                }
            }
        }
    }
    flat_ = std::vector<double>(n_, 0.0);
    flat_[2 * pinB_] = mesh_.at[pinA_].Distance(mesh_.at[pinB_]);
    Solve([this](const std::vector<double>& x, std::vector<double>& out) { Conformal(x, out); }, std::vector<double>(n_, 0.0),
          diagonal_, flat_, 1.0e-8, 20000);
    double flatArea = 0.0;
    for (std::size_t t = 0; t < count_; ++t) {
        flatArea += SignedArea(flat_, t);
    }
    const double scale = std::sqrt(area_ / std::max(std::abs(flatArea), 1.0e-300));
    for (std::size_t i = 0; i < n_; i += 2) {
        flat_[i] *= scale;
        flat_[i + 1] *= flatArea < 0.0 ? -scale : scale;
    }
}

void Flattening::Conformal(const std::vector<double>& x, std::vector<double>& out) {
    Laplace(x, out);
    for (const auto& border : borders_) {
        for (std::size_t k = 0; k < border.size(); ++k) {
            const std::size_t i = 2 * static_cast<std::size_t>(border[k]);
            const std::size_t j = 2 * static_cast<std::size_t>(border[(k + 1) % border.size()]);
            out[i] -= 0.5 * x[j + 1];
            out[j + 1] -= 0.5 * x[i];
            out[j] += 0.5 * x[i + 1];
            out[i + 1] += 0.5 * x[j];
        }
    }
    out[2 * pinA_] = out[2 * pinA_ + 1] = out[2 * pinB_] = out[2 * pinB_ + 1] = 0.0;
}

void Flattening::Improve() {
    for (int round = 0; round < kRounds; ++round) {
        std::fill(wanted_.begin(), wanted_.end(), 0.0);
        for (std::size_t t = 0; t < count_; ++t) {
            double sine = 0.0;
            double cosine = 0.0;
            for (std::size_t k = 3 * t; k < 3 * t + 3; ++k) {
                const Side& side = corners_[k];
                const P2 now(rigid_[side.i] - rigid_[side.j], rigid_[side.i + 1] - rigid_[side.j + 1]);
                sine += side.weight * side.rest.Crossed(now);
                cosine += side.weight * side.rest.Dot(now);
            }
            const double angle = std::atan2(sine, cosine);
            for (std::size_t k = 3 * t; k < 3 * t + 3; ++k) {
                const Side& side = corners_[k];
                const P2 pull = Turned(side.rest, angle) * side.weight;
                wanted_[side.i] += pull.X();
                wanted_[side.j] -= pull.X();
                wanted_[side.i + 1] += pull.Y();
                wanted_[side.j + 1] -= pull.Y();
            }
        }
        Solve([this](const std::vector<double>& x, std::vector<double>& out) { Laplace(x, out); }, wanted_, diagonal_, rigid_, 1.0e-3, kSteps);
        // A sheet that has to get shorter along its border starts to fold there. Stop before that.
        if (Flipped(rigid_) > allowed_) {
            break;
        }
        flat_ = rigid_;
    }
}

/// Lays a mesh out flat: first so that angles stay (least squares conformal map), then, from there, so
/// that lengths stay as far as they can (as rigid as possible). Gives X and Y of every node in turn.
std::vector<double> Flattened(const Mesh& mesh, const std::vector<std::vector<int>>& borders) {
    return Flattening(mesh, borders).Run();
}

/// A closed chain of flat points as border lines, cut where it has a corner.
Loop LoopOf(const std::vector<P2>& chain) {
    const std::size_t n = chain.size();
    std::vector<std::size_t> corners;
    for (std::size_t i = 0; i < n; ++i) {
        const P2 in = chain[i] - chain[(i + n - 1) % n];
        const P2 out = chain[(i + 1) % n] - chain[i];
        if (std::abs(std::atan2(in.Crossed(out), in.Dot(out))) > kCorner) {
            corners.push_back(i);
        }
    }
    if (corners.empty()) {
        corners.push_back(0);
    }
    Loop loop;
    for (std::size_t c = 0; c < corners.size(); ++c) {
        const std::size_t end = c + 1 < corners.size() ? corners[c + 1] : corners[0] + n;
        Line line;
        for (std::size_t i = corners[c]; i <= end; ++i) {
            line.push_back(chain[i % n]);
        }
        loop.push_back(std::move(line));
    }
    return loop;
}

} // namespace

Piece FlatMesh(const std::vector<TopoDS_Face>& faces, double size, Unwrapped& result, P2& middle, P2& along) {
    const Mesh mesh = MeshOf(faces, size);
    const auto borders = BordersOf(mesh);
    if (borders.empty()) {
        return {};
    }
    const std::vector<double> flat = Flattened(mesh, borders);
    const auto at = [&](int node) { return P2(flat[2 * node], flat[2 * node + 1]); };
    double area = 0.0;
    along = P2(0.0, 0.0);
    for (std::size_t t = 0; t < mesh.triangles.size(); ++t) {
        const auto& [a, b, c] = mesh.triangles[t];
        for (const auto& [i, j] : {std::pair(a, b), std::pair(b, c), std::pair(c, a)}) {
            const double change = (at(i) - at(j)).Modulus() / mesh.at[i].Distance(mesh.at[j]) - 1.0;
            result.largestStretch = std::max(result.largestStretch, std::abs(change));
        }
        if (t < mesh.uv.size()) {
            const double part = (at(b) - at(a)).Crossed(at(c) - at(a));
            area += part;
            middle += (at(a) + at(b) + at(c)) * (part / 3.0);
            const P2 one = mesh.uv[t][1] - mesh.uv[t][0];
            const P2 other = mesh.uv[t][2] - mesh.uv[t][0];
            along +=
                ((at(b) - at(a)) * other.Y() - (at(c) - at(a)) * one.Y()) * (one.Crossed(other) < 0.0 ? -1.0 : 1.0);
        }
    }
    middle = area > 0.0 ? middle / area : at(mesh.triangles[0][0]);
    Piece piece;
    for (const auto& border : borders) {
        std::vector<P2> chain;
        for (const int node : border) {
            chain.push_back(at(node));
        }
        piece.push_back(LoopOf(chain));
    }
    return piece;
}

} // namespace spark3d::kernel::unwrapping
