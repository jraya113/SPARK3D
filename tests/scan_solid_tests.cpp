// The solid from the exact surfaces of a scan: how the surfaces are joined, rounded edges, and changes afterwards.
#include "scan_test_parts.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/scan_cover.hpp"
#include "spark3d/document/scan_solid.hpp"
#include "spark3d/kernel/fitted_surface.hpp"
#include "spark3d/kernel/solid_from_surfaces.hpp"
#include "spark3d/kernel/solid_on_mesh.hpp"
#include "spark3d/scan/exact.hpp"
#include "spark3d/scan/regions.hpp"

#include <gtest/gtest.h>

#if defined(SPARK3D_READS_STEP)
#include "spark3d/io/io_pipeline.hpp"
#endif

#if defined(SPARK3D_HAS_RECOGNITION)
#include "spark3d/recognition/scan_features.hpp"
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <filesystem>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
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

/// A plate of 60 x 40 x 10 with a boss, a hole through both, and rounded edges with a radius of 5: the four upright ones
/// and the one around the boss.
Shape Plate(bool isRounded) {
    auto part = With(KernelAdapter::MakeBox(60, 40, 10).value, Rod(11, 28), {22, 20, 0}, BooleanOp::Fuse);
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
    return KernelAdapter::FilletEdges(part, edges, 5.0).value;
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
    void SetUp() override {
        if (!scan::CanFindRegions()) {
            GTEST_SKIP() << "built without CGAL";
        }
    }
    /// Scans the part and fits the surfaces.
    void Scan(const Shape& part, double error = 0.03) { FitTo(spark3d::test::Scanned(part, 0.9, error)); }
    void FitTo(const kernel::Triangles& triangles) {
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
    EXPECT_NEAR(before - Volume(body), kPi * (36 - 25) * 28, 0.02 * kPi * 11 * 28);

    // Far from the scan, a space still belongs to the hole or to the plate as before.
    ASSERT_TRUE(session.SetParameter(hole, param::kDiameter, 16).ok);
    EXPECT_NEAR(before - Volume(body), kPi * (64 - 25) * 28, 0.02 * kPi * 39 * 28);
    std::string bottom;
    for (const auto& f : session.ListFeatures()) {
        if (f.type == FeatureType::FittedSurface && f.parameters.at(param::kKind) == 0.0 && std::abs(f.plane.normal.z) > 0.9 &&
            std::abs(f.plane.origin.z) < 1.0) {
            bottom = f.id;
        }
    }
    ASSERT_FALSE(bottom.empty());
    const double wide = Volume(body);
    for (const double offset : {9.0, -9.0}) { // The plate, which is 10 thick, gets 1 or 19.
        ASSERT_TRUE(session.SetParameter(bottom, param::kOffset, offset).ok);
        EXPECT_NEAR(std::abs(Volume(body) - wide), 9 * (60 * 40 - kPi * 64), 0.02 * 9 * 60 * 40) << offset;
        EXPECT_TRUE(session.ValidateBody(body).isValid);
    }
    ASSERT_TRUE(session.SetParameter(bottom, param::kOffset, 0).ok);
    ASSERT_TRUE(session.SetParameter(hole, param::kDiameter, 12).ok);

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

/// Beside rounded edges, a small flat side came out as a nearly flat cone, and a short rounded edge as a slim one, but
/// only with some random errors.
TEST_F(ScanSolidTest, FacesBesideRoundedEdgesKeepTheirKind) {
    const auto clean = spark3d::test::Scanned(Plate(true), 0.9, 0.0);
    for (const unsigned int seed : {7U, 19U, 22U, 31U}) {
        auto triangles = clean;
        spark3d::test::Scatter(triangles, 0.03, seed);
        const auto regions = scan::ScanMesh(triangles).Find({});
        ASSERT_TRUE(regions.ok) << regions.error;
        std::map<RegionKind, int> count;
        for (const auto& region : regions.value.regions) {
            ++count[region.shape.kind];
        }
        EXPECT_EQ(count, (std::map<RegionKind, int>{{RegionKind::Plane, 7}, {RegionKind::Cylinder, 6}, {RegionKind::Ring, 1}})) << seed;
    }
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
            EXPECT_NEAR(f.parameters.at(param::kRadius), 5.0, 0.11);
            ASSERT_TRUE(session.SetParameter(f.id, param::kRadius, 2).ok);
        }
    }
    EXPECT_TRUE(session.ValidateBody(made.value.bodyId).isValid);

    // The rounded edges are found again when other surfaces change.
    const auto fillet = session.ListFeatures().back();
    ASSERT_EQ(fillet.type, FeatureType::Fillet);
    int changes = 0;
    for (const auto& f : session.ListFeatures()) {
        if (f.type != FeatureType::FittedSurface) {
            continue;
        }
        const bool isFlat = f.parameters.at(param::kKind) == 0.0;
        const char* const name = isFlat ? param::kOffset : param::kDiameter;
        const auto old = f.parameters.contains(name) ? f.parameters.at(name) : 0.0;
        const auto changed = session.SetParameter(f.id, name, old + 3.0);
        EXPECT_TRUE(changed.ok) << f.name << ": " << changed.error;
        EXPECT_TRUE(session.ValidateBody(made.value.bodyId).isValid);
        ASSERT_TRUE(session.SetParameter(f.id, name, old).ok);
        ++changes;
    }
    EXPECT_EQ(changes, 9);
}

#if defined(SPARK3D_READS_STEP)
TEST_F(ScanSolidTest, OtherProgramsCanReadIt) {
    Scan(Plate(true));
    const auto made = MakeScanSolid(session, request);
    ASSERT_TRUE(made.ok) << made.error;
    io::AssemblyDocument file;
    io::AssemblyNode node;
    node.shape = session.GetBodyShape(made.value.bodyId).value;
    file.roots.push_back(node);
    const auto path = std::filesystem::temp_directory_path() / "spark3d_scan_solid.step";
    const auto written = io::IoPipeline::ExportStep(file, path);
    ASSERT_TRUE(written.ok) << written.error;
    const auto read = io::IoPipeline::ImportStep(path);
    std::filesystem::remove(path);
    ASSERT_TRUE(read.ok) << read.error;
    ASSERT_EQ(read.value.roots.size(), 1U);
    const auto& shape = read.value.roots.front().shape;
    EXPECT_TRUE(KernelAdapter::Validate(shape).isValid);
    EXPECT_NEAR(KernelAdapter::ComputeVolume(shape).value, made.value.volume, 1.0e-4 * made.value.volume);
}
#endif

TEST_F(ScanSolidTest, FindsPlacesWithoutASurface) {
    Scan(Plate(false));
    const auto mesh = kernel::TrianglesOf(session.GetBodyShape(request.scanBodyId).value);
    std::vector<Shape> surfaces;
    for (const auto& id : request.surfaceBodyIds) {
        surfaces.push_back(session.GetBodyShape(id).value);
    }
    const double reach = 4.0 * request.tolerance;
    const auto none = FindOpenPlaces(mesh, surfaces, reach);
    ASSERT_TRUE(none.ok);
    EXPECT_LT(none.value.share, 0.001);
    const auto all = FindOpenPlaces(mesh, {}, reach);
    ASSERT_TRUE(all.ok);
    EXPECT_EQ(all.value.share, 1.0);
    EXPECT_EQ(all.value.isOpen.size(), mesh.corners.size());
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
    request.fill = false;
    const auto made = MakeScanSolid(session, request);
    ASSERT_FALSE(made.ok);
    EXPECT_NE(made.error.find("close"), std::string::npos) << made.error;
    request.surfaceBodyIds.clear();
    EXPECT_FALSE(MakeScanSolid(session, request).ok);
}

TEST_F(ScanSolidTest, FollowsTheScanWhereASurfaceIsMissing) {
    const auto part = Plate(false);
    Scan(part);
    std::erase_if(request.surfaceBodyIds, [&](const std::string& id) { // The top of the plate, and the end of the boss
        const auto box = session.GetBodyBoundingBox(id).value;
        return box.SizeZ() < 0.1 && box.min.z > 9.0;
    });
    const auto used = request.surfaceBodyIds.size();
    ASSERT_EQ(used, 7U);
    const auto made = MakeScanSolid(session, request);
    ASSERT_TRUE(made.ok) << made.error;
    EXPECT_TRUE(made.value.isFilled);
    EXPECT_EQ(made.value.facets, 0U);
    EXPECT_EQ(made.value.surfacesLeft, 0);
    const double truth = KernelAdapter::ComputeVolume(part).value;
    EXPECT_NEAR(made.value.volume, truth, 2.0e-3 * truth);
    const auto body = made.value.bodyId;
    EXPECT_TRUE(session.ValidateBody(body).isValid);
    EXPECT_EQ(session.ValidateBody(body).solidCount, 1);
    EXPECT_EQ(session.ListFaces(body).size(), 9U);
    EXPECT_EQ(session.ListBodies().size(), 4U) << "the scan and the two surfaces that were not selected";

    // The solid follows a surface that changes.
    std::string hole;
    for (const auto& f : session.ListFeatures()) {
        if (f.parameters.contains(param::kDiameter) && std::abs(f.parameters.at(param::kDiameter) - 10.0) < 0.2) {
            hole = f.id;
        }
    }
    ASSERT_FALSE(hole.empty());
    const double before = Volume(body);
    for (const double diameter : {12.0, 16.0, 6.0}) {
        const auto changed = session.SetParameter(hole, param::kDiameter, diameter);
        ASSERT_TRUE(changed.ok) << changed.error;
        const double more = kPi * (0.25 * diameter * diameter - 25) * 28;
        EXPECT_NEAR(before - Volume(body), more, 0.02 * std::abs(more)) << diameter;
        EXPECT_TRUE(session.ValidateBody(body).isValid);
    }

    const auto path = (std::filesystem::temp_directory_path() / "spark3d_scan_filled.spark3d").string();
    ASSERT_TRUE(SaveDocument(session.ExportState(), path).ok);
    const auto saved = LoadDocument(path);
    std::filesystem::remove(path);
    ASSERT_TRUE(saved.ok) << saved.error;
    DocumentSession again;
    ASSERT_TRUE(again.LoadState(saved.value).ok);
    ASSERT_TRUE(again.SetParameter(hole, param::kDiameter, 10).ok);
    EXPECT_NEAR(again.GetBodyVolume(body).value, before, 1.0);
}

TEST_F(ScanSolidTest, AFilledSolidFollowsASurfaceBesideRoundedEdges) {
    Scan(Plate(true));
    std::erase_if(request.surfaceBodyIds, [&](const std::string& id) { // The top of the plate
        const auto box = session.GetBodyBoundingBox(id).value;
        return box.SizeZ() < 0.1 && box.min.z > 9.0 && box.min.z < 11.0;
    });
    const auto made = MakeScanSolid(session, request);
    ASSERT_TRUE(made.ok) << made.error;
    ASSERT_TRUE(made.value.isFilled);
    EXPECT_EQ(Count(FeatureType::Fillet), 0);
    const double before = Volume(made.value.bodyId);
    EXPECT_NEAR(before, made.value.scanVolume, 3.0e-3 * before);
    for (const auto& f : session.ListFeatures()) {
        if (f.type == FeatureType::FittedSurface && f.parameters.at(param::kKind) == 1.0 && std::abs(f.parameters.at(param::kDiameter) - 22.0) < 0.3) {
            // The boss. The rounded edge at its foot no longer reaches it.
            const auto changed = session.SetParameter(f.id, param::kDiameter, 20.0);
            ASSERT_TRUE(changed.ok) << changed.error;
        }
    }
    EXPECT_LT(Volume(made.value.bodyId), before - 0.6 * kPi * (121 - 100) * 13);
    EXPECT_TRUE(session.ValidateBody(made.value.bodyId).isValid);
}

TEST_F(ScanSolidTest, FollowsTheScanOverSculptedPlaces) {
    for (const unsigned int seed : {1U, 2U, 3U}) {
        session.Reset();
        request = {};
        FitTo(spark3d::test::Block(spark3d::test::Wavy, 0.03, seed));
        const auto made = MakeScanSolid(session, request);
        ASSERT_TRUE(made.ok) << seed << ": " << made.error;
        EXPECT_TRUE(made.value.isFilled) << seed;
        EXPECT_NEAR(made.value.volume, made.value.scanVolume, 1.0e-3 * made.value.scanVolume) << seed;
        EXPECT_LE(100 * made.value.facets, kernel::TrianglesOf(session.GetBodyShape(request.scanBodyId).value).corners.size()) << seed;
        EXPECT_TRUE(session.ValidateBody(made.value.bodyId).isValid) << seed;
    }
}

TEST_F(ScanSolidTest, SaysWhyItCannotFollowAnOpenScan) {
    auto open = spark3d::test::Scanned(Plate(false), 0.9, 0.03);
    std::erase_if(open.corners, [&](const auto& corner) { return open.points[corner[0]].z > 27.0; }); // No end on the boss
    EXPECT_FALSE(kernel::WhyNotClosed(open).empty());
    FitTo(open);
    const auto made = MakeScanSolid(session, request);
    ASSERT_FALSE(made.ok);
    EXPECT_FALSE(made.error.empty());
}

TEST_F(ScanSolidTest, AStepWithDamagedNumbersFailsWithAMessage) {
    Scan(Plate(false));
    request.surfaceBodyIds.pop_back();
    const auto covered = CoverScan(session, request.scanBodyId, request.surfaceBodyIds, {});
    ASSERT_TRUE(covered.ok) << covered.error;
    const auto mesh = kernel::TrianglesOf(session.GetBodyShape(request.scanBodyId).value);
    const auto text = TextOf(covered.value.cover, mesh);
    const auto same = ScanCoverOf(text, mesh);
    ASSERT_TRUE(same.has_value());
    EXPECT_EQ(same->covering.of, covered.value.cover.covering.of);
    EXPECT_EQ(TextOf(*same, mesh), text);
    auto other = mesh;
    other.corners.pop_back();
    EXPECT_FALSE(ScanCoverOf(text, other).has_value()) << "another mesh";
    const auto with = [&text](const std::string& from, const std::string& to) {
        auto changed = text;
        const auto at = changed.find(from);
        EXPECT_NE(at, std::string::npos) << from;
        return at == std::string::npos ? changed : changed.replace(at, from.size(), to);
    };
    for (const auto& wrong : {with("\"runs\":[", "\"runs\":[999,1,"), with("\"runs\":[", "\"runs\":[-5,1,"), with("\"runs\":[", "\"runs\":[0,99999999,"),
                              with("\"surfaces\":[[", "\"surfaces\":[[7,"), with("\"surfaces\":[[", "\"surfaces\":[[1e300,"), with("\"limit\":", "\"limit\":-"),
                              with("\"format\":1", "\"format\":2"), text.substr(0, text.size() / 2), std::string("{}"), std::string("{")}) {
        EXPECT_FALSE(ScanCoverOf(wrong, mesh).has_value()) << wrong.substr(0, 60);
    }
    FeatureNode f;
    f.type = FeatureType::ScanSolid;
    f.toolBodyId = request.scanBodyId;
    f.toolBodyIds = request.surfaceBodyIds;
    f.text = text.substr(0, text.size() / 2);
    EXPECT_FALSE(session.AddFeature(f).ok);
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

#if defined(SPARK3D_HAS_RECOGNITION)

/// An angle of 80 x 50 x 45 whose sides are 10 thick, with four holes of 8
Shape Bracket() {
    auto part = With(KernelAdapter::MakeBox(80, 50, 10).value, KernelAdapter::MakeBox(10, 50, 45).value, {0, 0, 0}, BooleanOp::Fuse);
    for (const double x : {30.0, 65.0}) {
        for (const double y : {12.0, 38.0}) {
            part = With(part, Rod(4, 30), {x, y, -5}, BooleanOp::Cut);
        }
    }
    return part;
}

class ScanFeaturesTest : public ScanSolidTest {
protected:
    /// Returns the body that the surfaces of the scan make, or an empty text.
    std::string Solid() {
        const auto made = MakeScanSolid(session, request);
        EXPECT_TRUE(made.ok) << made.error;
        return made.value.bodyId;
    }
    kernel::Result<recognition::ScanRecognition> Find(const std::string& body) {
        return recognition::RecognizeScan(session, recognition::ScanSolidOf(session, body));
    }
    std::optional<FeatureNode> First(FeatureType type) {
        for (const auto& f : session.ListFeatures()) {
            if (f.type == type) {
                return f;
            }
        }
        return std::nullopt;
    }
};

TEST_F(ScanFeaturesTest, AScannedBracketBecomesAPartWhoseHolesCanBeChanged) {
    Scan(Bracket());
    const auto body = Solid();
    const auto found = Find(body);
    ASSERT_TRUE(found.ok) << found.error;
    const auto& [what, slack, replaced, fromScan] = found.value;
    EXPECT_TRUE(what.complete);
    EXPECT_EQ(what.counts.extrusions, 1);
    EXPECT_EQ(what.counts.holes, 1); // The other three repeat it.
    EXPECT_EQ(what.counts.patterns, 1);
    EXPECT_GT(slack, 0.0);
    EXPECT_LT(slack, 0.1);
    EXPECT_GT(fromScan, 0.03); // The errors of the scan
    EXPECT_LT(fromScan, 0.12);

    ASSERT_TRUE(recognition::UseScanFeatures(session, found.value).ok);
    EXPECT_EQ(Count(FeatureType::ScanSolid), 0);
    EXPECT_EQ(Count(FeatureType::FittedSurface), 0);
    EXPECT_TRUE(session.GetBodyShape(request.scanBodyId).ok); // To compare with
    EXPECT_EQ(session.ListBodies().size(), 2U);
    const double before = KernelAdapter::ComputeVolume(Bracket()).value;
    EXPECT_NEAR(Volume(body), before, 1.0e-3); // All sizes are the ones it was made with.

    auto hole = First(FeatureType::Hole);
    ASSERT_TRUE(hole);
    EXPECT_NEAR(hole->parameters.at(param::kDiameter), 8.0, 1.0e-9);
    ASSERT_TRUE(session.SetParameter(hole->id, param::kDiameter, 10.0).ok);
    EXPECT_NEAR(Volume(body), before - 4 * 10 * kPi * (25 - 16), 1.0e-3);
}

TEST_F(ScanFeaturesTest, FindsTheSizesWithOtherErrorsOfTheScanToo) {
    const auto part = Bracket();
    const double truth = KernelAdapter::ComputeVolume(part).value;
    for (const unsigned int seed : {1U, 2U, 3U}) {
        session.Reset();
        request = {};
        auto mesh = spark3d::test::Scanned(part, 0.9, 0.0);
        spark3d::test::Scatter(mesh, 0.05, seed);
        FitTo(mesh);
        const auto body = Solid();
        const auto found = Find(body);
        ASSERT_TRUE(found.ok) << seed << ": " << found.error;
        EXPECT_TRUE(found.value.found.complete) << seed;
        ASSERT_TRUE(recognition::UseScanFeatures(session, found.value).ok) << seed;
        EXPECT_NEAR(Volume(body), truth, 2.0e-3 * truth) << seed;
    }
}

TEST_F(ScanFeaturesTest, TakesTheRoundedEdgesOfTheSolidAlong) {
    Scan(Plate(true));
    const auto body = Solid();
    ASSERT_GT(Count(FeatureType::Fillet), 0);
    const auto found = Find(body);
    ASSERT_TRUE(found.ok) << found.error;
    EXPECT_TRUE(found.value.found.complete);
    EXPECT_GT(found.value.replacedFeatureIds.size(), 1U);
    EXPECT_GT(found.value.fromScan, 0.03);
    EXPECT_LT(found.value.fromScan, 0.15);
    const auto used = recognition::UseScanFeatures(session, found.value);
    ASSERT_TRUE(used.ok) << used.error;
    EXPECT_EQ(Count(FeatureType::Fillet), found.value.found.counts.fillets);
    const double truth = KernelAdapter::ComputeVolume(Plate(true)).value;
    EXPECT_NEAR(Volume(body), truth, 2.0e-3 * truth);
}

TEST_F(ScanFeaturesTest, KeepsWhatWasAddedAfterTheSolid) {
    Scan(Bracket());
    const auto body = Solid();
    const auto edges = session.ListEdges(body);
    const auto edge = std::find_if(edges.begin(), edges.end(), [](const auto& e) {
        return std::abs(e.info.start.x - 80) < 0.2 && std::abs(e.info.end.x - 80) < 0.2 && std::abs(e.info.start.z - e.info.end.z) > 9;
    });
    ASSERT_NE(edge, edges.end());
    ASSERT_TRUE(session.ChamferEdges(body, {edge->id}, 3.0).ok);
    const double before = Volume(body);
    const auto found = Find(body);
    ASSERT_TRUE(found.ok) << found.error;
    EXPECT_EQ(found.value.found.counts.chamfers, 0);
    const auto used = recognition::UseScanFeatures(session, found.value);
    ASSERT_TRUE(used.ok) << used.error;
    EXPECT_EQ(Count(FeatureType::Chamfer), 1);
    EXPECT_NEAR(Volume(body), before, 2.0e-3 * before);
}

TEST_F(ScanFeaturesTest, StopsAndSaysWhatItCannotUse) {
    Scan(Plate(false));
    const auto body = Solid();
    EXPECT_TRUE(recognition::ScanSolidOf(session, request.scanBodyId).empty());
    EXPECT_FALSE(recognition::RecognizeScan(session, "nothing").ok);
    const std::atomic<bool> stop{true};
    recognition::ScanRecognitionOptions options;
    options.cancelled = &stop;
    const auto found = recognition::RecognizeScan(session, recognition::ScanSolidOf(session, body), options);
    EXPECT_FALSE(found.ok);
    EXPECT_EQ(Count(FeatureType::ScanSolid), 1);
}

#endif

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
        const auto joined = kernel::JoinSurfaces(surfaces, {1.0, 0.01, {}}, [](const Shape& space) {
            return KernelAdapter::ComputeBoundingBox(space).value.max.x < 5.1 ? 1.0 : 0.0;
        });
        ASSERT_TRUE(joined.ok) << seam << ": " << joined.error;
        EXPECT_NEAR(joined.value.volume, 250 * kPi, 1.0e-3) << seam;
        EXPECT_NEAR(joined.value.doubtful, 0.0, 1.0e-6);
    }
}

} // namespace
