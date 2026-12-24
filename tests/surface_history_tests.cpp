// Surfaces in the history of a document. The geometry is tested in surface_features_tests.cpp.
#include "sketch_model_fixture.hpp"
#include "spark3d/document/document_file.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>
#include <limits>
#include <map>
#include <numbers>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::tests;
using namespace spark3d::document;
using namespace spark3d;

class SurfaceHistoryTest : public SketchModelTest {
protected:
    double Area(const std::string& body) {
        return kernel::KernelAdapter::ComputeSurfaceArea(session.GetBodyShape(body).value).value;
    }
    bool IsSolid(const std::string& body) { return session.ValidateBody(body).solidCount > 0; }
    /// A flat surface over the ground, `width` along X and `length` along Y.
    /// The horizontal axis of a sketch on the XZ plane runs against X.
    std::string Plate(double width, double length) {
        auto f = Extrude(Sketch(Drawing().Chain({{0, 0}, {-width, 0}}, false), StandardPlane::XZ, 0), ExtrudeExtent::Distance);
        f.parameters[param::kDistance] = length;
        f.parameters[param::kSurface] = 1;
        return BodyOf(Add(f));
    }
    FeatureNode On(FeatureType type, const std::string& body, std::map<std::string, double> values = {}) {
        FeatureNode f;
        f.type = type;
        f.targetBodyId = body;
        f.parameters = std::move(values);
        return f;
    }
    std::vector<std::string> EdgesWhere(const std::string& body, const std::function<bool(const Vec3&)>& test) {
        std::vector<std::string> ids;
        for (const auto& e : session.ListEdges(body)) {
            if (test(e.info.start) && test(e.info.midpoint) && test(e.info.end)) {
                ids.push_back(e.id);
            }
        }
        return ids;
    }
};

TEST_F(SurfaceHistoryTest, SketchFeaturesMakeSurfaces) {
    const auto open = Sketch(Drawing().Chain({{10, 0}, {10, 30}, {25, 30}}, false));
    auto extrude = Extrude(open, ExtrudeExtent::Distance);
    extrude.parameters[param::kDistance] = 20;
    EXPECT_FALSE(session.AddFeature(extrude).ok) << "an open sketch has no area";
    extrude.parameters[param::kSurface] = 1;
    extrude.parameters[param::kSide] = static_cast<double>(ExtrudeSide::BothSides);
    const auto id = Add(extrude);
    EXPECT_NEAR(Area(BodyOf(id)), 45.0 * 20.0, 1.0e-3);
    EXPECT_FALSE(IsSolid(BodyOf(id)));
    EXPECT_NEAR(session.GetBodyBoundingBox(BodyOf(id)).value.min.z, -10.0, 1.0e-3);
    ASSERT_TRUE(session.SetParameter(id, param::kDistance, 30).ok);
    EXPECT_NEAR(Area(BodyOf(id)), 45.0 * 30.0, 1.0e-3);
    extrude.parameters[param::kTaperDeg] = 5;
    EXPECT_NE(Fails(extrude).find("straight to a distance"), std::string::npos);

    auto revolve = From(FeatureType::RevolveSketch, open);
    revolve.parameters = {{param::kAngleDeg, 360}, {param::kAxisLine, kSketchAxisV}, {param::kSurface, 1}};
    EXPECT_NEAR(Area(BodyOf(Add(revolve))), 2 * kPi * 10 * 30 + kPi * (625 - 100), 0.01);

    FeatureNode loft;
    loft.type = FeatureType::LoftSketch;
    loft.referenceFeatureIds = {Sketch(Drawing().Circle({100, 0}, 20)), Sketch(Drawing().Circle({100, 0}, 10), StandardPlane::XY, 30)};
    loft.parameters = {{param::kRuled, 1}, {param::kSurface, 1}};
    EXPECT_NEAR(Area(BodyOf(Add(loft))), kPi * 30 * std::hypot(10.0, 30.0), 0.01);

    auto sweep = From(FeatureType::SweepSketch, Sketch(Drawing().Chain({{-5, 0}, {5, 0}}, false), StandardPlane::XZ, 0));
    sweep.referenceFeatureIds = {Sketch(Drawing().Chain({{0, 0}, {0, 60}}, false))};
    sweep.parameters = {{param::kSurface, 1}};
    EXPECT_NEAR(Area(BodyOf(Add(sweep))), 600.0, 1.0e-2);
}

TEST_F(SurfaceHistoryTest, SurfacesAreExtendedTrimmedAndThickened) {
    const auto plate = Plate(50, 30);
    auto extend = On(FeatureType::ExtendEdges, plate, {{param::kDistance, 10}});
    extend.targetEdgeIds = EdgesWhere(plate, [](const Vec3& p) { return std::abs(p.x) < 1.0e-6; });
    ASSERT_EQ(extend.targetEdgeIds.size(), 1u);
    const auto extended = Add(extend);
    EXPECT_NEAR(Area(plate), 1800.0, 1.0e-3);

    auto trim = On(FeatureType::TrimSurface, plate, {{param::kPlane, static_cast<double>(StandardPlane::YZ)}});
    const auto byPlane = Add(trim);
    const double one = Area(plate);
    ASSERT_TRUE(session.SetParameter(byPlane, param::kFlipped, 1).ok);
    EXPECT_NEAR(std::min(one, Area(plate)), 300.0, 1.0e-3);
    EXPECT_NEAR(std::max(one, Area(plate)), 1500.0, 1.0e-3);
    ASSERT_TRUE(session.Undo().ok);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(Area(plate), 1800.0, 1.0e-3);

    trim.parameters.clear();
    trim.referenceFeatureId = Sketch(Drawing().Circle({20, 15}, 5));
    Add(trim);
    EXPECT_NEAR(Area(plate), 1800.0 - 25 * kPi, 1.0e-3) << "a closed outline cuts a hole";

    auto thicken = On(FeatureType::ThickenFace, plate, {{param::kThickness, 2}, {param::kSymmetric, 1}});
    thicken.targetFaceIds = {session.ListFaces(plate).front().id};
    const auto solid = BodyOf(Add(thicken));
    EXPECT_TRUE(IsSolid(solid));
    EXPECT_NEAR(Volume(solid), 2 * (1800.0 - 25 * kPi), 0.01);
    EXPECT_NEAR(session.GetBodyBoundingBox(solid).value.min.z, -1.0, 1.0e-3);

    ASSERT_TRUE(session.SetParameter(extended, param::kDistance, 20).ok);
    EXPECT_NEAR(Volume(solid), 2 * (2100.0 - 25 * kPi), 0.01) << "later features follow";
}

TEST_F(SurfaceHistoryTest, FacesAndEdgesOfASolidGiveSurfaces) {
    const auto box = BodyOf(Add([&] {
        auto f = Extrude(Sketch(Drawing().Rect({0, 0}, {40, 30})), ExtrudeExtent::Distance);
        f.parameters[param::kDistance] = 20;
        return f;
    }()));
    const auto top = FaceWhere(box, [](const kernel::FaceInfo& f) { return f.normal.z > 0.9; });
    auto offset = On(FeatureType::OffsetSurface, box, {{param::kDistance, 5}});
    offset.targetFaceIds = {top};
    const auto above = BodyOf(Add(offset));
    EXPECT_NEAR(Area(above), 1200.0, 1.0e-3);
    EXPECT_NEAR(session.GetBodyBoundingBox(above).value.min.z, 25.0, 1.0e-3);

    auto ruled = On(FeatureType::RuledSurface, box, {{param::kKind, static_cast<double>(RuledKind::AlongAxis)},
                                                     {param::kAxis, 2}, {param::kLength, 10}});
    ruled.targetEdgeIds = EdgesWhere(box, [](const Vec3& p) { return std::abs(p.z - 20) < 1.0e-6; });
    ASSERT_EQ(ruled.targetEdgeIds.size(), 4u);
    const auto collar = Add(ruled);
    EXPECT_NEAR(Area(BodyOf(collar)), 1400.0, 1.0e-3);
    ASSERT_TRUE(session.SetParameter(collar, param::kFlipped, 1).ok);
    EXPECT_NEAR(session.GetBodyBoundingBox(BodyOf(collar)).value.min.z, 10.0, 1.0e-3);

    auto patch = On(FeatureType::BoundaryPatch, box);
    patch.targetEdgeIds = ruled.targetEdgeIds;
    EXPECT_NEAR(Area(BodyOf(Add(patch))), 1200.0, 1.0e-3);
}

TEST_F(SurfaceHistoryTest, AFaceTakesTheShapeOfASurface) {
    const auto box = BodyOf(Add([&] {
        auto f = Extrude(Sketch(Drawing().Rect({0, 0}, {40, 30})), ExtrudeExtent::Distance);
        f.parameters[param::kDistance] = 20;
        return f;
    }()));
    auto roof = Extrude(Sketch(Drawing().Chain({{10, 25}, {-20, 35}, {-50, 25}}, false), StandardPlane::XZ, -10), ExtrudeExtent::Distance);
    roof.parameters[param::kDistance] = 60;
    roof.parameters[param::kSurface] = 1;
    const auto surface = BodyOf(Add(roof));
    auto replace = On(FeatureType::ReplaceFace, box);
    replace.targetFaceId = FaceWhere(box, [](const kernel::FaceInfo& f) { return f.normal.z > 0.9; });
    EXPECT_NE(Fails(replace).find("Select the surface"), std::string::npos);
    replace.toolBodyId = surface;
    Add(replace);
    const double low = 25 + 10.0 / 3;
    EXPECT_NEAR(Volume(box), 40 * 30 * (low + 35) / 2, 0.01);
    EXPECT_FALSE(IsSolid(surface)) << "the surface stays";

    ASSERT_TRUE(session.Rebuild().ok);
    EXPECT_NEAR(Volume(box), 40 * 30 * (low + 35) / 2, 0.01);
}

TEST_F(SurfaceHistoryTest, BlendsAndMatchesFollowTheirEdges) {
    const auto low = Plate(30, 40);
    const auto side = [&](const std::string& body, double x) {
        return EdgesWhere(body, [x](const Vec3& p) { return std::abs(p.x - x) < 1.0e-6; });
    };
    auto f = Extrude(Sketch(Drawing().Chain({{-50, 20}, {-80, 20}}, false), StandardPlane::XZ, 0), ExtrudeExtent::Distance);
    f.parameters[param::kDistance] = 40;
    f.parameters[param::kSurface] = 1;
    const auto high = BodyOf(Add(f));

    auto blend = On(FeatureType::BlendSurface, low, {{param::kSmoothness, 0}, {param::kSmoothness2, 0}});
    blend.targetEdgeIds = side(low, 30);
    blend.toolBodyId = high;
    EXPECT_NE(Fails(blend).find("other side"), std::string::npos);
    blend.toolEdgeIds = side(high, 50);
    ASSERT_EQ(blend.toolEdgeIds.size(), 1u);
    const auto id = Add(blend);
    EXPECT_NEAR(Area(BodyOf(id)), 40.0 * std::hypot(20.0, 20.0), 1.0e-3);
    ASSERT_TRUE(session.SetParameter(id, param::kSmoothness, 2).ok);
    ASSERT_TRUE(session.SetParameter(id, param::kSmoothness2, 3).ok);
    EXPECT_GT(Area(BodyOf(id)), 40.0 * std::hypot(20.0, 20.0) + 1.0);
    EXPECT_FALSE(IsSolid(BodyOf(id)));

    auto match = On(FeatureType::MatchSurface, high, {{param::kSmoothness, 2}, {param::kReachPercent, 60}});
    match.targetEdgeIds = side(high, 50);
    match.toolBodyId = low;
    match.toolEdgeIds = side(low, 30);
    Add(match);
    EXPECT_NEAR(session.GetBodyBoundingBox(high).value.min.x, 30.0, 0.01);
    EXPECT_NEAR(session.GetBodyBoundingBox(high).value.max.x, 80.0, 0.01);

    // A saved document keeps the edges of the second body.
    const auto path = std::filesystem::temp_directory_path() / "spark3d_blend.spark3d";
    ASSERT_TRUE(SaveDocument(session.ExportState(), path).ok);
    const auto saved = LoadDocument(path);
    ASSERT_TRUE(saved.ok) << saved.error;
    DocumentSession again;
    ASSERT_TRUE(again.LoadState(saved.value).ok);
    std::filesystem::remove(path);
    const auto features = again.ListFeatures();
    EXPECT_EQ(features.back().toolEdgeIds, match.toolEdgeIds);
    EXPECT_TRUE(again.Rebuild().ok);
}

TEST_F(SurfaceHistoryTest, HealingJoinsBodiesAndPatchesHoles) {
    auto f = Extrude(Sketch(Drawing().Rect({0, 0}, {30, 20}), StandardPlane::XY, 0), ExtrudeExtent::Distance);
    f.parameters[param::kDistance] = 10;
    f.parameters[param::kSurface] = 1; // Open above and below
    const auto walls = BodyOf(Add(f));
    ASSERT_FALSE(IsSolid(walls));
    FeatureNode heal;
    heal.type = FeatureType::HealSurfaces;
    Fails(heal);
    heal.toolBodyIds = {walls};
    heal.parameters = {{param::kGap, 0.1}, {param::kHoleSize, 0.0}};
    const auto id = Add(heal);
    EXPECT_FALSE(IsSolid(BodyOf(id)));
    ASSERT_TRUE(session.SetParameter(id, param::kHoleSize, 40).ok);
    EXPECT_TRUE(IsSolid(BodyOf(id)));
    EXPECT_NEAR(kernel::KernelAdapter::ComputeVolume(session.GetBodyShape(BodyOf(id)).value).value, 6000.0, 1.0e-6);
    EXPECT_EQ(session.ListBodies().size(), 1u);
}

TEST_F(SurfaceHistoryTest, ControlPointsBendAFaceAndAreSaved) {
    const auto plate = Plate(60, 40);
    auto bend = On(FeatureType::ControlPoints, plate, {{param::kPointsAcross, 5}, {param::kPointsAlong, 5}, {param::kBorders, 1}});
    Fails(bend);
    bend.targetFaceId = session.ListFaces(plate).front().id;
    bend.pointMoves = {{9, 2, {0, 0, 5}}};
    Fails(bend);
    bend.pointMoves = {{2, 2, {0, 0, 9}}};
    const auto id = Add(bend);
    const auto height = [&](const DocumentSession& s) { return s.GetBodyBoundingBox(plate).value.max.z; };
    EXPECT_GT(height(session), 2.0);
    EXPECT_LT(height(session), 9.0);
    EXPECT_NEAR(session.GetBodyBoundingBox(plate).value.max.x, 60.0, 0.01);

    const auto path = std::filesystem::temp_directory_path() / "spark3d_control_points.spark3d";
    ASSERT_TRUE(SaveDocument(session.ExportState(), path).ok);
    const auto saved = LoadDocument(path);
    std::filesystem::remove(path);
    ASSERT_TRUE(saved.ok) << saved.error;
    DocumentSession again;
    ASSERT_TRUE(again.LoadState(saved.value).ok);
    EXPECT_EQ(again.ListFeatures().back().pointMoves, bend.pointMoves);
    ASSERT_TRUE(again.Rebuild().ok);
    EXPECT_NEAR(height(again), height(session), 1.0e-6);

    ASSERT_TRUE(session.SetSuppressed(id, true).ok);
    EXPECT_NEAR(height(session), 0.0, 1.0e-3);
}

TEST_F(SurfaceHistoryTest, SurfacesAreRestoredTakenApartAndTurned) {
    const auto plate = Plate(50, 30);
    auto trim = On(FeatureType::TrimSurface, plate);
    trim.referenceFeatureId = Sketch(Drawing().Circle({20, 15}, 5));
    const auto cut = Add(trim);
    if (Area(plate) < 100.0) {
        ASSERT_TRUE(session.SetParameter(cut, param::kFlipped, 1).ok);
    }
    ASSERT_NEAR(Area(plate), 1500.0 - 25 * kPi, 1.0e-3);
    auto untrim = On(FeatureType::Untrim, plate);
    EXPECT_NE(Fails(untrim).find("Select a face"), std::string::npos);
    untrim.targetFaceIds = {session.ListFaces(plate).front().id};
    Add(untrim);
    EXPECT_NEAR(Area(plate), 1500.0, 1.0e-3);

    const auto normal = session.ListFaces(plate).front();
    Add(On(FeatureType::ReverseNormal, plate));
    EXPECT_NEAR(session.ListFaces(plate).front().info.normal.z, -normal.info.normal.z, 1.0e-9);
    EXPECT_EQ(session.ListFaces(plate).front().id, normal.id);

    auto solid = Extrude(Sketch(Drawing().Rect({100, 0}, {140, 30})), ExtrudeExtent::Distance);
    solid.parameters[param::kDistance] = 20;
    const auto box = BodyOf(Add(solid));
    EXPECT_NE(Fails(On(FeatureType::ReverseNormal, box)).find("Only surfaces"), std::string::npos);
    auto apart = On(FeatureType::Unstitch, box);
    for (const auto& face : session.ListFaces(box)) {
        if (std::abs(face.info.normal.z) > 0.9) {
            apart.targetFaceIds.push_back(face.id);
        }
    }
    const auto id = Add(apart);
    EXPECT_NEAR(Area(box), 2800.0, 1.0e-3);
    EXPECT_FALSE(IsSolid(box));
    EXPECT_NEAR(Area(BodyOf(id)), 1200.0, 1.0e-3);
    ASSERT_EQ(session.ListBodies().size(), 4u);
    ASSERT_TRUE(session.Rebuild().ok);
    EXPECT_EQ(session.ListBodies().size(), 4u);
    EXPECT_NEAR(Area(box), 2800.0, 1.0e-3);
}

/// The size of a piece of an exact surface, in the numbers that a FittedSurface keeps
struct Piece {
    const char* what;
    std::map<std::string, double> values;
    double area;
};

TEST_F(SurfaceHistoryTest, ExactSurfacesKeepTheirSizes) {
    constexpr double kPi = std::numbers::pi;
    const std::vector<Piece> pieces{
        {"plane", {{param::kKind, 0}, {param::kFromU, -10}, {param::kToU, 20}, {param::kFromV, 0}, {param::kToV, 5}}, 150.0},
        {"larger plane", {{param::kKind, 0}, {param::kFromU, 0}, {param::kToU, 10}, {param::kFromV, 0}, {param::kToV, 10}, {param::kExtendBy, 5}}, 400.0},
        {"cylinder", {{param::kKind, 1}, {param::kDiameter, 20}, {param::kFromU, 0}, {param::kToU, 180}, {param::kFromV, 0}, {param::kToV, 30}}, 300 * kPi},
        {"whole cylinder", {{param::kKind, 1}, {param::kDiameter, 20}, {param::kFromU, 30}, {param::kToU, 390}, {param::kFromV, 0}, {param::kToV, 30}, {param::kExtendBy, 5}}, 800 * kPi},
        {"cone", {{param::kKind, 2}, {param::kAngleDeg, 90}, {param::kFromU, 0}, {param::kToU, 360}, {param::kFromV, 10}, {param::kToV, 20}}, 300 * kPi * std::sqrt(2.0)},
        {"cone to its tip", {{param::kKind, 2}, {param::kAngleDeg, 90}, {param::kFromU, 0}, {param::kToU, 360}, {param::kFromV, 0}, {param::kToV, 10}}, 100 * kPi * std::sqrt(2.0)},
        {"half ball", {{param::kKind, 3}, {param::kDiameter, 20}, {param::kFromU, 0}, {param::kToU, 360}, {param::kFromV, 0}, {param::kToV, 90}}, 200 * kPi},
        {"ring", {{param::kKind, 4}, {param::kDiameter, 40}, {param::kRadius, 5}, {param::kFromU, 0}, {param::kToU, 360}, {param::kFromV, 0}, {param::kToV, 360}}, 400 * kPi * kPi},
        // The area of a tube is 2 pi r (R v + r sin v).
        {"rounded pin", {{param::kKind, 4}, {param::kDiameter, 4}, {param::kRadius, 3}, {param::kFromU, 0}, {param::kToU, 360}, {param::kFromV, 360}, {param::kToV, 450}}, 6 * kPi * (kPi + 3)},
        {"rounded pin without an end", {{param::kKind, 4}, {param::kDiameter, 6}, {param::kRadius, 3}, {param::kFromU, 0}, {param::kToU, 360}, {param::kFromV, 0}, {param::kToV, 90}}, 6 * kPi * (1.5 * kPi + 3)},
    };
    for (const auto& piece : pieces) {
        for (const double inward : {0.0, 1.0}) {
            FeatureNode f;
            f.type = FeatureType::FittedSurface;
            f.plane = {{5, 6, 7}, {0.6, 0, 0.8}, {0.8, 0, -0.6}};
            f.parameters = piece.values;
            if (inward > 0.0) {
                f.parameters[param::kFlipped] = inward;
            }
            const auto made = session.AddFeature(f);
            ASSERT_TRUE(made.ok) << piece.what << ": " << made.error;
            EXPECT_NEAR(Area(made.affectedBodyIds.at(0)), piece.area, 1.0e-4 * piece.area) << piece.what;
            EXPECT_FALSE(IsSolid(made.affectedBodyIds.at(0))) << piece.what;
        }
    }
}

TEST_F(SurfaceHistoryTest, AnExactSurfaceIsChangedAndSaved) {
    FeatureNode f;
    f.type = FeatureType::FittedSurface;
    f.plane = {{1, 2, 3}, {0, 0, 1}, {1, 0, 0}};
    f.parameters = {{param::kKind, 1}, {param::kDiameter, 7.98}, {param::kToU, 360}, {param::kToV, 10}, {param::kFlipped, 1}};
    const auto id = Add(f);
    const auto body = BodyOf(id);
    ASSERT_TRUE(session.SetParameter(id, param::kDiameter, 8).ok);
    EXPECT_NEAR(session.GetBodyBoundingBox(body).value.SizeX(), 8.0, 1.0e-3);
    for (const auto& [name, wrong] : std::vector<std::pair<std::string_view, double>>{{param::kDiameter, 0.0}, {param::kDiameter, -3.0}, {param::kToV, -1.0}}) {
        const auto refused = session.SetParameter(id, name, wrong);
        EXPECT_FALSE(refused.ok) << name;
        EXPECT_FALSE(refused.error.empty());
    }
    const auto path = (std::filesystem::temp_directory_path() / "spark3d_exact_surface.spark3d").string();
    ASSERT_TRUE(SaveDocument(session.ExportState(), path).ok);
    const auto saved = LoadDocument(path);
    std::filesystem::remove(path);
    ASSERT_TRUE(saved.ok) << saved.error;
    DocumentSession again;
    ASSERT_TRUE(again.LoadState(saved.value).ok);
    ASSERT_TRUE(again.SetParameter(id, param::kDiameter, 12).ok);
    const auto box = again.GetBodyBoundingBox(body).value;
    EXPECT_NEAR(box.SizeX(), 12.0, 1.0e-3);
    EXPECT_NEAR(box.min.z, 3.0, 1.0e-3);
    EXPECT_NEAR(box.max.z, 13.0, 1.0e-3);
}

TEST_F(SurfaceHistoryTest, SizesOfAnExactSurfaceThatCannotBe) {
    const std::vector<std::map<std::string, double>> wrong{
        {{param::kKind, 2}, {param::kAngleDeg, 180}, {param::kToV, 10}},
        {{param::kKind, 2}, {param::kAngleDeg, 0}, {param::kToV, 10}},
        {{param::kKind, 4}, {param::kDiameter, 10}, {param::kRadius, 0}, {param::kToV, 360}},
        {{param::kKind, 4}, {param::kDiameter, 10}, {param::kRadius, 6}, {param::kFromV, 170}, {param::kToV, 190}}, // Past the axis
        {{param::kKind, 0}, {param::kFromU, 5}, {param::kToU, 5}},
        {{param::kKind, 1}, {param::kDiameter, std::numeric_limits<double>::quiet_NaN()}, {param::kToV, 10}},
        {{param::kKind, 1}, {param::kDiameter, 10}, {param::kToV, std::numeric_limits<double>::infinity()}},
    };
    for (std::size_t i = 0; i < wrong.size(); ++i) {
        FeatureNode f;
        f.type = FeatureType::FittedSurface;
        f.plane = {{0, 0, 0}, {0, 0, 1}, {1, 0, 0}};
        f.parameters = wrong[i];
        const auto made = session.AddFeature(f);
        EXPECT_FALSE(made.ok) << i;
        EXPECT_FALSE(made.error.empty()) << i;
    }
    EXPECT_TRUE(session.ListFeatures().empty());
}

} // namespace
