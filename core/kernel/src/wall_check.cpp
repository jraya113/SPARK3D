#include "wall_check.hpp"

#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <Geom_Surface.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <gp_XY.hxx>
#include <gp_XYZ.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <map>
#include <numeric>
#include <utility>
#include <vector>

namespace spark3d::kernel::detail {

namespace {

// Shares of the thickness
constexpr double kDeflection = 0.03;
constexpr double kSlack = 0.08;

struct Triangle {
    std::array<gp_XYZ, 3> corners; // Counterclockwise as seen from outside the body
    std::array<gp_XY, 3> onSurface; // The corners in the coordinates of the surface
    int face = 0; // Counted from 1, as in the map of the faces
    [[nodiscard]] gp_XYZ Center() const { return (corners[0] + corners[1] + corners[2]) / 3.0; }
    [[nodiscard]] gp_XYZ Normal() const {
        const gp_XYZ across = (corners[1] - corners[0]).Crossed(corners[2] - corners[0]);
        const double size = across.Modulus();
        return size > 0.0 ? across / size : gp_XYZ();
    }
    [[nodiscard]] double Longest() const {
        return std::max({(corners[1] - corners[0]).Modulus(), (corners[2] - corners[1]).Modulus(), (corners[0] - corners[2]).Modulus()});
    }
};

using Triangles = std::vector<Triangle>;
using Line = std::pair<gp_XYZ, gp_XYZ>;

struct Meshed {
    Triangles triangles;
    ShapeMap faces;
    std::vector<int> bare; // Faces without triangles
};

Meshed MeshOf(const TopoDS_Shape& shape, double deflection) {
    // Meshing writes to the shape, which the document shares.
    const TopoDS_Shape copy = BRepBuilderAPI_Copy(shape, true, false).Shape();
    const BRepMesh_IncrementalMesh mesher(copy, deflection, false, 0.35, true);
    Meshed out;
    ShapeMap& faces = out.faces;
    TopExp::MapShapes(copy, TopAbs_FACE, faces);
    for (int f = 1; f <= faces.Extent(); ++f) {
        TopLoc_Location at;
        const auto mesh = BRep_Tool::Triangulation(TopoDS::Face(faces.FindKey(f)), at);
        if (mesh.IsNull() || mesh->NbTriangles() == 0 || !mesh->HasUVNodes()) {
            out.bare.push_back(f);
            continue;
        }
        for (int i = 1; i <= mesh->NbTriangles(); ++i) {
            std::array<int, 3> nodes{};
            mesh->Triangle(i).Get(nodes[0], nodes[1], nodes[2]);
            Triangle triangle;
            triangle.face = f;
            for (std::size_t c = 0; c < 3; ++c) {
                triangle.corners[c] = mesh->Node(nodes[c]).Transformed(at.Transformation()).XYZ();
                triangle.onSurface[c] = mesh->UVNode(nodes[c]).XY();
            }
            if (faces.FindKey(f).Orientation() == TopAbs_REVERSED) {
                std::swap(triangle.corners[1], triangle.corners[2]);
                std::swap(triangle.onSurface[1], triangle.onSurface[2]);
            }
            out.triangles.push_back(triangle);
        }
    }
    return out;
}

gp_XYZ NearestOnLine(const gp_XYZ& point, const gp_XYZ& from, const gp_XYZ& to) {
    const gp_XYZ along = to - from;
    const double square = along.SquareModulus();
    const double t = square > 0.0 ? std::clamp((point - from).Dot(along) / square, 0.0, 1.0) : 0.0;
    return from + along * t;
}

gp_XYZ NearestOnTriangle(const gp_XYZ& point, const std::array<gp_XYZ, 3>& c) {
    const gp_XYZ normal = (c[1] - c[0]).Crossed(c[2] - c[0]);
    const double square = normal.SquareModulus();
    if (square > 0.0) {
        const gp_XYZ foot = point - normal * ((point - c[0]).Dot(normal) / square);
        bool inside = true;
        for (std::size_t i = 0; i < 3 && inside; ++i) {
            inside = (c[(i + 1) % 3] - c[i]).Crossed(foot - c[i]).Dot(normal) >= 0.0;
        }
        if (inside) {
            return foot;
        }
    }
    gp_XYZ best = c[0];
    for (std::size_t i = 0; i < 3; ++i) {
        const gp_XYZ near = NearestOnLine(point, c[i], c[(i + 1) % 3]);
        if ((near - point).SquareModulus() < (best - point).SquareModulus()) {
            best = near;
        }
    }
    return best;
}

/// Triangles in a tree of boxes, to find the nearest one quickly.
class NearestTriangle {
public:
    struct Found {
        gp_XYZ at;
        double distance = std::numeric_limits<double>::infinity();
        gp_XYZ normal;
    };

    explicit NearestTriangle(Triangles triangles) : triangles_(std::move(triangles)) {
        if (!triangles_.empty()) {
            Build(0, triangles_.size());
        }
    }

    [[nodiscard]] bool IsEmpty() const { return triangles_.empty(); }

    /// The nearest place that is not farther than `most`. Infinitely far when there is none.
    [[nodiscard]] Found Find(const gp_XYZ& point, double most) const {
        Found found;
        found.distance = most;
        bool any = false;
        std::vector<std::size_t> open;
        if (!nodes_.empty()) {
            open.push_back(0);
        }
        while (!open.empty()) {
            const Node& node = nodes_[open.back()];
            open.pop_back();
            if (node.DistanceTo(point) > found.distance) {
                continue;
            }
            if (node.right != 0) {
                open.push_back(node.right);
                open.push_back(static_cast<std::size_t>(&node - nodes_.data()) + 1);
                continue;
            }
            for (std::size_t i = node.first; i < node.last; ++i) {
                const gp_XYZ at = NearestOnTriangle(point, triangles_[i].corners);
                const double distance = (at - point).Modulus();
                if (distance <= found.distance) {
                    found = {at, distance, triangles_[i].Normal()};
                    any = true;
                }
            }
        }
        return any ? found : Found{};
    }

private:
    struct Node {
        std::array<double, 3> low{};
        std::array<double, 3> high{};
        std::size_t first = 0;
        std::size_t last = 0;
        std::size_t right = 0; // The left one follows its parent. 0 for a leaf

        [[nodiscard]] double DistanceTo(const gp_XYZ& p) const {
            double square = 0.0;
            for (int a = 0; a < 3; ++a) {
                const auto i = static_cast<std::size_t>(a);
                const double beside = std::max({low[i] - p.Coord(a + 1), p.Coord(a + 1) - high[i], 0.0});
                square += beside * beside;
            }
            return std::sqrt(square);
        }
    };

    std::size_t Build(std::size_t first, std::size_t last) {
        Node node;
        node.first = first;
        node.last = last;
        node.low.fill(std::numeric_limits<double>::infinity());
        node.high.fill(-std::numeric_limits<double>::infinity());
        for (std::size_t i = first; i < last; ++i) {
            for (const gp_XYZ& corner : triangles_[i].corners) {
                for (int a = 0; a < 3; ++a) {
                    const auto n = static_cast<std::size_t>(a);
                    node.low[n] = std::min(node.low[n], corner.Coord(a + 1));
                    node.high[n] = std::max(node.high[n], corner.Coord(a + 1));
                }
            }
        }
        const std::size_t index = nodes_.size();
        nodes_.push_back(node);
        if (last - first > 8) {
            int axis = 0;
            for (int a = 1; a < 3; ++a) {
                const auto n = static_cast<std::size_t>(a);
                const auto w = static_cast<std::size_t>(axis);
                axis = node.high[n] - node.low[n] > node.high[w] - node.low[w] ? a : axis;
            }
            const auto at = [&](std::size_t i) { return triangles_.begin() + static_cast<std::ptrdiff_t>(i); };
            const std::size_t middle = first + (last - first) / 2;
            std::nth_element(at(first), at(middle), at(last), [axis](const Triangle& a, const Triangle& b) {
                return a.Center().Coord(axis + 1) < b.Center().Coord(axis + 1);
            });
            Build(first, middle);
            const std::size_t right = Build(middle, last);
            nodes_[index].right = right;
        }
        return index;
    }

    Triangles triangles_;
    std::vector<Node> nodes_;
};

struct Place {
    gp_XYZ at;
    gp_XYZ normal; // Points out of the body
    double area = 0.0;
    gp_XY onSurface;
    int face = 0;
};

/// Places on triangles, at least one on each and no further apart than `step`.
std::vector<Place> Places(const Triangles& triangles, double step) {
    std::vector<Place> out;
    for (const Triangle& t : triangles) {
        const double longest = t.Longest();
        const double area = 0.5 * (t.corners[1] - t.corners[0]).Crossed(t.corners[2] - t.corners[0]).Modulus();
        if (!(area > 0.0)) {
            continue;
        }
        // Rows along the longest side
        std::size_t first = 0;
        while (first < 2 && (t.corners[(first + 1) % 3] - t.corners[first]).Modulus() < longest) {
            ++first;
        }
        const std::size_t second = (first + 1) % 3;
        const std::size_t top = (first + 2) % 3;
        const gp_XYZ normal = t.Normal();
        const int rows = static_cast<int>(std::ceil(2.0 * area / longest / step));
        for (int row = 0; row < rows; ++row) {
            const double v = row == 0 && rows == 1 ? 1.0 / 3.0 : (row + 0.5) / rows;
            const int columns = static_cast<int>(std::ceil((1.0 - v) * longest / step));
            for (int column = 0; column < columns; ++column) {
                const double u = (1.0 - v) * (column + 0.5) / columns;
                out.push_back({t.corners[first] * (1.0 - u - v) + t.corners[second] * u + t.corners[top] * v, normal,
                               2.0 * area * (1.0 - v) / rows / columns,
                               t.onSurface[first] * (1.0 - u - v) + t.onSurface[second] * u + t.onSurface[top] * v, t.face});
            }
        }
    }
    return out;
}

/// The lines where the triangles of `kept` and `open` meet, found by their places.
std::vector<Line> Borders(const Triangles& kept, const Triangles& open) {
    using Key = std::array<long long, 3>;
    const auto key = [](const gp_XYZ& p) {
        return Key{std::llround(p.X() * 1.0e5), std::llround(p.Y() * 1.0e5), std::llround(p.Z() * 1.0e5)};
    };
    std::map<std::pair<Key, Key>, Line> ofOpen;
    const auto sides = [&](const Triangles& triangles, auto use) {
        for (const Triangle& t : triangles) {
            for (std::size_t i = 0; i < 3; ++i) {
                const Line line(t.corners[i], t.corners[(i + 1) % 3]);
                auto ends = std::pair(key(line.first), key(line.second));
                if (ends.second < ends.first) {
                    std::swap(ends.first, ends.second);
                }
                use(ends, line);
            }
        }
    };
    sides(open, [&](const auto& ends, const Line& line) { ofOpen.emplace(ends, line); });
    std::vector<Line> out;
    sides(kept, [&](const auto& ends, const Line& line) {
        if (ofOpen.contains(ends)) {
            out.push_back(line);
        }
    });
    return out;
}

double SizeOf(const TopoDS_Shape& body) {
    Bnd_Box box;
    BRepBndLib::Add(body, box);
    return std::sqrt(box.SquareExtent());
}

gp_XYZ OnSurface(const TopoDS_Shape& face, const gp_XY& at) {
    TopLoc_Location place;
    const auto surface = BRep_Tool::Surface(TopoDS::Face(face), place);
    return surface->Value(at.X(), at.Y()).Transformed(place.Transformation()).XYZ();
}

/// The faces that get walls of one thickness
struct Side {
    Triangles triangles;
    NearestTriangle kept;
    NearestTriangle rim; // Lines between these faces and the others
    double thickness = 0.0;
    [[nodiscard]] double Least() const { return std::abs(thickness); }
};

struct Sides {
    std::vector<Side> walls;
    Triangles openTriangles;
    NearestTriangle opened;
};

/// Whether a wall at this place of `own` has nothing else in its way: a little further than the wall, no other wall is near, and
/// the place there is still on the same side of the body.
bool HasRoomBehind(const Sides& sides, const Side& own, const Place& place) {
    const gp_XYZ further = place.at + place.normal * (1.15 * own.thickness);
    bool any = false;
    double nearest = std::numeric_limits<double>::infinity();
    bool isOnSide = false;
    for (const Side& side : sides.walls) {
        const double most = 2.0 * std::max(own.Least(), side.Least());
        const auto near = side.kept.Find(further, most);
        const double free = &side == &own ? (1.15 - kSlack) * own.Least() : (1.0 + 2.0 * kSlack) * side.Least();
        if (near.distance <= free) {
            return false;
        }
        if (near.distance < nearest) {
            any = true;
            nearest = near.distance;
            isOnSide = (further - near.at).Dot(near.normal) * own.thickness > 0.0;
        }
    }
    return any && isOnSide;
}

/// `others` are the faces whose walls are `otherThickness` thick.
Sides SidesOf(const TopoDS_Shape& body, const ShapeMap& open, const ShapeMap& others, double thickness, double otherThickness,
              double deflection) {
    ShapeMap faces;
    TopExp::MapShapes(body, TopAbs_FACE, faces);
    std::array<Triangles, 2> kept;
    Sides out{{}, {}, NearestTriangle({})};
    for (const Triangle& t : MeshOf(body, deflection).triangles) {
        const TopoDS_Shape& face = faces.FindKey(t.face);
        (open.Contains(face) ? out.openTriangles : kept[others.Contains(face) ? 1 : 0]).push_back(t);
    }
    for (std::size_t i = 0; i < 2; ++i) {
        if (kept[i].empty()) {
            continue;
        }
        Triangles rim;
        for (const Triangles* beside : {&std::as_const(out.openTriangles), &std::as_const(kept[1 - i])}) {
            for (const Line& line : Borders(kept[i], *beside)) {
                rim.push_back({{line.first, line.second, line.second}, {}, 0});
            }
        }
        out.walls.push_back({kept[i], NearestTriangle(kept[i]), NearestTriangle(std::move(rim)), i == 0 ? thickness : otherThickness});
    }
    out.opened = NearestTriangle(out.openTriangles);
    return out;
}

/// Whether the surface of `result` keeps its distance from the faces of the body, where it does not lie on them. What is left of
/// the outside may lie on the body.
bool KeepDistance(const Sides& sides, const Meshed& result, double step) {
    const std::vector<Place> made = Places(result.triangles, step);
    return std::all_of(sides.walls.begin(), sides.walls.end(), [&](const Side& side) {
        const double least = side.Least();
        const double slack = kSlack * least;
        const auto isTooThin = [&](const gp_XYZ& at) {
            const auto near = side.kept.Find(at, least - slack);
            const auto liesOnBody = [&](const Side& other) { return other.kept.Find(at, slack).distance <= slack; };
            return near.distance < least - slack && std::none_of(sides.walls.begin(), sides.walls.end(), liesOnBody) &&
                   sides.opened.Find(at, slack).distance > slack && side.rim.Find(near.at, slack).distance > slack;
        };
        // Triangles across small round edges cut corners, so the surface itself decides.
        return std::none_of(made.begin(), made.end(), [&](const Place& place) {
            return isTooThin(place.at) && isTooThin(OnSurface(result.faces.FindKey(place.face), place.onSurface));
        });
    });
}

} // namespace

double ShareWithRoom(const TopoDS_Shape& body, const ShapeMap& open, double thickness) {
    const double least = std::abs(thickness);
    const Sides sides = SidesOf(body, open, {}, thickness, thickness, kDeflection * least);
    double all = 0.0;
    double roomy = 0.0;
    for (const Side& side : sides.walls) {
        for (const Place& place : Places(side.triangles, std::max(0.25 * least, SizeOf(body) / 160.0))) {
            all += place.area;
            roomy += HasRoomBehind(sides, side, place) ? place.area : 0.0;
        }
    }
    return all > 0.0 ? roomy / all : 0.0;
}

bool WallsAreRight(const TopoDS_Shape& body, const ShapeMap& open, const TopoDS_Shape& walls, double thickness, double shareThicker) {
    return WallsAreRight(body, open, {}, walls, thickness, thickness, shareThicker);
}

bool WallsAreRight(const TopoDS_Shape& body, const ShapeMap& open, const ShapeMap& others, const TopoDS_Shape& walls,
                   double thickness, double otherThickness, double shareThicker) {
    const double thinnest = std::min(std::abs(thickness), std::abs(otherThickness));
    const double step = std::max(thinnest, SizeOf(body) / 80.0);
    const Sides sides = SidesOf(body, open, others, thickness, otherThickness, kDeflection * thinnest);
    Meshed result = MeshOf(walls, kDeflection * thinnest);
    if (sides.walls.empty() || result.triangles.empty() || !result.bare.empty() || !KeepDistance(sides, result, step)) {
        return false;
    }
    const NearestTriangle toWalls(std::move(result.triangles));
    // A wall that runs smoothly into the opening ends in a thin wedge there, which may be wide.
    double closed = 0.0;
    double all = 0.0;
    for (const Place& place : Places(sides.openTriangles, step)) {
        const bool isFar = std::all_of(sides.walls.begin(), sides.walls.end(), [&](const Side& side) {
            return side.kept.Find(place.at, 2.0 * side.Least()).distance > 2.0 * side.Least();
        });
        if (isFar) {
            const double slack = kSlack * thinnest;
            all += place.area;
            closed += toWalls.Find(place.at, slack).distance <= slack ? place.area : 0.0;
        }
    }
    if (closed > 0.5 * all) {
        return false;
    }
    // The side of the body stays, and the other side of the wall is where nothing else is in the way.
    double area = 0.0;
    double thicker = 0.0;
    for (const Side& side : sides.walls) {
        const double least = side.Least();
        const double slack = kSlack * least;
        for (const Place& place : Places(side.triangles, step)) {
            if (toWalls.Find(place.at, slack).distance > slack) {
                return false;
            }
            const gp_XYZ across = place.at + place.normal * side.thickness;
            const bool isFree = HasRoomBehind(sides, side, place) && sides.opened.Find(place.at, least + slack).distance > least + slack;
            const bool isRight = !isFree || toWalls.Find(across, 2.0 * slack).distance <= 2.0 * slack;
            if (!isRight && shareThicker <= 0.0) {
                return false;
            }
            area += place.area;
            thicker += isRight ? 0.0 : place.area;
        }
    }
    return thicker <= shareThicker * area;
}

} // namespace spark3d::kernel::detail
