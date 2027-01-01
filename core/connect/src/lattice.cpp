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
#include <map>
#include <numbers>
#include <optional>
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
    explicit Sides(double nearby) : near_(nearby) {}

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

namespace {

/// Makes a wall of bars along stations
class TubeMaking {
public:
    TubeMaking(double bar, const std::vector<std::vector<kernel::Vec3>>& outer, std::vector<Corners>& inner, double size)
        : bar_(bar), outer_(outer), inner_(inner), size_(size) {}

    TopoDS_Shape Run();

private:
    void Face(const Corners& corners, const std::vector<Triangle>& windows);
    bool IsFlat(const Corners& q);
    std::optional<TopoDS_Shape> MakeWalls();

    double bar_;
    const std::vector<std::vector<kernel::Vec3>>& outer_;
    std::vector<Corners>& inner_;
    double size_;
    Sides sides_{1.0e-7 * std::max(size_, 1.0e-9)};
    BRep_Builder builder_;
    TopoDS_Shell shell_;
    bool isSound_ = true;
    TopoDS_Shape solid_;
};

TopoDS_Shape TubeMaking::Run() {
    builder_.MakeShell(shell_);
    if (auto early = MakeWalls()) {
        return std::move(*early);
    }
    return BRepCheck_Analyzer(solid_).IsValid() ? solid_ : TopoDS_Shape();
}

void TubeMaking::Face(const Corners& corners, const std::vector<Triangle>& windows) {
    Vec3 middle{};
    Vec3 normal{};
    for (std::size_t i = 0; i < corners.size(); ++i) {
        middle = middle + corners[i] * (1.0 / static_cast<double>(corners.size()));
        normal = normal + Cross(corners[i], corners[(i + 1) % corners.size()]);
    }
    if (Length(normal) < 1.0e-12 * size_ * size_) {
        isSound_ = false;
        return;
    }
    normal = Unit(normal);
    const TopoDS_Wire ring = sides_.Ring(corners);
    if (ring.IsNull()) {
        isSound_ = false;
        return;
    }
    BRepBuilderAPI_MakeFace make(gp_Pln(gp_Pnt(middle.x, middle.y, middle.z), gp_Dir(normal.x, normal.y, normal.z)), ring, true);
    for (const auto& window : windows) { // The other way round than the face itself
        const TopoDS_Wire hole = sides_.Ring({window[2], window[1], window[0]});
        if (hole.IsNull()) {
            isSound_ = false;
            return;
        }
        make.Add(hole);
    }
    if (!make.IsDone()) {
        isSound_ = false;
        return;
    }
    builder_.Add(shell_, make.Face());
}

bool TubeMaking::IsFlat(const Corners& q) {
    const Vec3 normal = Unit(Cross(q[1] - q[0], q[2] - q[0]));
    return std::abs(Dot(q[3] - q[0], normal)) < 1.0e-7 * size_;
}

std::optional<TopoDS_Shape> TubeMaking::MakeWalls() {
    for (std::size_t s = 0; s + 1 < outer_.size(); ++s) {
        for (std::size_t k = 0; k < 4; ++k) {
            const std::size_t next = (k + 1) % 4;
            // Around one side of a bay, and the same on the inside
            const Corners out{outer_[s][k], outer_[s][next], outer_[s + 1][next], outer_[s + 1][k]};
            const Corners in{inner_[s][k], inner_[s][next], inner_[s + 1][next], inner_[s + 1][k]};
            // The bar at an angle goes one way and then the other, like a zigzag.
            const std::size_t first = (s + k) % 2 == 0 ? 0 : 1;
            const std::array<std::array<std::size_t, 3>, 2> halves{{{first, first + 1, (first + 2) % 4}, {first, (first + 2) % 4, (first + 3) % 4}}};
            std::vector<Triangle> outWindows;
            std::vector<Triangle> inWindows;
            for (const auto& half : halves) {
                const Triangle outside{out[half[0]], out[half[1]], out[half[2]]};
                const Triangle inside{in[half[0]], in[half[1]], in[half[2]]};
                const double room = std::min(InnerRadius(outside), InnerRadius(inside));
                if (bar_ > 0.7 * room) { // Too small for a window
                    continue;
                }
                const Triangle a = Inset(outside, bar_ / room);
                const Triangle b = Inset(inside, bar_ / room);
                outWindows.push_back(a);
                inWindows.push_back(b);
                for (std::size_t e = 0; e < 3; ++e) { // The walls of the window
                    const std::size_t f = (e + 1) % 3;
                    Face({a[e], b[e], a[f]}, {});
                    Face({a[f], b[e], b[f]}, {});
                }
            }
            const auto skin = [&](const Corners& q, const std::vector<Triangle>& windows) {
                if (IsFlat(q) && windows.size() != 1) {
                    Face(q, windows);
                    return;
                }
                std::size_t window = 0;
                for (const auto& half : halves) {
                    const Triangle t{q[half[0]], q[half[1]], q[half[2]]};
                    const bool hasWindow = bar_ <= 0.7 * std::min(InnerRadius({out[half[0]], out[half[1]], out[half[2]]}),
                                                                  InnerRadius({in[half[0]], in[half[1]], in[half[2]]}));
                    Face({t.begin(), t.end()}, hasWindow ? std::vector<Triangle>{windows[window++]} : std::vector<Triangle>{});
                }
            };
            skin(out, outWindows);
            skin(in, inWindows);
        }
    }
    for (const std::size_t s : {std::size_t{0}, outer_.size() - 1}) { // The ends of the walls
        for (std::size_t k = 0; k < 4; ++k) {
            const std::size_t next = (k + 1) % 4;
            Face({outer_[s][k], outer_[s][next], inner_[s][next], inner_[s][k]}, {});
        }
    }
    if (!isSound_) {
        return TopoDS_Shape();
    }
    ShapeFix_Shell fix(shell_); // Turns the faces so that they all look out of the walls.
    fix.Perform();
    BRepBuilderAPI_MakeSolid make(fix.Shell());
    if (!make.IsDone()) {
        return TopoDS_Shape();
    }
    solid_ = make.Solid();
    GProp_GProps properties;
    BRepGProp::VolumeProperties(solid_, properties);
    if (properties.Mass() < 0.0) {
        solid_.Reverse();
    }
    return std::nullopt;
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
            const double distant = std::max(Length(from), 1.0e-12);
            size = std::max(size, distant);
            ring.push_back(stations.frames[s].at + from * std::max(0.4, 1.0 - thick * std::numbers::sqrt2 / distant));
        }
        inner.push_back(std::move(ring));
    }
    return TubeMaking(bar, outer, inner, size).Run();
}

} // namespace spark3d::connect
