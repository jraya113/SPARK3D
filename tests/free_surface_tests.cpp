// Smooth surfaces over the freeform parts of a scan: how close they are, how they meet their neighbors, and the step in a document.
#include "scan_test_parts.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/free_surfaces.hpp"
#include "spark3d/document/scan_solid.hpp"
#include "spark3d/kernel/fitted_surface.hpp"
#include "spark3d/kernel/free_surface.hpp"
#include "spark3d/scan/exact.hpp"
#include "spark3d/scan/regions.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d;
using namespace spark3d::document;
using kernel::KernelAdapter;
using kernel::Shape;
using kernel::Triangles;
using kernel::Vec3;
using scan::Meeting;
using scan::RegionKind;

using spark3d::test::Block;
using spark3d::test::Height;
using spark3d::test::Hill;
using spark3d::test::Wavy;

double VolumeUnder(const Height& height) {
    double sum = 0.0;
    constexpr int kN = 400;
    for (int i = 0; i < kN; ++i) {
        for (int j = 0; j < kN; ++j) {
            sum += height(100.0 * (i + 0.5) / kN, 70.0 * (j + 0.5) / kN);
        }
    }
    return sum * 7000.0 / (kN * kN);
}

/// Everything seen from above between two circles around the hill
std::vector<int> TopWithin(const scan::ScanMesh& mesh, double from, double to) {
    std::vector<int> out;
    for (std::size_t t = 0; t < mesh.Corners().size(); ++t) {
        const auto& p = mesh.Points()[mesh.Corners()[t][0]];
        const double r = std::hypot(p.x - 45.0, p.y - 35.0);
        if (p.z > 15.0 && r >= from && r < to) {
            out.push_back(static_cast<int>(t));
        }
    }
    return out;
}

scan::Neighbor FlatAt(double z) {
    return {[z](const Vec3& p) -> std::optional<scan::Neighbor::Foot> { return scan::Neighbor::Foot{{p.x, p.y, z}, {0, 0, 1}}; }};
}

double FarthestOff(const kernel::HeightSurface& surface, const Height& height, const std::function<bool(double, double)>& where) {
    double most = 0.0;
    for (double x = 3.0; x < 98.0; x += 2.0) {
        for (double y = 3.0; y < 68.0; y += 2.0) {
            if (where(x, y)) {
                const Vec3 in = surface.InPlace({x, y, height(x, y)});
                most = std::max(most, std::abs(surface.At(in.x, in.y).height - in.z));
            }
        }
    }
    return most;
}

TEST(FreeSurfaceTest, FollowsASculptedFaceAndEvensOutTheErrorOfTheScan) {
    for (const unsigned int seed : {7U, 8U, 9U}) {
        const scan::ScanMesh mesh(Block(Wavy, 0.03, seed));
        std::vector<int> top;
        for (std::size_t t = 0; t < 2U * 125 * 88; ++t) {
            top.push_back(static_cast<int>(t));
        }
        const auto made = mesh.FitFreeform(top, {}, {});
        ASSERT_TRUE(made.ok) << made.error;
        EXPECT_TRUE(made.value.keepsLimit);
        EXPECT_LT(made.value.most, 0.045);
        EXPECT_LT(FarthestOff(made.value.surface.surface, Wavy, [](double, double) { return true; }), 0.07) << seed;
        const auto face = kernel::MakeFreeSurface(made.value.surface);
        ASSERT_TRUE(face.ok) << face.error;
        EXPECT_GT(KernelAdapter::ComputeSurfaceArea(face.value).value, 7100.0); // It also goes on past the edges.
    }
}

TEST(FreeSurfaceTest, RunsIntoAFlatNeighborWithoutABend) {
    for (const unsigned int seed : {7U, 8U, 9U}) {
        const scan::ScanMesh mesh(Block(Hill, 0.03, seed));
        const auto hill = TopWithin(mesh, 0.0, 22.5);
        for (const auto meeting : {Meeting::Tangent, Meeting::Curvature}) {
            const auto made = mesh.FitFreeform(hill, {FlatAt(20.0)}, {0.0, meeting, 2.0});
            ASSERT_TRUE(made.ok) << made.error;
            const auto& fit = made.value;
            EXPECT_TRUE(fit.keepsLimit) << fit.most;
            EXPECT_GT(fit.joined, 0.95);
            EXPECT_EQ(fit.neighbors, std::vector<int>{0});
            // All of the outline lies on the flat face, and the surface has its direction there.
            ASSERT_EQ(fit.surface.outlines.size(), 1U);
            for (const auto& part : fit.surface.outlines.front()) {
                EXPECT_EQ(part.joins, 0);
                for (const auto& p : part.points) {
                    const auto at = fit.surface.surface.At(p.u, p.v);
                    const auto& [o, n, x] = fit.surface.surface.place;
                    const Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
                    EXPECT_NEAR(fit.surface.surface.PointAt(p.u, p.v).z, 20.0, 0.003);
                    const Vec3 up{n.x - at.slopeX * x.x - at.slopeY * y.x, n.y - at.slopeX * x.y - at.slopeY * y.y, n.z - at.slopeX * x.z - at.slopeY * y.z};
                    EXPECT_LT(std::hypot(up.x, up.y) / up.z, 0.005) << "more than 0.3 degrees";
                }
            }
        }
        const auto apart = mesh.FitFreeform(hill, {FlatAt(20.0)}, {0.0, Meeting::Apart, 2.0});
        ASSERT_TRUE(apart.ok);
        EXPECT_TRUE(apart.value.neighbors.empty());
    }
}

TEST(FreeSurfaceTest, ALargerLimitGivesASmootherSurface) {
    const scan::ScanMesh mesh(Block(Hill, 0.03, 7));
    const auto hill = TopWithin(mesh, 0.0, 22.5);
    const auto fine = mesh.FitFreeform(hill, {}, {0.03, Meeting::Apart, 1.0}), rough = mesh.FitFreeform(hill, {}, {0.5, Meeting::Apart, 1.0});
    ASSERT_TRUE(fine.ok && rough.ok);
    EXPECT_LT(rough.value.surface.surface.heights.size(), fine.value.surface.surface.heights.size());
    EXPECT_LE(rough.value.most, 0.5);
    EXPECT_GT(rough.value.most, fine.value.most);
}

TEST(FreeSurfaceTest, APartThatTurnsOverIsDivided) {
    const auto ball = spark3d::test::Scanned(KernelAdapter::MakeSphere(20).value, 1.2, 0.02);
    const scan::ScanMesh mesh(ball);
    std::vector<int> all;
    for (std::size_t t = 0; t < mesh.Corners().size(); ++t) {
        all.push_back(static_cast<int>(t));
    }
    EXPECT_FALSE(mesh.FitFreeform(all, {}, {}).ok);
    const auto pieces = mesh.FreePieces(all);
    EXPECT_GE(pieces.size(), 4U);
    EXPECT_LE(pieces.size(), 16U);
    std::size_t sum = 0;
    for (const auto& piece : pieces) {
        sum += piece.size();
        const auto made = mesh.FitFreeform(piece, {}, {});
        ASSERT_TRUE(made.ok) << made.error;
        EXPECT_LT(made.value.most, 0.05);
    }
    EXPECT_EQ(sum, all.size());
}

TEST(FreeSurfaceTest, TheTextOfAStepNamesItsTriangles) {
    const auto mesh = Block(Hill, 0.0, 0);
    const std::vector<int> some{3, 4, 5, 9, 200, 201};
    const auto text = TextOfTriangles(mesh, {201, 4, 5, 3, 200, 9});
    EXPECT_EQ(TrianglesOfText(mesh, text), some);
    auto other = mesh;
    other.corners.pop_back();
    EXPECT_TRUE(TrianglesOfText(other, text).empty());
    const auto mark = text.substr(0, text.find(' '));
    for (const std::string damaged : {" 4000000000+4000000000", " 1+", " x", " -5+3", " 3"}) {
        EXPECT_TRUE(TrianglesOfText(mesh, mark + damaged).empty()) << damaged;
    }
    EXPECT_TRUE(TrianglesOfText(mesh, "").empty());
}

class FreeStepTest : public testing::Test {
protected:
    void SetUp() override {
        if (!scan::CanFindRegions()) {
            GTEST_SKIP() << "built without CGAL";
        }
    }
    /// Fits the flat surfaces, and gets the freeform regions ready.
    void Scan(const Height& height, unsigned int seed = 7) {
        const auto triangles = Block(height, 0.03, seed, 1.0);
        const scan::ScanMesh mesh(triangles);
        const auto regions = mesh.Find({});
        ASSERT_TRUE(regions.ok) << regions.error;
        FeatureNode f;
        f.type = FeatureType::ImportedBody;
        f.importedBrep = std::make_shared<const std::string>(KernelAdapter::SerializeBrep(kernel::MakeMeshShape(triangles).value).value);
        const auto added = session.AddFeature(f);
        ASSERT_TRUE(added.ok) << added.error;
        request.scanBodyId = added.affectedBodyIds.at(0);
        for (const auto& surface : mesh.Exact(regions.value, {})) {
            if (surface.shape.kind != RegionKind::Plane) {
                continue;
            }
            FeatureNode flat;
            flat.type = FeatureType::FittedSurface;
            flat.plane = {surface.shape.origin, surface.shape.axis, surface.xAxis};
            flat.parameters = {{param::kKind, 0},           {param::kFromU, surface.u0}, {param::kToU, surface.u1},
                               {param::kFromV, surface.v0}, {param::kToV, surface.v1},   {param::kExtendBy, 2.0}};
            const auto made = session.AddFeature(flat);
            ASSERT_TRUE(made.ok) << made.error;
            request.neighborBodyIds.push_back(made.affectedBodyIds.at(0));
            if (surface.shape.origin.z > 15.0 && std::abs(surface.shape.axis.z) > 0.9) {
                top = made.affectedFeatureIds.at(0);
            }
        }
        // With some random errors, a part of the hill passes for round.
        std::vector<int> freeform;
        for (std::size_t t = 0; t < regions.value.of.size(); ++t) {
            if (regions.value.regions[static_cast<std::size_t>(regions.value.of[t])].shape.kind != RegionKind::Plane) {
                freeform.push_back(static_cast<int>(t));
            }
        }
        request.pieces = mesh.FreePieces(freeform);
        reach = mesh.UsualReach();
    }
    kernel::Result<ScanSolid> Close(const FreeSurfaces& freeform) {
        ScanSolidRequest solid;
        solid.scanBodyId = request.scanBodyId;
        solid.surfaceBodyIds = request.neighborBodyIds;
        for (const auto& each : freeform.made) {
            solid.surfaceBodyIds.push_back(each.bodyId);
        }
        solid.tolerance = reach;
        return MakeScanSolid(session, solid);
    }

    DocumentSession session;
    FreeSurfaceRequest request;
    std::string top; // The step of the flat top
    double reach = 0.1;
};

TEST_F(FreeStepTest, ABlockWithASculptedTopBecomesASolid) {
    for (const unsigned int seed : {7U, 8U}) {
        session = DocumentSession();
        request = {};
        Scan(Wavy, seed);
        const auto freeform = MakeFreeSurfaces(session, request);
        ASSERT_TRUE(freeform.ok) << freeform.error;
        EXPECT_EQ(freeform.value.failed, 0) << freeform.value.problem;
        const auto solid = Close(freeform.value);
        ASSERT_TRUE(solid.ok) << solid.error;
        const double truth = VolumeUnder(Wavy);
        EXPECT_NEAR(solid.value.volume, truth, 0.001 * truth) << seed;
        EXPECT_TRUE(session.ValidateBody(solid.value.bodyId).isValid);
    }
}

TEST_F(FreeStepTest, AHillThatRisesOutOfAFlatFaceBecomesPartOfTheSolid) {
    for (const auto meeting : {Meeting::Tangent, Meeting::Curvature}) {
        for (const unsigned int seed : {7U, 8U, 9U}) {
            session = DocumentSession();
            request = {};
            Scan(Hill, seed);
            request.options.meeting = meeting;
            const auto freeform = MakeFreeSurfaces(session, request);
            ASSERT_TRUE(freeform.ok) << freeform.error;
            const auto solid = Close(freeform.value);
            ASSERT_TRUE(solid.ok) << solid.error << " seed " << seed;
            const double truth = VolumeUnder(Hill);
            EXPECT_NEAR(solid.value.volume, truth, 0.001 * truth) << seed;
            EXPECT_TRUE(session.ValidateBody(solid.value.bodyId).isValid);
        }
    }
}

TEST_F(FreeStepTest, FollowsANeighborThatMoves) {
    Scan(Hill);
    const auto freeform = MakeFreeSurfaces(session, request);
    ASSERT_TRUE(freeform.ok) << freeform.error;
    const auto body = freeform.value.made.front().bodyId;
    const auto lowest = [&]() { return KernelAdapter::ComputeBoundingBox(session.GetBodyShape(body).value).value.min.z; };
    EXPECT_NEAR(lowest(), 20.0, 0.02);
    ASSERT_FALSE(top.empty());
    auto flat = session.GetFeature(top);
    ASSERT_TRUE(flat.has_value());
    const double way = flat->plane.normal.z > 0.0 ? 1.0 : -1.0;
    flat->parameters[param::kOffset] = -0.05 * way;
    ASSERT_TRUE(session.UpdateFeature(*flat).ok);
    EXPECT_NEAR(lowest(), 19.95, 0.02);
}

TEST_F(FreeStepTest, StaysTheSameInAFile) {
    Scan(Hill);
    const auto freeform = MakeFreeSurfaces(session, request);
    ASSERT_TRUE(freeform.ok) << freeform.error;
    const auto body = freeform.value.made.front().bodyId;
    const double area = KernelAdapter::ComputeSurfaceArea(session.GetBodyShape(body).value).value;
    const auto features = session.ListFeatures();
    const auto step = std::find_if(features.begin(), features.end(), [](const auto& f) { return f.type == FeatureType::FreeSurface; });
    ASSERT_NE(step, features.end());
    EXPECT_FALSE(step->toolBodyIds.empty());
    const auto path = std::filesystem::path(testing::TempDir()) / "spark3d_free_surface.spark3d";
    ASSERT_TRUE(SaveDocument(session.ExportState(), path).ok);
    const auto saved = LoadDocument(path);
    std::filesystem::remove(path);
    ASSERT_TRUE(saved.ok) << saved.error;
    DocumentSession again;
    ASSERT_TRUE(again.LoadState(saved.value).ok);
    EXPECT_NEAR(KernelAdapter::ComputeSurfaceArea(again.GetBodyShape(body).value).value, area, 1.0e-3);
    // Another limit gives another surface.
    auto changed = *step;
    changed.parameters[param::kLimit] = 0.4;
    ASSERT_TRUE(again.UpdateFeature(changed).ok);
    EXPECT_GT(std::abs(KernelAdapter::ComputeSurfaceArea(again.GetBodyShape(body).value).value - area), 1.0e-3);
}

TEST_F(FreeStepTest, StopsWhenAsked) {
    Scan(Hill);
    const std::atomic<bool> stop{true};
    EXPECT_FALSE(MakeFreeSurfaces(session, request, &stop).ok);
}

} // namespace
