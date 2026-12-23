#include "shading.hpp"

#include "vec.hpp"

#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <cmath>
#include <limits>

namespace spark3d::drawing {

using namespace detail;

namespace {

/// A corner of a triangle: its place in the picture, how close it is, and how bright.
struct Corner {
    double x;
    double y;
    double near;
    double light;
};

/// Colors pixels, and keeps for each one what is closest to the viewer.
class Canvas {
public:
    Canvas(int width, int height)
        : near_(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), std::numeric_limits<float>::lowest()) {
        out.width = width;
        out.height = height;
        out.pixels.resize(near_.size() * 4U);
    }

    void Triangle(const Corner& a, const Corner& b, const Corner& c, const std::array<double, 3>& color) {
        const double area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (std::abs(area) < 1.0e-12) {
            return;
        }
        const int left = std::max(0, static_cast<int>(std::floor(std::min({a.x, b.x, c.x}))));
        const int right = std::min(out.width - 1, static_cast<int>(std::ceil(std::max({a.x, b.x, c.x}))));
        const int top = std::max(0, static_cast<int>(std::floor(std::min({a.y, b.y, c.y}))));
        const int bottom = std::min(out.height - 1, static_cast<int>(std::ceil(std::max({a.y, b.y, c.y}))));
        for (int row = top; row <= bottom; ++row) {
            for (int column = left; column <= right; ++column) {
                const double x = column + 0.5;
                const double y = row + 0.5;
                const double one = ((b.x - x) * (c.y - y) - (b.y - y) * (c.x - x)) / area;
                const double two = ((c.x - x) * (a.y - y) - (c.y - y) * (a.x - x)) / area;
                const double three = 1.0 - one - two;
                constexpr double kEdge = -1.0e-9; // Neighbors share the pixels on their edge, so that no gap stays.
                if (one < kEdge || two < kEdge || three < kEdge) {
                    continue;
                }
                const std::size_t at = static_cast<std::size_t>(row) * static_cast<std::size_t>(out.width) + static_cast<std::size_t>(column);
                const auto near = static_cast<float>(one * a.near + two * b.near + three * c.near);
                if (near <= near_[at]) {
                    continue;
                }
                near_[at] = near;
                const double light = one * a.light + two * b.light + three * c.light;
                for (std::size_t i = 0; i < 3; ++i) {
                    out.pixels[4 * at + i] = static_cast<std::uint8_t>(std::lround(255.0 * std::clamp(color[i] * light, 0.0, 1.0)));
                }
                out.pixels[4 * at + 3] = 255;
            }
        }
    }

    Raster out;

private:
    std::vector<float> near_;
};

} // namespace

Raster Shade(const std::vector<ShadedShape>& shapes, const View& view, const ViewGeometry& geometry) {
    const Vec2 size = Sub(geometry.high, geometry.low);
    const double largest = std::max(size.u, size.v) * view.scale;
    if (!(size.u > 0.0) || !(size.v > 0.0)) {
        return {};
    }
    constexpr double kPerMm = 8.0; // About 200 dots per inch
    constexpr double kMost = 2400.0;
    const double fine = std::min(kPerMm, kMost / largest) * view.scale; // Pixels for a mm of the model
    const auto pixels = [](double length) { return std::max(1, static_cast<int>(std::ceil(length))); };
    Canvas canvas(pixels(size.u * fine), pixels(size.v * fine));
    const double alongU = canvas.out.width / size.u;
    const double alongV = canvas.out.height / size.v;

    const Vec3 toward = TowardViewer(view.frame);
    const Vec3 light = Unit(Add(toward, Add(Mul(view.frame.right, -0.35), Mul(view.frame.up, 0.55))));
    for (const auto& [shape, color] : shapes) {
        try {
            const BRepMesh_IncrementalMesh mesh(shape, std::max(0.25 / fine, 1.0e-3), false, 0.2, true);
            for (TopExp_Explorer it(shape, TopAbs_FACE); it.More(); it.Next()) {
                TopLoc_Location location;
                const auto triangles = BRep_Tool::Triangulation(TopoDS::Face(it.Current()), location);
                if (triangles.IsNull()) {
                    continue;
                }
                if (!triangles->HasNormals()) {
                    triangles->ComputeNormals();
                }
                const gp_Trsf move = location.Transformation();
                std::vector<Corner> corners;
                corners.reserve(static_cast<std::size_t>(triangles->NbNodes()));
                for (int i = 1; i <= triangles->NbNodes(); ++i) {
                    const gp_Pnt p = triangles->Node(i).Transformed(move);
                    const gp_Dir n = triangles->Normal(i).Transformed(move);
                    const Vec3 at{p.X(), p.Y(), p.Z()};
                    Vec3 normal{n.X(), n.Y(), n.Z()};
                    if (Dot(normal, toward) < 0.0) { // Whichever side is seen is lit.
                        normal = Mul(normal, -1.0);
                    }
                    const Vec2 flat = Project(view.frame, at);
                    corners.push_back({(flat.u - geometry.low.u) * alongU, (geometry.high.v - flat.v) * alongV, Dot(at, toward),
                                       0.45 + 0.75 * std::max(0.0, Dot(normal, light))});
                }
                for (int i = 1; i <= triangles->NbTriangles(); ++i) {
                    int a = 0;
                    int b = 0;
                    int c = 0;
                    triangles->Triangle(i).Get(a, b, c);
                    canvas.Triangle(corners[static_cast<std::size_t>(a - 1)], corners[static_cast<std::size_t>(b - 1)],
                                    corners[static_cast<std::size_t>(c - 1)], color);
                }
            }
        } catch (const Standard_Failure&) {
            continue; // Its lines are still there.
        }
    }

    Raster& whole = canvas.out;
    if (!geometry.clips.empty()) {
        for (int row = 0; row < whole.height; ++row) {
            for (int column = 0; column < whole.width; ++column) {
                const Vec2 at{geometry.low.u + (column + 0.5) / alongU, geometry.high.v - (row + 0.5) / alongV};
                if (std::any_of(geometry.clips.begin(), geometry.clips.end(), [&](const Region& clip) { return !clip.Contains(at); })) {
                    whole.pixels[4U * (static_cast<std::size_t>(row) * static_cast<std::size_t>(whole.width) + static_cast<std::size_t>(column)) + 3U] = 0;
                }
            }
        }
    }
    if (view.breaks.empty()) {
        return std::move(whole);
    }
    // Pushes the parts beside a break together, as the lines of the view are.
    const Vec2 low = ToSheet(view, geometry.low);
    const Vec2 high = ToSheet(view, geometry.high);
    const double perMm = fine / view.scale;
    Raster out;
    out.width = pixels((high.u - low.u) * perMm);
    out.height = pixels((high.v - low.v) * perMm);
    out.pixels.resize(4U * static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height));
    for (int row = 0; row < out.height; ++row) {
        for (int column = 0; column < out.width; ++column) {
            const Vec2 at = FromSheet(view, {low.u + (column + 0.5) * (high.u - low.u) / out.width, high.v - (row + 0.5) * (high.v - low.v) / out.height});
            if (IsLeftOut(view, at)) {
                continue;
            }
            const int x = std::clamp(static_cast<int>((at.u - geometry.low.u) * alongU), 0, whole.width - 1);
            const int y = std::clamp(static_cast<int>((geometry.high.v - at.v) * alongV), 0, whole.height - 1);
            const auto from = whole.pixels.begin() + 4 * (static_cast<std::ptrdiff_t>(y) * whole.width + x);
            std::copy(from, from + 4, out.pixels.begin() + 4 * (static_cast<std::ptrdiff_t>(row) * out.width + column));
        }
    }
    return out;
}

} // namespace spark3d::drawing
