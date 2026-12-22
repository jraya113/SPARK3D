// The sheet metal features in the history of a document. The geometry is tested in sheet_metal_tests.cpp.
#include "sketch_model_fixture.hpp"
#include "spark3d/document/sheet_metal_body.hpp"

#include <algorithm>
#include <map>

namespace {

using namespace spark3d::tests;
using namespace spark3d::document;
using namespace spark3d;

class SheetMetalFeatureTest : public SketchModelTest {
protected:
    FeatureNode Sheet(FeatureType type, const std::string& sketch, std::map<std::string, double> values = {},
                      const std::string& body = {}, const std::string& face = {}) {
        FeatureNode f = From(type, sketch, body);
        f.targetFaceId = face;
        f.parameters = std::move(values);
        return f;
    }

    /// The flat face that looks along `normal` and lies closest to `at`.
    std::string FaceNear(const std::string& body, Vec3 at, Vec3 normal) {
        std::string best;
        double nearest = 1.0e9;
        for (const auto& f : session.ListFaces(body)) {
            const auto& n = f.info.normal;
            const auto& c = f.info.centroid;
            const double d = std::hypot(c.x - at.x, c.y - at.y, c.z - at.z);
            if (n.x * normal.x + n.y * normal.y + n.z * normal.z > 0.99 && d < nearest) {
                nearest = d;
                best = f.id;
            }
        }
        return best;
    }

    std::string EdgeNear(const std::string& body, Vec3 at) {
        std::string best;
        double nearest = 1.0e9;
        for (const auto& e : session.ListEdges(body)) {
            const auto& m = e.info.midpoint;
            if (const double d = std::hypot(m.x - at.x, m.y - at.y, m.z - at.z); d < nearest) {
                nearest = d;
                best = e.id;
            }
        }
        return best;
    }

    /// The longer and the shorter side of the flat pattern, and the number of its bends.
    void ExpectFlat(const std::string& body, double longer, double shorter, std::size_t bends) {
        const auto flat = FlatPatternOf(session, body);
        ASSERT_TRUE(flat.ok) << flat.error;
        EXPECT_NEAR(std::max(flat.value.lengthMm, flat.value.widthMm), longer, 0.01);
        EXPECT_NEAR(std::min(flat.value.lengthMm, flat.value.widthMm), shorter, 0.01);
        EXPECT_EQ(flat.value.bends.size(), bends);
    }

    const Vec3 up{0, 0, 1};
};

TEST_F(SheetMetalFeatureTest, FaceTakesTheOutlineOfASketchAndGrowsATab) {
    const auto outline = Sketch(Drawing().Rect({0, 0}, {80, 40}).Circle({20, 20}, 5));
    const auto body = BodyOf(Add(Sheet(FeatureType::SheetMetalFace, outline, {{"thickness", 2}})));
    EXPECT_NEAR(Volume(body), (3200 - 25 * kPi) * 2, 1.0e-3);
    EXPECT_NEAR(session.GetBodyBoundingBox(body).value.max.z, 2, 1.0e-5);

    const auto tab = Sketch(Drawing().Rect({80, 10}, {100, 30}), StandardPlane::XY, 2);
    Add(Sheet(FeatureType::SheetMetalFace, tab, {{"thickness", 9}}, body));
    EXPECT_NEAR(Volume(body), (3600 - 25 * kPi) * 2, 1.0e-3) << "a tab is as thick as its sheet";
    const auto rule = FindSheetMetalRule(session.ListFeatures(), body);
    ASSERT_TRUE(rule.has_value());
    EXPECT_DOUBLE_EQ(rule->thicknessMm, 2.0);

    const auto inside = Sketch(Drawing().Rect({40, 10}, {50, 20}), StandardPlane::XY, 2);
    EXPECT_NE(Fails(Sheet(FeatureType::SheetMetalFace, inside, {}, body)).find("nothing would change"), std::string::npos);
    const auto apart = Sketch(Drawing().Rect({200, 0}, {210, 10}), StandardPlane::XY, 2);
    Fails(Sheet(FeatureType::SheetMetalFace, apart, {}, body));
}

TEST_F(SheetMetalFeatureTest, ContourFlangeMakesASheetThatTakesMoreFolds) {
    const auto section = Sketch(Drawing().Chain({{0, 30}, {0, 0}, {60, 0}}, false));
    const auto id = Add(Sheet(FeatureType::SheetMetalContour, section, {{"thickness", 2}, {"width", 40}, {"bendRadius", 3}, {"kFactor", 0.5}}));
    const auto body = BodyOf(id);
    const double allowance = kPi / 2 * 4;
    ExpectFlat(body, 25 + 55 + allowance, 40, 1);
    ASSERT_TRUE(session.SetParameter(id, param::kBendRadius, 5).ok);
    ExpectFlat(body, 23 + 53 + kPi / 2 * 6, 40, 1);

    FeatureNode hem;
    hem.type = FeatureType::SheetMetalFlange;
    hem.targetBodyId = body;
    hem.targetEdgeIds = {EdgeNear(body, {60, 0, 20})};
    hem.parameters = {{"length", 20}};
    Add(hem);
    const auto flat = FlatPatternOf(session, body);
    ASSERT_TRUE(flat.ok) << flat.error;
    ASSERT_EQ(flat.value.bends.size(), 2u);
    EXPECT_NEAR(flat.value.bends[1].radiusMm, 5, 1.0e-6) << "the flange takes the radius of its sheet";

    Fails(Sheet(FeatureType::SheetMetalContour, Sketch(Drawing().Rect({0, 0}, {30, 30}))));
    Fails(Sheet(FeatureType::SheetMetalContour, "feat_99"));
}

TEST_F(SheetMetalFeatureTest, FoldKeepsTheFlatPatternAndItsFaces) {
    const auto body = BodyOf(Add(Sheet(FeatureType::SheetMetalFace, Sketch(Drawing().Rect({0, 0}, {100, 40})))));
    const auto line = Sketch(Drawing().Chain({{60, 0}, {60, 40}}, false), StandardPlane::XY, 2);
    const auto fold = Add(Sheet(FeatureType::SheetMetalFold, line, {{"angleDeg", 90}}, body, FaceNear(body, {50, 20, 2}, up)));
    ExpectFlat(body, 100, 40, 1);
    EXPECT_GT(session.GetBodyBoundingBox(body).value.max.z, 50);
    ASSERT_TRUE(session.SetParameter(fold, param::kFlipped, 1).ok);
    EXPECT_LT(session.GetBodyBoundingBox(body).value.min.z, -50);

    // A hole that is added after the fold stays where it is when the angle changes.
    FeatureNode hole;
    hole.type = FeatureType::Hole;
    hole.targetBodyId = body;
    hole.targetFaceId = FaceNear(body, {80, 20, 2}, up);
    hole.parameters = {{"diameter", 6}, {"throughAll", 1}};
    Add(hole);
    ASSERT_TRUE(session.SetParameter(fold, param::kAngleDeg, 45).ok);
    ExpectFlat(body, 100, 40, 1);
    ASSERT_TRUE(session.Rebuild().ok);

    const auto two = Sketch(Drawing().Chain({{80, 0}, {80, 40}, {90, 40}}, false), StandardPlane::XY, 2);
    EXPECT_NE(Fails(Sheet(FeatureType::SheetMetalFold, two, {}, body, FaceNear(body, {80, 20, 2}, up))).find("exactly one line"),
              std::string::npos);
}

TEST_F(SheetMetalFeatureTest, RipMakesATubeUnfold) {
    const auto body = BodyOf(Add(Extrude(Sketch(Drawing().Circle({0, 0}, 20).Circle({0, 0}, 18)), ExtrudeExtent::Distance)));
    EXPECT_FALSE(FlatPatternOf(session, body).ok);
    const auto at = [&](double x, double z) { return On(StandardPlane::XZ, {x, 0, z}); };
    const auto line = Sketch(Drawing().Chain({at(0, 0), at(0, 10)}, false), StandardPlane::XZ, 30);
    std::string outer;
    double radius = 0;
    for (const auto& f : session.ListFaces(body)) {
        if (f.info.surfaceType == kernel::FaceSurfaceType::Cylinder && f.info.area > radius) {
            radius = f.info.area;
            outer = f.id;
        }
    }
    Add(Sheet(FeatureType::SheetMetalRip, line, {{"gap", 1}}, body, outer));
    const auto flat = FlatPatternOf(session, body);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_NEAR(std::max(flat.value.lengthMm, flat.value.widthMm), 2 * kPi * 18.88 - 1, 0.1);
}

TEST_F(SheetMetalFeatureTest, CornerClosesTwoWalls) {
    const auto body = BodyOf(Add(Sheet(FeatureType::SheetMetalFace, Sketch(Drawing().Rect({0, 0}, {100, 50})))));
    for (const Vec3 at : {Vec3{100, 25, 2}, Vec3{50, 0, 2}}) {
        FeatureNode flange;
        flange.type = FeatureType::SheetMetalFlange;
        flange.targetBodyId = body;
        flange.targetEdgeIds = {EdgeNear(body, at)};
        flange.parameters = {{"length", 25}};
        Add(flange);
    }
    const double before = Volume(body);
    FeatureNode corner;
    corner.type = FeatureType::SheetMetalCorner;
    corner.targetBodyId = body;
    corner.targetFaceIds = {FaceNear(body, {103, 0, 14}, {0, -1, 0})};
    EXPECT_NE(Fails(corner).find("two walls"), std::string::npos);
    corner.targetFaceIds.push_back(FaceNear(body, {100, -3, 14}, {1, 0, 0}));
    const auto id = Add(corner);
    const double mitered = Volume(body);
    EXPECT_GT(mitered, before);
    ASSERT_TRUE(session.SetParameter(id, param::kKind, 1).ok);
    EXPECT_NE(Volume(body), mitered);
    const auto flat = FlatPatternOf(session, body);
    EXPECT_TRUE(flat.ok) << flat.error;
}

TEST_F(SheetMetalFeatureTest, ConvertedSolidIsASheetInTheFile) {
    const auto body = Box(80, 60, 30);
    FeatureNode convert;
    convert.type = FeatureType::SheetMetalConvert;
    convert.targetBodyId = body;
    EXPECT_NE(Fails(convert).find("Select a face"), std::string::npos);
    convert.targetFaceId = FaceNear(body, {40, 30, 0}, {0, 0, -1});
    convert.targetEdgeIds = {EdgeNear(body, {40, 0, 0}), EdgeNear(body, {40, 60, 0})};
    convert.parameters = {{"thickness", 1.5}, {"bendRadius", 1}, {"kFactor", 0.4}};
    Add(convert);
    const double allowance = kPi / 2 * 1.6;
    ExpectFlat(body, 60 - 5 + 2 * (allowance + 27.5), 80, 2);
    const auto rule = FindSheetMetalRule(session.ListFeatures(), body);
    ASSERT_TRUE(rule.has_value());
    EXPECT_DOUBLE_EQ(rule->thicknessMm, 1.5);
    // A change of the solid goes through.
    ASSERT_TRUE(session.SetParameter("feat_1", "dx", 100).ok);
    ExpectFlat(body, 60 - 5 + 2 * (allowance + 27.5), 100, 2);
}

} // namespace
