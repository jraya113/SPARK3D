#include "scan_test_parts.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/scan_regions.hpp"
#include "spark3d/scan/deviation.hpp"
#include "spark3d/scan/placing.hpp"
#include "spark3d/scan/regions.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d;
using kernel::KernelAdapter;
using kernel::Triangles;
using kernel::Vec3;
using scan::RegionKind;
using scan::Regions;
using scan::ScanMesh;

constexpr double kError = 0.03;

int Count(const Regions& regions, RegionKind kind) {
    return static_cast<int>(
        std::count_if(regions.regions.begin(), regions.regions.end(), [kind](const auto& each) { return each.shape.kind == kind; }));
}

int First(const Regions& regions, RegionKind kind) {
    const auto found = std::find_if(regions.regions.begin(), regions.regions.end(), [kind](const auto& each) { return each.shape.kind == kind; });
    return found == regions.regions.end() ? -1 : static_cast<int>(found - regions.regions.begin());
}

/// The region of the scan nearest to a place.
int RegionAt(const ScanMesh& mesh, const Regions& regions, const Vec3& place) {
    return regions.of[static_cast<std::size_t>(mesh.TriangleAt(place))];
}

class BlockScanTest : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        mesh_ = std::make_unique<ScanMesh>(test::Scanned(test::BlockWithHole(), 0.9, kError));
        if (scan::CanFindRegions()) {
            auto found = mesh_->Find({});
            ASSERT_TRUE(found.ok) << found.error;
            found_ = std::make_unique<Regions>(std::move(found.value));
        }
    }
    static void TearDownTestSuite() {
        mesh_.reset();
        found_.reset();
    }
    void SetUp() override {
        if (!found_) {
            GTEST_SKIP() << "built without CGAL";
        }
    }
    static std::unique_ptr<ScanMesh> mesh_;
    static std::unique_ptr<Regions> found_;
};
std::unique_ptr<ScanMesh> BlockScanTest::mesh_;
std::unique_ptr<Regions> BlockScanTest::found_;

TEST_F(BlockScanTest, FindsTheSidesAndTheHole) {
    EXPECT_EQ(found_->regions.size(), 7U);
    EXPECT_EQ(Count(*found_, RegionKind::Plane), 6);
    ASSERT_EQ(Count(*found_, RegionKind::Cylinder), 1);
    const auto& hole = found_->regions[static_cast<std::size_t>(First(*found_, RegionKind::Cylinder))];
    EXPECT_NEAR(hole.shape.radius, 8.0, 0.02);
    EXPECT_NEAR(std::abs(hole.shape.axis.z), 1.0, 1.0e-4);
    EXPECT_TRUE(hole.hollow);
    const auto& top = found_->regions[static_cast<std::size_t>(RegionAt(*mesh_, *found_, {5, 5, 20}))];
    EXPECT_NEAR(top.shape.axis.z, 1.0, 1.0e-4) << "out of the material";
    EXPECT_NEAR(top.shape.Distance({5, 5, 21}), 1.0, 0.02);
    EXPECT_NEAR(top.area, 60 * 40 - 64 * std::numbers::pi, 60.0);
    EXPECT_EQ(found_->of.size(), mesh_->Corners().size());
}

TEST_F(BlockScanTest, ASearchCanBeStopped) {
    EXPECT_FALSE(mesh_->Find({}, [](double) { return false; }).ok);
}

TEST_F(BlockScanTest, JoinedSidesHaveNoExactShapeAndSplitAgain) {
    const int top = RegionAt(*mesh_, *found_, {5, 5, 20});
    const int front = RegionAt(*mesh_, *found_, {30, 0, 10});
    ASSERT_NE(top, front);
    const auto joined = mesh_->Join(*found_, {top, front});
    ASSERT_EQ(joined.regions.size(), 6U);
    const int both = RegionAt(*mesh_, joined, {5, 5, 20});
    EXPECT_EQ(both, RegionAt(*mesh_, joined, {30, 0, 10}));
    EXPECT_EQ(both, std::min(top, front));
    EXPECT_EQ(joined.regions[static_cast<std::size_t>(both)].shape.kind, RegionKind::Free);
    EXPECT_EQ(Count(joined, RegionKind::Cylinder), 1) << "the others stay";

    const auto parts = mesh_->Split(joined, both);
    ASSERT_TRUE(parts.ok) << parts.error;
    EXPECT_EQ(parts.value.regions.size(), 7U);
    EXPECT_EQ(Count(parts.value, RegionKind::Plane), 6);

    const auto same = mesh_->Split(*found_, top);
    ASSERT_TRUE(same.ok) << same.error;
    EXPECT_EQ(same.value.regions.size(), 7U) << "a flat side has no parts";
}

TEST_F(BlockScanTest, PaintsANewRegionAndGoesOnWithIt) {
    const auto once = mesh_->Paint(*found_, {10, 10, 20}, 4.0, -1);
    ASSERT_EQ(once.regions.size(), 8U);
    const int patch = RegionAt(*mesh_, once, {10, 10, 20});
    EXPECT_EQ(patch, 7);
    EXPECT_NEAR(once.regions[7].area, 16 * std::numbers::pi, 12.0);
    EXPECT_EQ(once.regions[7].shape.kind, RegionKind::Plane);
    const auto twice = mesh_->Paint(once, {15, 10, 20}, 4.0, patch);
    EXPECT_EQ(twice.regions.size(), 8U);
    EXPECT_GT(twice.regions[7].area, once.regions[7].area + 15.0);
    EXPECT_NE(RegionAt(*mesh_, twice, {10, 10, 0}), 7) << "the back of the block stays as it was";
}

TEST_F(BlockScanTest, TreatsARegionAsAnotherShape) {
    const int hole = First(*found_, RegionKind::Cylinder);
    const auto free = mesh_->Treat(*found_, hole, RegionKind::Free);
    EXPECT_EQ(Count(free, RegionKind::Cylinder), 0);
    EXPECT_EQ(Count(free, RegionKind::Free), 1);
    const auto again = mesh_->Treat(free, hole, std::nullopt);
    ASSERT_EQ(again.regions[static_cast<std::size_t>(hole)].shape.kind, RegionKind::Cylinder);
    EXPECT_NEAR(again.regions[static_cast<std::size_t>(hole)].shape.radius, 8.0, 0.02);
}

TEST_F(BlockScanTest, FitsStoredRegionsAgain) {
    std::vector<std::optional<RegionKind>> kinds;
    for (const auto& region : found_->regions) {
        kinds.emplace_back(region.shape.kind);
    }
    const auto again = mesh_->Fit(found_->of, kinds);
    ASSERT_EQ(again.regions.size(), found_->regions.size());
    for (std::size_t i = 0; i < again.regions.size(); ++i) {
        EXPECT_EQ(again.regions[i].shape.kind, found_->regions[i].shape.kind);
        EXPECT_NEAR(again.regions[i].shape.radius, found_->regions[i].shape.radius, 0.02);
    }
}

TEST_F(BlockScanTest, SculptedSurfacesStayInOnePiece) {
    // Half of it is flat, and the other half has soft waves.
    Triangles sheet;
    constexpr std::uint32_t kColumns = 121, kRows = 61;
    for (std::uint32_t j = 0; j < kRows; ++j) {
        for (std::uint32_t i = 0; i < kColumns; ++i) {
            const double x = 0.7 * i, y = 0.7 * j, beyond = std::max(0.0, x - 42.0);
            sheet.points.push_back({x, y, 0.35 * beyond + 2.5 * std::sin(beyond / 9.0) * std::cos(y / 11.0)});
            if (i > 0 && j > 0) {
                const std::uint32_t a = (j - 1) * kColumns + i - 1, b = a + 1, c = a + kColumns, d = c + 1;
                sheet.corners.push_back({a, b, d});
                sheet.corners.push_back({a, d, c});
            }
        }
    }
    test::Scatter(sheet, kError);
    const ScanMesh mesh(sheet);
    const auto found = mesh.Find({});
    ASSERT_TRUE(found.ok) << found.error;
    const auto& flat = found.value.regions[static_cast<std::size_t>(RegionAt(mesh, found.value, {15, 20, 0}))];
    EXPECT_EQ(flat.shape.kind, RegionKind::Plane);
    EXPECT_NEAR(flat.shape.axis.z, 1.0, 1.0e-3);
    double free = 0.0, all = 0.0;
    for (const auto& region : found.value.regions) {
        free = region.shape.kind == RegionKind::Free ? std::max(free, region.area) : free;
        all += region.area;
    }
    EXPECT_GT(free, 0.4 * all) << "the waves are one region";
}

TEST(ScanRegionsTest, SmallFacesAndLowWallsKeepTheirShape) {
    if (!scan::CanFindRegions()) {
        GTEST_SKIP() << "built without CGAL";
    }
    const auto with = [](const kernel::Shape& part, double radius, double height, const Vec3& at) {
        return KernelAdapter::Boolean(part, KernelAdapter::MakeCylinder(radius, height, {at, {0, 0, 1}}).value, kernel::BooleanOp::Fuse).value;
    };
    // The ends of a shaft are small beside its sides.
    const auto shaft = with(KernelAdapter::MakeCylinder(10, 60).value, 15, 30, {0, 0, 15});
    // Two low walls of a pocket that meet also lie close to one cone.
    const auto plate = KernelAdapter::Boolean(KernelAdapter::MakeBox(40, 30, 6).value, KernelAdapter::MakeBox(30, 20, 10, {5, 5, 3}).value,
                                              kernel::BooleanOp::Cut)
                           .value;
    const auto even = std::pair(test::Scanned(shaft, 0.7, 0.0), test::Scanned(plate, 0.4, 0.0));
    for (const unsigned int seed : {1U, 2U, 3U}) {
        auto [turned, flat] = even;
        test::Scatter(turned, kError, seed);
        test::Scatter(flat, kError, seed);
        const auto first = ScanMesh(turned).Find({}), second = ScanMesh(flat).Find({});
        ASSERT_TRUE(first.ok && second.ok) << seed;
        EXPECT_EQ(Count(first.value, RegionKind::Plane), 4) << seed;
        EXPECT_EQ(Count(first.value, RegionKind::Cylinder), 3) << seed;
        EXPECT_EQ(first.value.regions.size(), 7U) << seed;
        EXPECT_EQ(Count(second.value, RegionKind::Plane), 11) << seed;
        EXPECT_EQ(second.value.regions.size(), 11U) << seed;
    }
}

TEST(ExactMeshTest, FindsEveryFaceThatAProgramDivided) {
    if (!scan::CanFindRegions()) {
        GTEST_SKIP() << "built without CGAL";
    }
    // Only a few large triangles on the flat sides, unlike a scan
    const auto coarse = kernel::MeshFromShape(test::BlockWithHole(), 0.05);
    ASSERT_TRUE(coarse.ok) << coarse.error;
    const ScanMesh mesh(coarse.value);
    EXPECT_TRUE(mesh.IsExact());
    const auto found = mesh.Find({});
    ASSERT_TRUE(found.ok) << found.error;
    ASSERT_EQ(found.value.regions.size(), 7U);
    std::vector<std::optional<RegionKind>> kinds;
    for (const auto& region : found.value.regions) {
        kinds.emplace_back(region.shape.kind);
    }
    EXPECT_EQ(std::count(kinds.begin(), kinds.end(), std::optional(RegionKind::Plane)), 6);
    const auto hole = static_cast<std::size_t>(RegionAt(mesh, found.value, {38, 20, 10}));
    EXPECT_EQ(kinds[hole], RegionKind::Cylinder);
    EXPECT_NEAR(found.value.regions[hole].shape.radius, 8.0, 1.0e-3);
    EXPECT_TRUE(found.value.regions[hole].hollow);

    // As a document opens them again
    const auto again = mesh.Fit(found.value.of, kinds);
    ASSERT_EQ(again.regions.size(), 7U);
    EXPECT_EQ(again.regions[hole].shape.kind, RegionKind::Cylinder);
    EXPECT_NEAR(again.regions[hole].shape.radius, 8.0, 1.0e-3);
}

TEST_F(BlockScanTest, AScanIsNotTakenForTheMeshOfAProgram) {
    EXPECT_FALSE(mesh_->IsExact());
}

TEST(ScanDeviationTest, TellsInsideFromOutside) {
    const auto box = kernel::MeshFromShape(KernelAdapter::MakeBox(20, 20, 20).value);
    ASSERT_TRUE(box.ok);
    const std::vector<Vec3> points{{10, 10, 20.3}, {10, 10, 19.9}, {23, 24, 10}, {21, 21, 21}, {10, 10, 40}, {19.8, 19.9, 10}};
    const auto found = scan::DistancesTo(points, box.value, 10.0);
    ASSERT_TRUE(found.ok) << found.error;
    EXPECT_NEAR(found.value[0], 0.3, 1.0e-9);
    EXPECT_NEAR(found.value[1], -0.1, 1.0e-9);
    EXPECT_NEAR(found.value[2], 5.0, 1.0e-9) << "beside an edge";
    EXPECT_NEAR(found.value[3], std::sqrt(3.0), 1.0e-9) << "beside a corner";
    EXPECT_TRUE(std::isnan(found.value[4])) << "too far away";
    EXPECT_NEAR(found.value[5], -0.1, 1.0e-9) << "inside, near an edge";

    const auto all = scan::Summarize(found.value, 0.15, 10.0);
    EXPECT_EQ(all.compared, 5U);
    EXPECT_NEAR(all.highest, 5.0, 1.0e-9);
    EXPECT_NEAR(all.lowest, -0.1, 1.0e-9);
    EXPECT_NEAR(all.within, 0.4, 1.0e-9);
    const auto nearby = scan::Summarize(found.value, 0.15, 1.0);
    EXPECT_EQ(nearby.compared, 3U);
    EXPECT_NEAR(nearby.mean, 0.1 / 3.0, 1.0e-9);
    EXPECT_EQ(scan::Summarize({std::numeric_limits<double>::quiet_NaN()}, 1.0, 1.0).compared, 0U);
    EXPECT_FALSE(scan::DistancesTo(points, {}, 1.0).ok);
}

TEST(ScanDeviationTest, ShowsAKnownErrorOfThePart) {
    // The scanned hole is 0.2 larger in radius than that of the model.
    const auto block = KernelAdapter::MakeBox(60, 40, 20);
    const auto tool = kernel::TranslateShape(KernelAdapter::MakeCylinder(8.2, 30).value, {30, 20, -5});
    const auto part = KernelAdapter::Boolean(block.value, tool.value, kernel::BooleanOp::Cut);
    const auto mesh = test::Scanned(part.value, 1.2, 0.0);
    const auto model = kernel::MeshFromShape(test::BlockWithHole(), 0.001);
    const auto found = scan::DistancesTo(mesh.points, model.value, 5.0);
    ASSERT_TRUE(found.ok) << found.error;
    int inHole = 0;
    for (std::size_t i = 0; i < mesh.points.size(); ++i) {
        const auto& p = mesh.points[i];
        const double away = std::hypot(p.x - 30, p.y - 20);
        if (away < 8.4 && p.z > 1 && p.z < 19) {
            EXPECT_NEAR(found.value[i], 8.0 - away, 0.003) << "material is missing, so the scan lies inside";
            ++inHole;
        } else if (away > 9.0) {
            EXPECT_NEAR(found.value[i], 0.0, 0.003);
        }
    }
    EXPECT_GT(inHole, 200);
    EXPECT_NEAR(scan::Summarize(found.value, 0.05, 5.0).lowest, -0.2, 0.01);
}

scan::FittedShape Shape(RegionKind kind, Vec3 origin, Vec3 axis) {
    scan::FittedShape shape;
    shape.kind = kind;
    shape.origin = origin;
    shape.axis = axis;
    return shape;
}

void ExpectAt(const Vec3& got, const Vec3& wanted) {
    EXPECT_NEAR(got.x, wanted.x, 1.0e-9);
    EXPECT_NEAR(got.y, wanted.y, 1.0e-9);
    EXPECT_NEAR(got.z, wanted.z, 1.0e-9);
}

TEST(ScanPlacingTest, BringsThePickedSidesToTheAxes) {
    // A part that stands on its bottom, but moved and turned: its axes in the scan
    const double c = std::cos(0.4), s = std::sin(0.4), k = std::cos(1.1), m = std::sin(1.1);
    const Vec3 x{c * k, s * k, -m}, y{-s, c, 0}, z{c * m, s * m, k};
    const auto at = [&](double a, double b, double h) {
        return Vec3{7 + a * x.x + b * y.x + h * z.x, -3 + a * x.y + b * y.y + h * z.y, 12 + a * x.z + b * y.z + h * z.z};
    };
    scan::Placing placing;
    placing.flat = Shape(RegionKind::Plane, at(4, 5, 0), {-z.x, -z.y, -z.z});
    placing.square = Shape(RegionKind::Plane, at(30, 2, 1), x);
    placing.center = Shape(RegionKind::Cylinder, at(10, 6, 9), z);
    auto motion = scan::MotionTo(placing, {});
    ASSERT_TRUE(motion.ok) << motion.error;
    // It turns to the nearest axis, which can be any of the four.
    const Vec3 origin = motion.value.Moved(at(10, 6, 0)), ahead = motion.value.Moved(at(11, 6, 0));
    ExpectAt(origin, {0, 0, 0});
    ExpectAt(motion.value.Moved(at(10, 6, 5)), {0, 0, 5});
    EXPECT_NEAR(std::max(std::abs(ahead.x), std::abs(ahead.y)), 1.0, 1.0e-9);

    placing.quarterTurns = 1;
    const auto quarter = scan::MotionTo(placing, {});
    ASSERT_TRUE(quarter.ok);
    ExpectAt(quarter.value.Moved(at(11, 6, 0)), {-ahead.y, ahead.x, 0});

    placing.side = scan::Side::Front;
    placing.quarterTurns = 0;
    placing.center.reset();
    motion = scan::MotionTo(placing, {at(0, 0, 0), at(40, 20, 0), at(0, 20, 16), at(40, 0, 16)});
    ASSERT_TRUE(motion.ok);
    const Vec3 front = motion.value.Moved(at(20, 10, 0));
    ExpectAt(front, {0, 0, 0});
    ExpectAt(motion.value.Moved(at(20, 10, 3)), {0, 3, 0});
}

TEST(ScanPlacingTest, TurnsOverWithoutTwisting) {
    // The flat side faces the other way, but for a scanner's error or the last digits.
    for (const scan::Vec3 lean : {scan::Vec3{}, scan::Vec3{1.0e-5, 2.0e-5, 0}, scan::Vec3{-0.02, 0.03, 0}, scan::Vec3{0.05, 0.05, 0}}) {
        scan::Placing placing;
        const double length = std::sqrt(lean.x * lean.x + lean.y * lean.y + 1.0);
        const scan::Vec3 up{lean.x / length, lean.y / length, 1.0 / length};
        placing.flat = Shape(RegionKind::Plane, {}, up);
        const auto motion = scan::MotionTo(placing, {});
        ASSERT_TRUE(motion.ok);
        const auto down = motion.value.Moved(up);
        EXPECT_NEAR(down.x, 0.0, 1.0e-9);
        EXPECT_NEAR(down.y, 0.0, 1.0e-9);
        EXPECT_NEAR(down.z, -1.0, 1.0e-9);
        EXPECT_NEAR(motion.value.Moved({1, 0, 0}).x, 1.0, 0.01) << "X stays X";
    }
    // From the back to the front, the top stays on top.
    scan::Placing placing;
    placing.flat = Shape(RegionKind::Plane, {}, {0, 1, 0});
    placing.side = scan::Side::Front;
    const auto motion = scan::MotionTo(placing, {});
    ASSERT_TRUE(motion.ok);
    EXPECT_NEAR(motion.value.Moved({0, 1, 0}).y, -1.0, 1.0e-9);
    EXPECT_NEAR(motion.value.Moved({0, 0, 1}).z, 1.0, 1.0e-9);
}

TEST(ScanPlacingTest, HandlesHalfTurnsAndRefusesWhatCannotWork) {
    scan::Placing placing;
    placing.flat = Shape(RegionKind::Plane, {1, 2, 9}, {0, 0, 1});
    const auto over = scan::MotionTo(placing, {}); // The top becomes the bottom.
    ASSERT_TRUE(over.ok);
    EXPECT_NEAR(over.value.angleDeg, 180.0, 1.0e-9);
    EXPECT_NEAR(over.value.Moved({0, 0, 9}).z, 0.0, 1.0e-9);
    EXPECT_NEAR(over.value.Moved({0, 0, 4}).z, 5.0, 1.0e-9);
    placing.side = scan::Side::Top;
    const auto none = scan::MotionTo(placing, {});
    ASSERT_TRUE(none.ok);
    EXPECT_NEAR(none.value.angleDeg, 0.0, 1.0e-9);
    placing.square = Shape(RegionKind::Cylinder, {}, {0, 0, 1});
    EXPECT_FALSE(scan::MotionTo(placing, {}).ok) << "the direction points up";
    placing.square.reset();
    placing.center = Shape(RegionKind::Plane, {}, {1, 0, 0});
    EXPECT_FALSE(scan::MotionTo(placing, {}).ok);
    placing.flat.kind = RegionKind::Free;
    EXPECT_FALSE(scan::MotionTo(placing, {}).ok);
}

class ScanRecordTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto shape = kernel::MakeMeshShape(kernel::MeshFromShape(KernelAdapter::MakeBox(10, 20, 30).value).value);
        document::FeatureNode f;
        f.type = document::FeatureType::ImportedBody;
        f.importedBrep = std::make_shared<const std::string>(KernelAdapter::SerializeBrep(shape.value).value);
        const auto made = session.AddFeature(f);
        ASSERT_TRUE(made.ok) << made.error;
        body = made.affectedBodyIds.at(0);
        regions = document::RegionsOf(session, body, Mesh());
        EXPECT_TRUE(regions.of.empty());
        regions.of.assign(Mesh().corners.size(), 0);
        regions.of.back() = 1;
        regions.kinds = {1, 0};
        ASSERT_TRUE(document::StoreScanRegions(session, regions).ok);
    }
    Triangles Mesh() const { return kernel::TrianglesOf(session.GetBodyShape(body).value); }

    document::DocumentSession session;
    std::string body;
    document::ScanRegions regions;
};

TEST_F(ScanRecordTest, StaysWithTheBodyWhenItIsTurnedAndSaved) {
    document::FeatureNode move;
    move.type = document::FeatureType::MoveBody;
    move.targetBodyId = body;
    move.direction = {1.0 / std::sqrt(3.0), 1.0 / std::sqrt(3.0), 1.0 / std::sqrt(3.0)};
    move.parameters = {{document::param::kFreeAxis, 1.0}, {document::param::kAngleDeg, 120.0}, {document::param::kDx, 5.0}};
    const auto moved = session.AddFeature(move);
    ASSERT_TRUE(moved.ok) << moved.error;
    const auto box = session.GetBodyBoundingBox(body).value; // X goes to Y, Y to Z and Z to X.
    EXPECT_NEAR(box.max.x, 35.0, 0.01);
    EXPECT_NEAR(box.max.y, 10.0, 0.01);
    EXPECT_NEAR(box.max.z, 20.0, 0.01);
    EXPECT_EQ(document::RegionsOf(session, body, Mesh()).of, regions.of);

    const auto state = session.ExportState();
    document::DocumentSession other;
    ASSERT_TRUE(other.LoadState(state).ok);
    const auto read = document::RegionsOf(other, body, kernel::TrianglesOf(other.GetBodyShape(body).value));
    EXPECT_EQ(read.of, regions.of);
    EXPECT_EQ(read.kinds, regions.kinds);
}

TEST_F(ScanRecordTest, IgnoresOtherMeshesAndBrokenText) {
    auto other = Mesh();
    std::swap(other.corners.front(), other.corners.back());
    EXPECT_TRUE(document::RegionsOf(session, body, other).of.empty());
    for (const std::string text : {"{", "[{\"body\":\"a\"}]", "[{\"body\":\"a\",\"mark\":1,\"kinds\":[0],\"runs\":[0,99999999999]}]",
                                   "[{\"body\":\"a\",\"mark\":1,\"kinds\":[0],\"runs\":[3,2]}]", "[{\"body\":\"a\",\"mark\":1,\"kinds\":[0],\"runs\":[-1,2]}]"}) {
        ASSERT_TRUE(session.SetRecord(document::kScanRegionsRecord, text).ok);
        EXPECT_TRUE(document::ReadScanRegions(session).empty()) << text;
    }
}

} // namespace
