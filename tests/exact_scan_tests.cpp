// Exact surfaces from the regions of a scan: sizes, common directions and common axes.
#include "scan_test_parts.hpp"
#include "spark3d/scan/exact.hpp"
#include "spark3d/scan/regions.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <memory>
#include <numbers>
#include <vector>

namespace {

using namespace spark3d;
using kernel::Axis3;
using kernel::KernelAdapter;
using kernel::Shape;
using kernel::Vec3;
using scan::ExactOptions;
using scan::ExactSurface;
using scan::FittedShape;
using scan::RegionKind;
using scan::Regions;
using scan::ScanMesh;

constexpr double kNoise = 0.05;

double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
Vec3 Minus(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
double Norm(const Vec3& v) { return std::sqrt(Dot(v, v)); }

FittedShape Made(RegionKind kind, Vec3 origin, Vec3 axis, double radius = 0.0, double tube = 0.0, double halfAngle = 0.0) {
    FittedShape shape;
    shape.kind = kind;
    shape.origin = origin;
    shape.axis = axis;
    shape.radius = radius;
    shape.tubeRadius = tube;
    shape.halfAngle = halfAngle;
    return shape;
}

/// A block of 60 x 40 x 20 with a hole of 16, a wider hole of 24 and 6 deep on the same axis, a hole of 9.9
/// with a sunk edge of 90 degrees, a hollow for a ball of 12, and a ring groove around it.
enum Face { Bottom, Top, Front, Back, Left, Right, Bore, Counterbore, Ledge, Small, Sunk, Ball, Ring };
std::vector<FittedShape> Truth() {
    const auto plane = [](Vec3 at, Vec3 out) { return Made(RegionKind::Plane, at, out); };
    const Vec3 up{0, 0, 1};
    return {plane({30, 20, 0}, {0, 0, -1}), plane({30, 20, 20}, up), plane({30, 0, 10}, {0, -1, 0}), plane({30, 40, 10}, {0, 1, 0}),
            plane({0, 20, 10}, {-1, 0, 0}), plane({60, 20, 10}, {1, 0, 0}), Made(RegionKind::Cylinder, {20, 20, 0}, up, 8.0),
            Made(RegionKind::Cylinder, {20, 20, 14}, up, 12.0), plane({20, 20, 14}, up), Made(RegionKind::Cylinder, {40, 9, 0}, up, 4.95),
            Made(RegionKind::Cone, {40, 9, 12.05}, up, 0.0, 0.0, 0.25 * std::numbers::pi), Made(RegionKind::Ball, {48, 27, 20}, up, 6.0),
            Made(RegionKind::Ring, {48, 27, 20}, up, 9.0, 1.5)};
}

Shape Part() {
    Shape part = KernelAdapter::MakeBox(60, 40, 20).value;
    const auto cut = [&part](const kernel::Result<Shape>& tool, Vec3 to) {
        const auto placed = kernel::TranslateShape(tool.value, to);
        const auto next = KernelAdapter::Boolean(part, placed.value, kernel::BooleanOp::Cut);
        ASSERT_TRUE(next.ok) << next.error;
        part = next.value;
    };
    cut(KernelAdapter::MakeCylinder(8.0, 30), {20, 20, -5});
    cut(KernelAdapter::MakeCylinder(12.0, 10), {20, 20, 14});
    cut(KernelAdapter::MakeCylinder(4.95, 30), {40, 9, -5});
    cut(KernelAdapter::MakeCone(0.0, 10.0, 10.0), {40, 9, 12.05});
    cut(KernelAdapter::MakeSphere(6.0), {48, 27, 20});
    cut(KernelAdapter::MakeTorus(9.0, 1.5), {48, 27, 20});
    return part;
}

/// The part somewhere else, turned around an axis through the origin and moved.
struct Place {
    Vec3 axis{0, 0, 1};
    double degrees = 0.0;
    Vec3 shift{};

    [[nodiscard]] Vec3 Turned(const Vec3& v) const {
        const double a = degrees * std::numbers::pi / 180.0, c = std::cos(a), s = std::sin(a), along = Dot(axis, v) * (1.0 - c);
        const Vec3 side = Cross(axis, v);
        return {v.x * c + side.x * s + axis.x * along, v.y * c + side.y * s + axis.y * along, v.z * c + side.z * s + axis.z * along};
    }
    [[nodiscard]] Vec3 Moved(const Vec3& v) const {
        const Vec3 t = Turned(v);
        return {t.x + shift.x, t.y + shift.y, t.z + shift.z};
    }
};

/// A scan of the part, divided the way it was made, so that these tests don't depend on Find.
struct Scan {
    std::unique_ptr<ScanMesh> mesh;
    Regions regions;
    std::vector<FittedShape> truth;

    explicit Scan(const Place& place = {}, double noise = kNoise) : truth(Truth()) {
        static const auto kPart = test::Scanned(Part(), 0.7, 0.0);
        auto points = kPart;
        std::vector<int> of;
        for (const auto& c : points.corners) {
            const auto &p = points.points[c[0]], &q = points.points[c[1]], &r = points.points[c[2]];
            const Vec3 middle{(p.x + q.x + r.x) / 3.0, (p.y + q.y + r.y) / 3.0, (p.z + q.z + r.z) / 3.0};
            const Vec3 across = Cross(Minus(q, p), Minus(r, p));
            const Vec3 normal{across.x / Norm(across), across.y / Norm(across), across.z / Norm(across)};
            double least = std::numeric_limits<double>::max();
            int best = 0;
            for (std::size_t i = 0; i < truth.size(); ++i) {
                const double off = std::abs(truth[i].Distance(middle));
                const Vec3 ahead{middle.x + 1.0e-3 * normal.x, middle.y + 1.0e-3 * normal.y, middle.z + 1.0e-3 * normal.z};
                const double turn = 1.0 - std::abs(truth[i].Distance(ahead) - truth[i].Distance(middle)) / 1.0e-3;
                const bool isInside = i != Ledge || std::hypot(middle.x - 20, middle.y - 20) < 12.5;
                if (const double bad = off + 0.2 * turn; isInside && bad < least) {
                    least = bad;
                    best = static_cast<int>(i);
                }
            }
            of.push_back(best);
        }
        test::Scatter(points, noise / std::sqrt(3.0)); // About `noise` in all three directions together
        for (auto& p : points.points) {
            p = place.Moved(p);
        }
        for (auto& shape : truth) {
            shape.origin = place.Moved(shape.origin);
            shape.axis = place.Turned(shape.axis);
        }
        mesh = std::make_unique<ScanMesh>(points);
        std::vector<std::optional<RegionKind>> kinds;
        for (const auto& shape : truth) {
            kinds.emplace_back(shape.kind);
        }
        regions = mesh->Fit(of, kinds);
    }
};

const Scan& Straight() {
    static const Scan scan;
    return scan;
}
/// As a scanner sees the part: anywhere, at any angle
const Scan& Askew() {
    static const Scan scan({{0.6, 0.0, 0.8}, 37.0, {113.7, -41.3, 262.9}});
    return scan;
}

double Angle(const Vec3& a, const Vec3& b) { return std::atan2(Norm(Cross(a, b)), std::abs(Dot(a, b))); }
double Off(const Vec3& point, const FittedShape& axis) { return Norm(Cross(Minus(point, axis.origin), axis.axis)); }

TEST(ExactScanTest, MeasuresFarFinerThanTheScatter) {
    for (const Scan* scan : {&Straight(), &Askew()}) {
        ASSERT_EQ(scan->regions.regions.size(), scan->truth.size());
        for (std::size_t i = 0; i < scan->truth.size(); ++i) {
            SCOPED_TRACE(i);
            const auto& got = scan->regions.regions[i].shape;
            const auto& truth = scan->truth[i];
            ASSERT_EQ(got.kind, truth.kind);
            // The limits hold for other random errors of the same size too, which came up to 0.13 for flat and round faces.
            // Half a ball leaves its radius less certain, and so does a narrow groove.
            EXPECT_NEAR(got.radius, truth.radius, (i == Ball || i == Ring ? 0.3 : 0.15) * kNoise);
            EXPECT_NEAR(got.tubeRadius, truth.tubeRadius, 0.3 * kNoise);
            if (truth.kind == RegionKind::Plane) {
                EXPECT_NEAR(got.Distance(truth.origin), 0.0, 0.15 * kNoise);
            } else if (truth.kind != RegionKind::Ball && truth.kind != RegionKind::Cone) { // A short cone says little about its axis.
                const double up = i == Bore || i == Small ? 7.0 : i == Counterbore ? 3.0 : 0.0; // The middle of the face
                const Vec3 middle{truth.origin.x + up * truth.axis.x, truth.origin.y + up * truth.axis.y, truth.origin.z + up * truth.axis.z};
                EXPECT_LT(Off(middle, got), (i == Ring ? 0.3 : 0.15) * kNoise);
            }
        }
    }
}

TEST(ExactScanTest, FindsWhatTheDesignerMeant) {
    for (const Scan* scan : {&Straight(), &Askew()}) {
        const auto exact = scan->mesh->Exact(scan->regions, {});
        ASSERT_EQ(exact.size(), scan->truth.size());
        for (std::size_t i = 0; i < exact.size(); ++i) {
            SCOPED_TRACE(i);
            const auto& shape = exact[i].shape;
            const auto& truth = scan->truth[i];
            EXPECT_EQ(exact[i].region, static_cast<int>(i));
            EXPECT_NEAR(shape.radius, truth.radius, 1.0e-9);
            EXPECT_NEAR(shape.tubeRadius, truth.tubeRadius, 1.0e-9);
            EXPECT_NEAR(shape.halfAngle, truth.halfAngle, 1.0e-9);
            EXPECT_LT(exact[i].moved, 0.1);
            if (truth.kind != RegionKind::Ball) {
                EXPECT_LT(Angle(shape.axis, truth.axis), 1.0e-4);
                EXPECT_TRUE(exact[i].isTurned);
            }
            if (truth.kind != RegionKind::Plane) {
                EXPECT_LT(Off(truth.origin, shape), 0.1 * kNoise);
            }
        }
        // Exactly, and not only nearly
        EXPECT_LT(Angle(exact[Top].shape.axis, exact[Bottom].shape.axis), 1.0e-12);
        EXPECT_NEAR(Dot(exact[Top].shape.axis, exact[Front].shape.axis), 0.0, 1.0e-12);
        EXPECT_NEAR(Dot(exact[Left].shape.axis, exact[Front].shape.axis), 0.0, 1.0e-12);
        EXPECT_LT(Off(exact[Bore].shape.origin, exact[Counterbore].shape), 1.0e-9);
        EXPECT_LT(Off(exact[Small].shape.origin, exact[Sunk].shape), 1.0e-9);
        EXPECT_LT(Off(exact[Ball].shape.origin, exact[Ring].shape), 1.0e-9);
        EXPECT_TRUE(exact[Bore].isCentered);
        EXPECT_TRUE(exact[Bore].hollow);
        EXPECT_GT(Off(exact[Bore].shape.origin, exact[Small].shape), 20.0) << "another axis";
    }
}

TEST(ExactScanTest, FollowsTheAxesOfTheModel) {
    const auto exact = Straight().mesh->Exact(Straight().regions, {});
    EXPECT_EQ(exact[Top].shape.axis.z, 1.0);
    EXPECT_EQ(exact[Bore].shape.axis.x, 0.0);
    ExactOptions options;
    options.places = true;
    const auto placed = Straight().mesh->Exact(Straight().regions, options);
    EXPECT_NEAR(placed[Top].shape.origin.z, 20.0, 1.0e-9);
    EXPECT_NEAR(placed[Right].shape.origin.x, 60.0, 1.0e-9);
    EXPECT_NEAR(placed[Ledge].shape.origin.z, 14.0, 1.0e-9);
    for (const Face each : {Bore, Counterbore}) {
        EXPECT_NEAR(placed[each].shape.origin.x, 20.0, 1.0e-9);
        EXPECT_NEAR(placed[each].shape.origin.y, 20.0, 1.0e-9);
    }
    EXPECT_NEAR(placed[Ball].shape.origin.x, 48.0, 1.0e-9);
    EXPECT_NEAR(placed[Ring].shape.origin.y, 27.0, 1.0e-9);
}

TEST(ExactScanTest, KeepsWhatIsNotNearlySo) {
    // A side that leans by one degree is no mistake of the scanner, and neither is a hole of 9.9.
    const auto wedge = KernelAdapter::MakeBox(60, 40, 20);
    const auto turned = kernel::RotateShape(KernelAdapter::MakeBox(80, 80, 40, {-10, -10, 20}).value, Axis3{{0, 0, 20}, {0, 1, 0}}, 1.0);
    const auto part = KernelAdapter::Boolean(wedge.value, turned.value, kernel::BooleanOp::Cut);
    ASSERT_TRUE(part.ok) << part.error;
    const auto points = test::Scanned(part.value, 0.7, 0.02);
    const ScanMesh mesh(points);
    if (!scan::CanFindRegions()) {
        GTEST_SKIP() << "built without CGAL";
    }
    const auto found = mesh.Find({});
    ASSERT_TRUE(found.ok) << found.error;
    int leaning = 0;
    for (const auto& each : mesh.Exact(found.value, {})) {
        if (each.shape.kind == RegionKind::Plane && std::abs(each.shape.axis.z) > 0.9 && each.shape.axis.z > 0.0) {
            leaning += 1;
            EXPECT_NEAR(Angle(each.shape.axis, {0, 0, 1}) * 180.0 / std::numbers::pi, 1.0, 0.02);
            EXPECT_NEAR(each.shape.axis.y, 0.0, 1.0e-12) << "still square to the front";
        }
    }
    EXPECT_EQ(leaning, 1);
}

TEST(ExactScanTest, ANearlyFlatFaceIsNoHugeBall) {
    const auto dome = [](double radius) {
        kernel::Triangles mesh;
        constexpr std::uint32_t kSide = 40;
        for (std::uint32_t y = 0; y <= kSide; ++y) {
            for (std::uint32_t x = 0; x <= kSide; ++x) {
                const double px = 1.5 * x - 30.0, py = 1.5 * y - 30.0;
                mesh.points.push_back({px, py, std::sqrt(radius * radius - px * px - py * py) - radius});
                if (const std::uint32_t at = y * (kSide + 1) + x; x < kSide && y < kSide) {
                    mesh.corners.push_back({at, at + 1, at + kSide + 2});
                    mesh.corners.push_back({at, at + kSide + 2, at + kSide + 1});
                }
            }
        }
        const ScanMesh scan(mesh);
        const auto regions = scan.Fit(std::vector<int>(mesh.corners.size(), 0), {RegionKind::Ball});
        return regions.regions.at(0).shape;
    };
    EXPECT_EQ(dome(65000.0).kind, RegionKind::Plane) << "it bends by 0.01 mm over 85 mm";
    const auto real = dome(400.0);
    EXPECT_EQ(real.kind, RegionKind::Ball);
    EXPECT_NEAR(real.radius, 400.0, 0.1);
}

TEST(ExactScanTest, KeepsAHoleThatIsNotQuiteRoundInSize) {
    // 16.4 is not 16.5, although single points of the scan are farther off than that.
    const auto tool = kernel::TranslateShape(KernelAdapter::MakeCylinder(8.2, 30).value, {30, 20, -5});
    const auto part = KernelAdapter::Boolean(KernelAdapter::MakeBox(60, 40, 20).value, tool.value, kernel::BooleanOp::Cut);
    ASSERT_TRUE(part.ok) << part.error;
    if (!scan::CanFindRegions()) {
        GTEST_SKIP() << "built without CGAL";
    }
    const ScanMesh mesh(test::Scanned(part.value, 0.8, kNoise));
    const auto found = mesh.Find({});
    ASSERT_TRUE(found.ok) << found.error;
    int holes = 0;
    for (const auto& each : mesh.Exact(found.value, {})) {
        if (each.shape.kind == RegionKind::Cylinder) {
            holes += 1;
            EXPECT_NEAR(2.0 * each.shape.radius, 16.4, 1.0e-6);
        }
    }
    EXPECT_EQ(holes, 1);
}

TEST(ExactScanTest, TakesTypedSizesAndLeavesTheRestAlone) {
    ExactOptions options;
    options.directions = options.axes = options.sizes = false;
    const auto exact = Askew().mesh->Exact(Askew().regions, options, {{Bore, 8.5, {}, {}}, {Sunk, {}, {}, 0.7}});
    EXPECT_EQ(exact[Bore].shape.radius, 8.5);
    EXPECT_NEAR(exact[Bore].moved, 0.5, 0.01);
    EXPECT_LT(Off(exact[Bore].shape.origin, exact[Bore].measured), 1.0e-9) << "only the size changes";
    EXPECT_EQ(exact[Sunk].shape.halfAngle, 0.7);
    EXPECT_NEAR(exact[Small].moved, 0.0, 1.0e-4);
    EXPECT_FALSE(exact[Small].isTurned || exact[Small].isCentered || exact[Small].isRounded);
}

TEST(ExactScanTest, CoversTheRegions) {
    const auto exact = Askew().mesh->Exact(Askew().regions, {});
    const auto& top = exact[Top];
    EXPECT_NEAR(std::max(top.u1, top.v1), 30.0, 0.15);
    EXPECT_NEAR(std::min(top.u1, top.v1), 20.0, 0.15);
    const auto& bore = exact[Bore];
    EXPECT_NEAR(bore.v1 - bore.v0, 14.0, 0.3);
    EXPECT_EQ(bore.u1 - bore.u0, 360.0);
    const auto& sunk = exact[Sunk];
    EXPECT_NEAR(sunk.v1, 7.95, 0.3);
    EXPECT_NEAR(sunk.v0, 4.95, 0.3);
    EXPECT_NEAR(exact[Ball].v0, 0.0, 3.0) << "the lower half";
    EXPECT_EQ(exact[Ball].v1, 90.0);
    EXPECT_NEAR(exact[Ring].v1 - exact[Ring].v0, 180.0, 12.0) << "the lower half of the tube";
}

} // namespace
