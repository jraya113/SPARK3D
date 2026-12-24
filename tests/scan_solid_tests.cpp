// The solid from the exact surfaces of a scan: how the surfaces are joined, rounded edges, and changes afterwards.
#include "scan_test_parts.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/scan_solid.hpp"
#include "spark3d/kernel/fitted_surface.hpp"
#include "spark3d/kernel/solid_from_surfaces.hpp"
#include "spark3d/scan/exact.hpp"
#include "spark3d/scan/regions.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

namespace {

using namespace spark3d;
using namespace spark3d::document;
using kernel::BooleanOp;
using kernel::KernelAdapter;
using kernel::Shape;
using kernel::Vec3;
using scan::RegionKind;

constexpr double kPi = std::numbers::pi;

Shape With(const Shape& part, const Shape& tool, Vec3 at, BooleanOp op) {
    return KernelAdapter::Boolean(part, kernel::TranslateShape(tool, at).value, op).value;
}
Shape Rod(double radius, double height) { return KernelAdapter::MakeCylinder(radius, height).value; }

/// A plate of 60 x 40 x 10 with a boss, a hole through both, and rounded edges with a radius of 4: the four upright ones
/// and the one around the boss.
Shape Plate(bool isRounded) {
    auto part = With(KernelAdapter::MakeBox(60, 40, 10).value, Rod(11, 18), {22, 20, 0}, BooleanOp::Fuse);
    part = With(part, Rod(5, 40), {22, 20, -5}, BooleanOp::Cut);
    if (!isRounded) {
        return part;
    }
    std::vector<int> edges;
    for (const auto& e : KernelAdapter::EnumerateEdges(part)) {
        const bool isUpright = e.curveType == kernel::EdgeCurveType::Line && std::abs(e.start.z - e.end.z) > 9.0 &&
                               (std::abs(e.start.y) < 1.0e-6 || std::abs(e.start.y - 40) < 1.0e-6);
        const bool isFoot = e.curveType == kernel::EdgeCurveType::Circle && std::abs(e.start.z - 10) < 1.0e-6;
        if (isUpright || isFoot) {
            edges.push_back(e.index);
        }
    }
    EXPECT_EQ(edges.size(), 5U);
    return KernelAdapter::FilletEdges(part, edges, 4.0).value;
}

FeatureNode StepOf(const scan::ExactSurface& surface, double extend) {
    FeatureNode f;
    f.type = FeatureType::FittedSurface;
    f.plane = {surface.shape.origin, surface.shape.axis, surface.xAxis};
    const auto kind = surface.shape.kind;
    const int number = kind == RegionKind::Cylinder ? 1 : kind == RegionKind::Cone ? 2 : kind == RegionKind::Ball ? 3 : kind == RegionKind::Ring ? 4 : 0;
    f.parameters = {{param::kKind, number},      {param::kFromU, surface.u0}, {param::kToU, surface.u1},
                    {param::kFromV, surface.v0}, {param::kToV, surface.v1},   {param::kExtendBy, extend}};
    if (number > 0) {
        f.parameters[param::kDiameter] = 2.0 * surface.shape.radius;
        f.parameters[param::kFlipped] = surface.hollow ? 1.0 : 0.0;
    }
    if (number == 2) {
        f.parameters[param::kAngleDeg] = 360.0 * surface.shape.halfAngle / kPi;
    }
    if (number == 4) {
        f.parameters[param::kRadius] = surface.shape.tubeRadius;
    }
    return f;
}

class ScanSolidTest : public testing::Test {
protected:
    /// Scans the part and fits the surfaces.
    void Scan(const Shape& part, double error = 0.03) {
        const auto triangles = spark3d::test::Scanned(part, 0.9, error);
        const scan::ScanMesh mesh(triangles);
        const auto regions = mesh.Find({});
        ASSERT_TRUE(regions.ok) << regions.error;
        FeatureNode f;
        f.type = FeatureType::ImportedBody;
        const auto shape = kernel::MakeMeshShape(triangles);
        ASSERT_TRUE(shape.ok) << shape.error;
        f.importedBrep = std::make_shared<const std::string>(KernelAdapter::SerializeBrep(shape.value).value);
        const auto added = session.AddFeature(f);
        ASSERT_TRUE(added.ok) << added.error;
        request.scanBodyId = added.affectedBodyIds.at(0);
        request.tolerance = mesh.UsualReach();
        for (const auto& surface : mesh.Exact(regions.value, {})) {
            const auto made = session.AddFeature(StepOf(surface, 1.0));
            ASSERT_TRUE(made.ok) << made.error;
            request.surfaceBodyIds.push_back(made.affectedBodyIds.at(0));
        }
    }
    double Volume(const std::string& id) { return session.GetBodyVolume(id).value; }
    int Count(FeatureType type) {
        const auto all = session.ListFeatures();
        return static_cast<int>(std::count_if(all.begin(), all.end(), [type](const auto& f) { return f.type == type; }));
    }

    DocumentSession session;
    ScanSolidRequest request;
};

TEST_F(ScanSolidTest, AScanBecomesASolidThatFollowsItsSurfaces) {
    const auto part = Plate(false);
    Scan(part);
    const auto made = MakeScanSolid(session, request);
    ASSERT_TRUE(made.ok) << made.error;
    const double truth = KernelAdapter::ComputeVolume(part).value;
    EXPECT_NEAR(made.value.volume, truth, 2.0e-3 * truth);
    EXPECT_NEAR(made.value.scanVolume, truth, 5.0e-3 * truth);
    EXPECT_LT(made.value.open, 0.005);
    EXPECT_EQ(made.value.roundings + made.value.roundingsLeft, 0);
    const auto body = made.value.bodyId;
    const auto check = session.ValidateBody(body);
    EXPECT_TRUE(check.isValid);
    EXPECT_EQ(check.solidCount, 1);
    EXPECT_EQ(session.ListFaces(body).size(), 9U) << "each surface once";
    EXPECT_EQ(session.ListBodies().size(), 2U) << "the surfaces went into the solid, the scan stays";

    // The hole through everything, 10 wide, becomes 12 wide.
    std::string hole;
    for (const auto& f : session.ListFeatures()) {
        if (f.parameters.contains(param::kDiameter) && std::abs(f.parameters.at(param::kDiameter) - 10.0) < 0.2) {
            hole = f.id;
        }
    }
    ASSERT_FALSE(hole.empty());
    const double before = Volume(body);
    ASSERT_TRUE(session.SetParameter(hole, param::kDiameter, 12).ok);
    EXPECT_NEAR(before - Volume(body), kPi * (36 - 25) * 18, 0.02 * kPi * 11 * 18);

    // It stays so in a file, and other programs can read it.
    const auto path = (std::filesystem::temp_directory_path() / "spark3d_scan_solid.spark3d").string();
    ASSERT_TRUE(SaveDocument(session.ExportState(), path).ok);
    const auto saved = LoadDocument(path);
    std::filesystem::remove(path);
    ASSERT_TRUE(saved.ok) << saved.error;
    DocumentSession again;
    ASSERT_TRUE(again.LoadState(saved.value).ok);
    EXPECT_NEAR(again.GetBodyVolume(body).value, Volume(body), 1.0e-3);
    ASSERT_TRUE(again.SetParameter(hole, param::kDiameter, 10).ok);
    EXPECT_NEAR(again.GetBodyVolume(body).value, before, 1.0);
}

TEST_F(ScanSolidTest, RoundedEdgesBecomeFilletSteps) {
    const auto part = Plate(true);
    Scan(part);
    const auto surfaces = request.surfaceBodyIds.size();
    const auto made = MakeScanSolid(session, request);
    ASSERT_TRUE(made.ok) << made.error;
    EXPECT_EQ(made.value.roundings, 5);
    EXPECT_EQ(made.value.roundingsLeft, 0);
    const double truth = KernelAdapter::ComputeVolume(part).value;
    EXPECT_NEAR(made.value.volume, truth, 3.0e-3 * truth);
    ASSERT_EQ(Count(FeatureType::Fillet), 1) << "one size, one step";
    EXPECT_EQ(Count(FeatureType::FittedSurface), static_cast<int>(surfaces) - 5);
    EXPECT_EQ(session.ListBodies().size(), 2U);
    for (const auto& f : session.ListFeatures()) {
        if (f.type == FeatureType::Fillet) {
            EXPECT_NEAR(f.parameters.at(param::kRadius), 4.0, 0.11);
            ASSERT_TRUE(session.SetParameter(f.id, param::kRadius, 2).ok);
        }
    }
    EXPECT_TRUE(session.ValidateBody(made.value.bodyId).isValid);
}

TEST_F(ScanSolidTest, RoundedEdgesCanBeLeftOut) {
    Scan(Plate(true));
    request.roundings = false;
    const auto made = MakeScanSolid(session, request);
    if (made.ok) { // The pieces of the roundings do not close as well as the edges.
        EXPECT_EQ(Count(FeatureType::Fillet), 0);
    } else {
        EXPECT_FALSE(made.error.empty());
    }
}

TEST_F(ScanSolidTest, SaysWhenSurfacesAreMissing) {
    Scan(Plate(false));
    // Without the upper side there is nothing to close it.
    const auto isTop = [&](const std::string& id) {
        const auto box = session.GetBodyBoundingBox(id).value;
        return box.SizeZ() < 0.1 && box.min.z > 9.0;
    };
    std::erase_if(request.surfaceBodyIds, isTop);
    const auto made = MakeScanSolid(session, request);
    ASSERT_FALSE(made.ok);
    EXPECT_NE(made.error.find("open"), std::string::npos) << made.error;
    request.surfaceBodyIds.clear();
    EXPECT_FALSE(MakeScanSolid(session, request).ok);
}

TEST_F(ScanSolidTest, StopsAndRefusesWhatIsNoScan) {
    Scan(Plate(false));
    const std::atomic<bool> stop = true;
    const auto stopped = MakeScanSolid(session, request, &stop);
    EXPECT_FALSE(stopped.ok);
    EXPECT_EQ(Count(FeatureType::ScanSolid), 0);
    auto wrong = request;
    wrong.scanBodyId = request.surfaceBodyIds.front();
    EXPECT_FALSE(MakeScanSolid(session, wrong).ok);
    FeatureNode f;
    f.type = FeatureType::ScanSolid;
    f.toolBodyId = request.scanBodyId;
    EXPECT_FALSE(session.AddFeature(f).ok) << "no surfaces";
    f.toolBodyIds = request.surfaceBodyIds;
    f.toolBodyId = "missing";
    EXPECT_FALSE(session.AddFeature(f).ok);
}

/// A tube whose seam does not lie at the start, as fitted ones do
TEST(SolidFromSurfaces, ClosesARodWhereverItsSeamIs) {
    using Kind = kernel::FittedSurface::Kind;
    for (const double seam : {0.0, -23.0, 140.0}) {
        kernel::FittedSurface side;
        side.kind = Kind::Cylinder;
        side.place = {{0, 0, 0}, {0, 0, 1}, {1, 0, 0}};
        side.radius = 5;
        side.fromU = seam;
        side.toU = seam + 360.0;
        side.toV = 10;
        std::vector<Shape> surfaces{kernel::MakeFittedSurface(side).value};
        for (const double z : {0.0, 10.0}) {
            kernel::FittedSurface end;
            end.place = {{0, 0, z}, {0, 0, 1}, {1, 0, 0}};
            end.fromU = end.fromV = -6;
            end.toU = end.toV = 6;
            surfaces.push_back(kernel::MakeFittedSurface(end).value);
        }
        const auto joined = kernel::JoinSurfaces(surfaces, {1.0, 0.01}, [](const Shape& space) {
            return KernelAdapter::ComputeBoundingBox(space).value.max.x < 5.1 ? 1.0 : 0.0;
        });
        ASSERT_TRUE(joined.ok) << seam << ": " << joined.error;
        EXPECT_NEAR(joined.value.volume, 250 * kPi, 1.0e-3) << seam;
        EXPECT_NEAR(joined.value.doubtful, 0.0, 1.0e-6);
    }
}

} // namespace
