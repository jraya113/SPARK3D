#include "lattice.hpp"

#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_MakeEdge.hxx>
#include <BRepBuilderAPI_MakeVertex.hxx>
#include <BRepBuilderAPI_MakeWire.hxx>
#include <BRep_Builder.hxx>
#include <BRepCheck_Analyzer.hxx>
#include <BRepGProp.hxx>
#include <GProp_GProps.hxx>
#include <ShapeFix_Shell.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <TopoDS_Vertex.hxx>
#include <TopoDS_Wire.hxx>
#include <gp_Pln.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>
#include <numbers>
#include <utility>
#include <vector>

namespace spark3d::connect {
namespace {

using Corners = std::vector<Vec3>;
using Triangle = std::array<Vec3, 3>;

/// Makes the corners and sides of the faces only once, so that the faces that share them are joined as they
/// are made. Looking for the shared ones afterwards would take most of the time.
class Sides {
public:
    explicit Sides(double near) : near_(near) {}

    TopoDS_Wire Ring(const Corners& corners) {
        BRepBuilderAPI_MakeWire ring;
        for (std::size_t i = 0; i < corners.size(); ++i) {
            ring.Add(Side(Corner(corners[i]), Corner(corners[(i + 1) % corners.size()])));
        }
        return ring.IsDone() ? ring.Wire() : TopoDS_Wire();
    }

private:
    std::size_t Corner(const Vec3& p) {
        const std::array<long long, 3> key{std::llround(p.x / near_), std::llround(p.y / near_), std::llround(p.z / near_)};
        const auto found = numbers_.find(key);
        if (found != numbers_.end()) {
            return found->second;
        }
        corners_.push_back(BRepBuilderAPI_MakeVertex(gp_Pnt(p.x, p.y, p.z)).Vertex());
        numbers_.emplace(key, corners_.size() - 1);
        return corners_.size() - 1;
    }
    TopoDS_Edge Side(std::size_t from, std::size_t to) {
        const auto key = std::minmax(from, to);
        auto found = sides_.find(key);
        if (found == sides_.end()) {
            found = sides_.emplace(key, BRepBuilderAPI_MakeEdge(corners_[key.first], corners_[key.second]).Edge()).first;
        }
        return found->second;
    }

    double near_;
    std::map<std::array<long long, 3>, std::size_t> numbers_;
    std::vector<TopoDS_Vertex> corners_;
    std::map<std::pair<std::size_t, std::size_t>, TopoDS_Edge> sides_;
};

/// The triangle with its sides moved inwards, as the part `share` of the way to the middle of its inner circle.
Triangle Inset(const Triangle& t, double share) {
    const double a = Length(t[2] - t[1]), b = Length(t[0] - t[2]), c = Length(t[1] - t[0]);
    const Vec3 middle = (t[0] * a + t[1] * b + t[2] * c) * (1.0 / (a + b + c));
    return {t[0] + (middle - t[0]) * share, t[1] + (middle - t[1]) * share, t[2] + (middle - t[2]) * share};
}

double InnerRadius(const Triangle& t) {
    const double a = Length(t[2] - t[1]), b = Length(t[0] - t[2]), c = Length(t[1] - t[0]);
    return Length(Cross(t[1] - t[0], t[2] - t[0])) / std::max(a + b + c, 1.0e-300);
}

} // namespace

TopoDS_Shape LatticeTube(const Stations& stations, double bar, double thick) {
    const auto& outer = stations.rings;
    if (outer.size() < 2) {
        return {};
    }
    // The inside of the walls
    std::vector<Corners> inner;
    double size = 0.0;
    for (std::size_t s = 0; s < outer.size(); ++s) {
        Corners ring;
        for (const auto& p : outer[s]) {
            const Vec3 from = p - stations.frames[s].at;
            const double far = std::max(Length(from), 1.0e-12);
            size = std::max(size, far);
            ring.push_back(stations.frames[s].at + from * std::max(0.4, 1.0 - thick * std::numbers::sqrt2 / far));
        }
        inner.push_back(std::move(ring));
    }
fprintf(stderr,"lat %g\n",double(clock())/CLOCKS_PER_SEC);
    Sides sides(1.0e-7 * std::max(size, 1.0e-9));
    BRep_Builder builder;
    TopoDS_Shell shell;
    builder.MakeShell(shell);
    bool isSound = true;
    const auto face = [&](const Corners& corners, const std::vector<Triangle>& windows) {
        Vec3 middle{}, normal{};
        for (std::size_t i = 0; i < corners.size(); ++i) {
            middle = middle + corners[i] * (1.0 / static_cast<double>(corners.size()));
            normal = normal + Cross(corners[i], corners[(i + 1) % corners.size()]);
        }
        if (Length(normal) < 1.0e-12 * size * size) {
            isSound = false;
            return;
        }
        normal = Unit(normal);
        const TopoDS_Wire ring = sides.Ring(corners);
        if (ring.IsNull()) {
            isSound = false;
            return;
        }
        BRepBuilderAPI_MakeFace make(gp_Pln(gp_Pnt(middle.x, middle.y, middle.z), gp_Dir(normal.x, normal.y, normal.z)), ring, true);
        for (const auto& window : windows) { // The other way round than the face itself
            const TopoDS_Wire hole = sides.Ring({window[2], window[1], window[0]});
            if (hole.IsNull()) {
                isSound = false;
                return;
            }
            make.Add(hole);
        }
        if (!make.IsDone()) {
            isSound = false;
            return;
        }
        builder.Add(shell, make.Face());
    };
    const auto isFlat = [&](const Corners& q) {
        const Vec3 normal = Unit(Cross(q[1] - q[0], q[2] - q[0]));
        return std::abs(Dot(q[3] - q[0], normal)) < 1.0e-7 * size;
    };
    for (std::size_t s = 0; s + 1 < outer.size(); ++s) {
        for (std::size_t k = 0; k < 4; ++k) {
            const std::size_t next = (k + 1) % 4;
            // Around one side of a bay, and the same on the inside
            const Corners out{outer[s][k], outer[s][next], outer[s + 1][next], outer[s + 1][k]};
            const Corners in{inner[s][k], inner[s][next], inner[s + 1][next], inner[s + 1][k]};
            // The bar at an angle goes one way and then the other, like a zigzag.
            const std::size_t first = (s + k) % 2 == 0 ? 0 : 1;
            const std::array<std::array<std::size_t, 3>, 2> halves{{{first, first + 1, (first + 2) % 4}, {first, (first + 2) % 4, (first + 3) % 4}}};
            std::vector<Triangle> outWindows, inWindows;
            for (const auto& half : halves) {
                const Triangle outside{out[half[0]], out[half[1]], out[half[2]]}, inside{in[half[0]], in[half[1]], in[half[2]]};
                const double room = std::min(InnerRadius(outside), InnerRadius(inside));
                if (bar > 0.7 * room) { // Too small for a window
                    continue;
                }
                const Triangle a = Inset(outside, bar / room), b = Inset(inside, bar / room);
                outWindows.push_back(a);
                inWindows.push_back(b);
                for (std::size_t e = 0; e < 3; ++e) { // The walls of the window
                    const std::size_t f = (e + 1) % 3;
                    face({a[e], b[e], a[f]}, {});
                    face({a[f], b[e], b[f]}, {});
                }
            }
            const auto skin = [&](const Corners& q, const std::vector<Triangle>& windows) {
                if (isFlat(q) && windows.size() != 1) {
                    face(q, windows);
                    return;
                }
                std::size_t window = 0;
                for (const auto& half : halves) {
                    const Triangle t{q[half[0]], q[half[1]], q[half[2]]};
                    const bool hasWindow = bar <= 0.7 * std::min(InnerRadius({out[half[0]], out[half[1]], out[half[2]]}), InnerRadius({in[half[0]], in[half[1]], in[half[2]]}));
                    face({t.begin(), t.end()}, hasWindow ? std::vector<Triangle>{windows[window++]} : std::vector<Triangle>{});
                }
            };
            skin(out, outWindows);
            skin(in, inWindows);
        }
    }
    for (const std::size_t s : {std::size_t{0}, outer.size() - 1}) { // The ends of the walls
        for (std::size_t k = 0; k < 4; ++k) {
            const std::size_t next = (k + 1) % 4;
            face({outer[s][k], outer[s][next], inner[s][next], inner[s][k]}, {});
        }
    }
    if (!isSound) {
        return {};
    }
fprintf(stderr,"lat %g\n",double(clock())/CLOCKS_PER_SEC);
    ShapeFix_Shell fix(shell); // Turns the faces so that they all look out of the walls.
    fix.Perform();
fprintf(stderr,"lat %g\n",double(clock())/CLOCKS_PER_SEC);
    BRepBuilderAPI_MakeSolid make(fix.Shell());
    if (!make.IsDone()) {
        return {};
    }
    TopoDS_Shape solid = make.Solid();
    GProp_GProps properties;
    BRepGProp::VolumeProperties(solid, properties);
    if (properties.Mass() < 0.0) {
        solid.Reverse();
    }
fprintf(stderr,"lat %g\n",double(clock())/CLOCKS_PER_SEC);
    const bool v = BRepCheck_Analyzer(solid).IsValid();
fprintf(stderr,"lat %g\n",double(clock())/CLOCKS_PER_SEC);
    return v ? solid : TopoDS_Shape();
}

} // namespace spark3d::connect
