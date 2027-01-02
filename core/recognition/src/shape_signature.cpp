#include "spark3d/recognition/shape_signature.hpp"

#include "geometry.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepAdaptor_Surface.hxx>
#include <BRepBuilderAPI_Copy.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <Poly_Triangulation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <math_Jacobi.hxx>
#include <math_Matrix.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <locale>
#include <numeric>
#include <optional>
#include <random>
#include <sstream>
#include <vector>

namespace spark3d::recognition {

namespace {

constexpr std::string_view kFormat = "shape1"; // Another number when the same shape gets another description
constexpr int kPairs = 60000;
constexpr double kReach = 2.6; // Of the histogram, in average distances

struct Triangle {
    gp_XYZ a;
    gp_XYZ b;
    gp_XYZ c;
};

std::size_t KindOf(const TopoDS_Face& face) {
    switch (BRepAdaptor_Surface(face, false).GetType()) {
    case GeomAbs_Plane: return 0;
    case GeomAbs_Cylinder: return 1;
    case GeomAbs_Cone: return 2;
    case GeomAbs_Sphere: return 3;
    case GeomAbs_Torus: return 4;
    default: return 5;
    }
}

template <std::size_t N>
double Difference(const std::array<double, N>& a, const std::array<double, N>& b) {
    double sum = 0.0;
    for (std::size_t i = 0; i < N; ++i) {
        sum += std::abs(a[i] - b[i]);
    }
    return sum / 2.0; // 1 when they have nothing in common
}

} // namespace

namespace {

std::string MeasureSpread(const std::vector<Triangle>& triangles, const std::vector<double>& upTo, double total, ShapeSignature& out) {
    // The spread around the center, from the middles and corners of the triangles (exact for a flat one).
    gp_XYZ center(0.0, 0.0, 0.0);
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        const double area = upTo[i] - (i == 0 ? 0.0 : upTo[i - 1]);
        center += (triangles[i].a + triangles[i].b + triangles[i].c) * (area / 3.0 / total);
    }
    math_Matrix around(1, 3, 1, 3, 0.0);
    for (std::size_t i = 0; i < triangles.size(); ++i) {
        const double area = upTo[i] - (i == 0 ? 0.0 : upTo[i - 1]);
        const Triangle& t = triangles[i];
        for (const gp_XYZ& middle : {(t.a + t.b) / 2.0, (t.b + t.c) / 2.0, (t.c + t.a) / 2.0}) {
            const gp_XYZ d = middle - center;
            for (int row = 1; row <= 3; ++row) {
                for (int column = 1; column <= 3; ++column) {
                    around(row, column) += d.Coord(row) * d.Coord(column) * area / 3.0 / total;
                }
            }
        }
    }
    const math_Jacobi solved(around);
    if (!solved.IsDone()) {
        return "The shape cannot be described";
    }
    out.spread = {std::max(0.0, solved.Value(1)), std::max(0.0, solved.Value(2)), std::max(0.0, solved.Value(3))};
    std::sort(out.spread.begin(), out.spread.end());
    const double spread = std::accumulate(out.spread.begin(), out.spread.end(), 0.0);
    for (double& part : out.spread) {
        part /= spread;
    }
    return {};
}

kernel::Result<ShapeSignature> MeasureDistances(std::vector<double>& upTo, double total, const std::vector<Triangle>& triangles,
                                                ShapeSignature& out) {
    using Out = kernel::Result<ShapeSignature>;
    // Distances between random points. Always the same ones, so that the same shape gives the same numbers.
    std::mt19937 random(20260523U);
    const auto fraction = [&random]() { return static_cast<double>(random()) / 4294967296.0; };
    const auto point = [&]() {
        const auto found = std::upper_bound(upTo.begin(), upTo.end(), fraction() * total);
        const Triangle& t = triangles[static_cast<std::size_t>(std::min(found - upTo.begin(), static_cast<std::ptrdiff_t>(upTo.size()) - 1))];
        const double root = std::sqrt(fraction());
        const double along = fraction();
        return t.a * (1.0 - root) + t.b * (root * (1.0 - along)) + t.c * (root * along);
    };
    std::vector<double> distances(static_cast<std::size_t>(kPairs));
    for (double& distance : distances) {
        const gp_XYZ from = point();
        distance = (point() - from).Modulus();
    }
    const double average = std::accumulate(distances.begin(), distances.end(), 0.0) / kPairs;
    for (const double distance : distances) {
        const auto bin = static_cast<std::size_t>(distance / average / kReach * static_cast<double>(out.distances.size()));
        out.distances[std::min(bin, out.distances.size() - 1)] += 1.0 / kPairs;
    }
    return Out::Success(out);
}

} // namespace

kernel::Result<ShapeSignature> DescribeShape(const kernel::Shape& shape) {
    using Out = kernel::Result<ShapeSignature>;
    const TopoDS_Shape& source = kernel::OcctShape(shape);
    if (source.IsNull()) {
        return Out::Failure("The shape is empty");
    }
    try {
        // Meshing writes to the shape, and others may use this one.
        const TopoDS_Shape copy = BRepBuilderAPI_Copy(source, true, false).Shape();
        const double size = SizeOf(copy);
        const BRepMesh_IncrementalMesh mesher(copy, std::max(1.0e-4, size / 500.0), false, 0.3, false);

        ShapeSignature out;
        std::vector<Triangle> triangles;
        std::vector<double> upTo; // The area of the triangles so far
        double total = 0.0;
        for (TopExp_Explorer it(copy, TopAbs_FACE); it.More(); it.Next()) {
            const TopoDS_Face& face = TopoDS::Face(it.Current());
            TopLoc_Location location;
            const auto mesh = BRep_Tool::Triangulation(face, location);
            if (mesh.IsNull()) {
                continue;
            }
            const gp_Trsf placed = location.Transformation();
            const double before = total;
            for (int i = 1; i <= mesh->NbTriangles(); ++i) {
                int a = 0;
                int b = 0;
                int c = 0;
                mesh->Triangle(i).Get(a, b, c);
                const Triangle t{mesh->Node(a).Transformed(placed).XYZ(), mesh->Node(b).Transformed(placed).XYZ(),
                                 mesh->Node(c).Transformed(placed).XYZ()};
                const double area = (t.b - t.a).CrossMagnitude(t.c - t.a) / 2.0;
                if (area > 0.0) {
                    total += area;
                    triangles.push_back(t);
                    upTo.push_back(total);
                }
            }
            out.kinds[KindOf(face)] += total - before;
        }
        if (triangles.empty() || !std::isfinite(total)) {
            return Out::Failure("The shape has no faces");
        }
        out.area = total;
        for (double& part : out.kinds) {
            part /= total;
        }
        const bool isSolid = TopExp_Explorer(copy, TopAbs_SOLID).More();
        out.volume = isSolid ? std::abs(VolumeOf(copy)) : 0.0;

        if (const std::string problem = MeasureSpread(triangles, upTo, total, out); !problem.empty()) {
            return Out::Failure(problem);
        }

        return MeasureDistances(upTo, total, triangles, out);
    } catch (const Standard_Failure& failure) {
        return Out::Failure(std::string("The shape cannot be described: ") + failure.what());
    }
}

double Similarity(const ShapeSignature& a, const ShapeSignature& b) {
    if ((a.volume > 0.0) != (b.volume > 0.0)) {
        return 0.0; // A solid and a surface
    }
    // Small differences come from the triangles and the chosen points.
    const double distances = std::max(0.0, 1.0 - 1.5 * std::max(0.0, Difference(a.distances, b.distances) - 0.015));
    const double spread = std::max(0.0, 1.0 - 1.5 * std::max(0.0, Difference(a.spread, b.spread) - 0.002));
    const double kinds = 1.0 - 0.3 * Difference(a.kinds, b.kinds);
    double fullness = 1.0; // Whether both fill their surface with as much material
    if (a.volume > 0.0) {
        const double first = std::cbrt(a.volume) / std::sqrt(a.area);
        const double second = std::cbrt(b.volume) / std::sqrt(b.area);
        fullness = std::min(1.0, std::min(first, second) / std::max(first, second) + 0.001);
    }
    return std::clamp(distances * spread * kinds * fullness, 0.0, 1.0);
}

double SizeRatio(const ShapeSignature& a, const ShapeSignature& b) {
    if (a.volume > 0.0 && b.volume > 0.0) {
        return std::cbrt(b.volume / a.volume);
    }
    return a.area > 0.0 ? std::sqrt(b.area / a.area) : 1.0;
}

std::string ToText(const ShapeSignature& signature) {
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out.precision(7);
    out << kFormat << ' ' << signature.volume << ' ' << signature.area;
    const auto add = [&out](const auto& values) {
        for (const double value : values) {
            out << ' ' << value;
        }
    };
    add(signature.spread);
    add(signature.kinds);
    add(signature.distances);
    return out.str();
}

std::optional<ShapeSignature> SignatureFrom(std::string_view text) {
    if (text.size() > 4000) {
        return std::nullopt;
    }
    std::istringstream in{std::string(text)};
    in.imbue(std::locale::classic());
    std::string format;
    in >> format;
    if (format != kFormat) {
        return std::nullopt;
    }
    ShapeSignature out;
    bool isGood = true;
    const auto read = [&](double& value) { isGood = isGood && in >> value && std::isfinite(value) && value >= 0.0; };
    read(out.volume);
    read(out.area);
    const auto readAll = [&](auto& values) {
        double sum = 0.0;
        for (double& value : values) {
            read(value);
            sum += value;
        }
        isGood = isGood && std::abs(sum - 1.0) < 0.01;
    };
    readAll(out.spread);
    readAll(out.kinds);
    readAll(out.distances);
    return isGood && out.area > 0.0 ? std::optional(out) : std::nullopt;
}

} // namespace spark3d::recognition
