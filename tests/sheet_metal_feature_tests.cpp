// The sheet metal features in the history of a document. The geometry is tested in sheet_metal_tests.cpp.
#include "sketch_model_fixture.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/document/sheet_metal_style.hpp"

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

TEST_F(SheetMetalFeatureTest, SheetsFollowTheRuleOfThePart) {
    const auto id = Add(Sheet(FeatureType::SheetMetalFace, Sketch(Drawing().Rect({0, 0}, {100, 40}))));
    const auto body = BodyOf(id);
    FeatureNode f;
    f.type = FeatureType::SheetMetalFlange;
    f.targetBodyId = body;
    f.targetEdgeIds = {EdgeNear(body, {100, 20, 2})};
    f.parameters = {{"length", 20}, {param::kBendRadius, FindSheetMetalRule(session.ListFeatures(), body)->bendRadiusMm}};
    const auto flange = Add(f);
    const double before = session.GetBodyVolume(body).value;
    EXPECT_FALSE(SheetMetalStyleOf(session));
    EXPECT_FALSE(FollowsSheetMetalStyle(session.ListFeatures(), body));
    EXPECT_EQ(SheetsWithoutStyle(session).size(), 1u);

    auto style = CommonSheetMetalStyles().at(1);
    style.values[kSheetThickness] = "3";
    style.values[kSheetBendRadius] = "SheetThickness * 2";
    // A rule alone leaves the sheets as they are.
    ASSERT_TRUE(UseSheetMetalStyle(session, style, false).ok);
    EXPECT_NEAR(session.GetBodyVolume(body).value, before, 1.0e-6);
    ASSERT_TRUE(session.Undo());
    EXPECT_FALSE(SheetMetalStyleOf(session)) << "one step takes back the parameters and the rule";

    const auto used = UseSheetMetalStyle(session, style, true);
    ASSERT_TRUE(used.ok) << used.error;
    EXPECT_EQ(SheetMetalStyleOf(session), style);
    EXPECT_TRUE(SheetsWithoutStyle(session).empty());
    EXPECT_TRUE(FollowsSheetMetalStyle(session.ListFeatures(), body));
    const auto rule = FindSheetMetalRule(session.ListFeatures(), body);
    ASSERT_TRUE(rule);
    EXPECT_NEAR(rule->thicknessMm, 3, 1.0e-9);
    EXPECT_NEAR(rule->bendRadiusMm, 6, 1.0e-9);
    EXPECT_NEAR(rule->kFactor, 0.41, 1.0e-9);
    EXPECT_NEAR(session.GetFeature(flange)->parameters.at(param::kBendRadius), 6, 1.0e-9);
    auto flat = FlatPatternOf(session, body);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_NEAR(flat.value.bends.at(0).radiusMm, 6, 1.0e-6);

    // Later changes of a parameter belong to the rule.
    ASSERT_TRUE(session.SetGlobalParameters({{kSheetThickness, "1"}}).ok);
    EXPECT_EQ(SheetMetalStyleOf(session)->values.at(kSheetThickness), "1");
    EXPECT_NEAR(FindSheetMetalRule(session.ListFeatures(), body)->bendRadiusMm, 2, 1.0e-9);
    ASSERT_TRUE(session.Undo());
    ASSERT_TRUE(session.Undo());
    EXPECT_NEAR(session.GetBodyVolume(body).value, before, 1.0e-6);

    style.values.erase(kSheetGap);
    EXPECT_FALSE(UseSheetMetalStyle(session, style, true).ok);
}

TEST(SheetMetalStyleTest, RulesAreKeptAsText) {
    const auto styles = CommonSheetMetalStyles();
    EXPECT_EQ(ReadSheetMetalStyles(WriteSheetMetalStyles(styles)), styles);
    EXPECT_TRUE(ReadSheetMetalStyles("").empty());
    EXPECT_TRUE(ReadSheetMetalStyles("[{\"name\": 3}, 7]").empty());
    auto broken = styles;
    broken[0].relief = 9;
    broken[1].values.clear();
    EXPECT_EQ(ReadSheetMetalStyles(WriteSheetMetalStyles(broken)).size(), styles.size() - 2);
}

TEST_F(SheetMetalFeatureTest, FlangeHeightIsMeasuredAsChosen) {
    const auto body = BodyOf(Add(Sheet(FeatureType::SheetMetalFace, Sketch(Drawing().Rect({0, 0}, {100, 40})))));
    FeatureNode f;
    f.type = FeatureType::SheetMetalFlange;
    f.targetBodyId = body;
    f.targetEdgeIds = {EdgeNear(body, {100, 20, 2})};
    f.parameters = {{"length", 20}};
    const auto id = Add(f);
    const auto top = [&]() { return session.GetBodyBoundingBox(body).value.max.z; };
    EXPECT_NEAR(top(), 20, 1.0e-3);
    ASSERT_TRUE(session.SetParameter(id, param::kHeightFrom, 1).ok);
    EXPECT_NEAR(top(), 22, 1.0e-3);
    ASSERT_TRUE(session.SetParameter(id, param::kHeightFrom, 2).ok);
    EXPECT_NEAR(top(), 24, 1.0e-3);

    // Along the wall or square to the sheet: the highest point is the inner corner of a wall that leans outwards.
    ASSERT_TRUE(session.SetParameter(id, param::kHeightFrom, 0).ok);
    ASSERT_TRUE(session.SetParameter(id, param::kAngleDeg, 60).ok);
    const double rise = std::sin(kPi / 3);
    EXPECT_NEAR(top(), 20 * rise + 2 * std::cos(kPi / 3), 1.0e-3);
    ASSERT_TRUE(session.SetParameter(id, param::kUpright, 1).ok);
    EXPECT_NEAR(top(), 20 + 2 * std::cos(kPi / 3), 1.0e-3);
    EXPECT_FALSE(session.SetParameter(id, param::kHeightFrom, 3).ok);

    f.targetEdgeIds = {EdgeNear(body, {0, 0, 1})};
    EXPECT_NE(Fails(f).find("crosses its thickness"), std::string::npos);
}

TEST_F(SheetMetalFeatureTest, FlangeGoesUpToAFace) {
    const auto body = BodyOf(Add(Sheet(FeatureType::SheetMetalFace, Sketch(Drawing().Rect({0, 0}, {100, 40})))));
    const auto roof = Add(Extrude(Sketch(Drawing().Rect({200, 0}, {240, 40}), StandardPlane::XY, 50), ExtrudeExtent::Distance));
    const auto other = BodyOf(roof);
    FeatureNode f;
    f.type = FeatureType::SheetMetalFlange;
    f.targetBodyId = body;
    f.targetEdgeIds = {EdgeNear(body, {100, 20, 2})};
    f.parameters = {{param::kHeightExtent, 1}};
    Fails(f);
    f.toolBodyId = other;
    f.toolFaceId = FaceNear(other, {200, 20, 55}, {-1, 0, 0});
    EXPECT_NE(Fails(f).find("never gets to it"), std::string::npos);
    f.toolFaceId = FaceNear(other, {220, 20, 50}, {0, 0, -1});
    const auto path = FoldPathOf(session, f);
    ASSERT_TRUE(path.ok) << path.error;
    EXPECT_NEAR(path.value.outsideTip.z, 50, 1.0e-6);
    EXPECT_NEAR(path.value.outsideTip.y, 20, 1.0e-6);
    const auto id = Add(f);
    const auto top = [&]() { return session.GetBodyBoundingBox(body).value.max.z; };
    EXPECT_NEAR(top(), 50, 1.0e-3);
    ASSERT_TRUE(session.SetParameter(id, param::kAngleDeg, 60).ok);
    EXPECT_NEAR(top(), 50, 1.0e-3) << "no corner goes through the face";
    // It follows the face.
    const auto sketch = session.GetFeature(roof)->referenceFeatureId;
    ASSERT_TRUE(session.SetParameter(sketch, param::kOffset, 40).ok);
    EXPECT_NEAR(top(), 40, 1.0e-3);
    ASSERT_TRUE(session.Rebuild().ok);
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

TEST_F(SheetMetalFeatureTest, CornerOverlapsAsFarAsAsked) {
    const auto body = BodyOf(Add(Sheet(FeatureType::SheetMetalFace, Sketch(Drawing().Rect({0, 0}, {100, 50})))));
    for (const Vec3 at : {Vec3{100, 25, 2}, Vec3{50, 0, 2}}) {
        FeatureNode flange;
        flange.type = FeatureType::SheetMetalFlange;
        flange.targetBodyId = body;
        flange.targetEdgeIds = {EdgeNear(body, at)};
        flange.parameters = {{"length", 25}};
        Add(flange);
    }
    FeatureNode corner;
    corner.type = FeatureType::SheetMetalCorner;
    corner.targetBodyId = body;
    corner.targetFaceIds = {FaceNear(body, {103, 0, 14}, {0, -1, 0}), FaceNear(body, {100, -3, 14}, {1, 0, 0})};
    corner.parameters = {{"kind", 1}};
    const auto id = Add(corner);
    const double whole = Volume(body);
    ASSERT_TRUE(session.SetParameter(id, param::kOverlap, 0.5).ok);
    const double half = Volume(body);
    ASSERT_TRUE(session.SetParameter(id, param::kOverlap, 0).ok);
    EXPECT_LT(half, whole - 1);
    EXPECT_LT(Volume(body), half - 1);
    EXPECT_FALSE(session.SetParameter(id, param::kOverlap, 1.5).ok);
}

TEST_F(SheetMetalFeatureTest, FlangesAtACornerCanHaveARelief) {
    const auto body = BodyOf(Add(Sheet(FeatureType::SheetMetalFace, Sketch(Drawing().Rect({0, 0}, {100, 50})))));
    FeatureNode flange;
    flange.type = FeatureType::SheetMetalFlange;
    flange.targetBodyId = body;
    flange.targetEdgeIds = {EdgeNear(body, {100, 25, 2}), EdgeNear(body, {50, 0, 2})};
    flange.parameters = {{"length", 25}};
    const auto id = Add(flange);
    const double plain = Volume(body);
    ASSERT_TRUE(session.SetParameter(id, param::kCornerRelief, 1).ok);
    EXPECT_LT(Volume(body), plain - 1);
    const double round = Volume(body);
    ASSERT_TRUE(session.SetParameter(id, param::kCornerSize, 12).ok);
    EXPECT_LT(Volume(body), round - 1);
    const auto flat = FlatPatternOf(session, body);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_EQ(flat.value.bends.size(), 2u);
}

TEST_F(SheetMetalFeatureTest, BendJoinsTwoBodies) {
    const auto first = BodyOf(Add(Sheet(FeatureType::SheetMetalFace, Sketch(Drawing().Rect({0, 0}, {100, 50})))));
    const auto second = BodyOf(Add(Sheet(FeatureType::SheetMetalFace, Sketch(Drawing().Rect({140, 0}, {200, 50}), StandardPlane::XY, 20))));
    FeatureNode bend;
    bend.type = FeatureType::SheetMetalJoin;
    EXPECT_NE(Fails(bend).find("Select a sheet metal part"), std::string::npos);
    bend.targetBodyId = first;
    EXPECT_NE(Fails(bend).find("an edge of each sheet"), std::string::npos);
    bend.targetEdgeIds = {EdgeNear(first, {100, 25, 2})};
    bend.toolBodyId = second;
    bend.toolFaceId = EdgeNear(second, {140, 25, 20});
    bend.parameters = {{"bendRadius", 3}};
    const auto id = Add(bend);
    ASSERT_EQ(session.ListBodies().size(), 1u);
    EXPECT_EQ(session.ListBodies().front().id, first);
    const auto flat = FlatPatternOf(session, first);
    ASSERT_TRUE(flat.ok) << flat.error;
    ASSERT_EQ(flat.value.bends.size(), 2u);
    EXPECT_NEAR(flat.value.bends[0].radiusMm, 3, 1.0e-6);
    ASSERT_TRUE(session.SetParameter(id, param::kKind, 1).ok);
    EXPECT_NEAR(FlatPatternOf(session, first).value.bends[0].angleDeg, 45, 1.0e-3);
    EXPECT_FALSE(session.SetParameter(id, param::kKind, 3).ok) << "they do not lie above each other";
}

TEST_F(SheetMetalFeatureTest, BendClosesTwoEdgesOfOneSheet) {
    const auto body = BodyOf(Add(Sheet(FeatureType::SheetMetalContour, Sketch(Drawing().Chain({{0, 0}, {60, 0}, {60, 30}, {0, 30}}, false)),
                                       {{"thickness", 2}, {"width", 40}, {"bendRadius", 2}})));
    FeatureNode bend;
    bend.type = FeatureType::SheetMetalJoin;
    bend.targetBodyId = bend.toolBodyId = body;
    bend.targetEdgeIds = {EdgeNear(body, {0, 2, 20})};
    bend.toolFaceId = EdgeNear(body, {0, 28, 20});
    bend.parameters = {{"kind", 3}};
    const double before = Volume(body);
    Add(bend);
    EXPECT_GT(Volume(body), before + 1);
    EXPECT_EQ(session.ListBodies().size(), 1u);
}

TEST_F(SheetMetalFeatureTest, CutGoesThroughTheSheetOrAcrossItsBends) {
    const auto body = BodyOf(Add(Sheet(FeatureType::SheetMetalFace, Sketch(Drawing().Rect({0, 0}, {100, 50})))));
    FeatureNode flange;
    flange.type = FeatureType::SheetMetalFlange;
    flange.targetBodyId = body;
    flange.targetEdgeIds = {EdgeNear(body, {100, 25, 2})};
    flange.parameters = {{"length", 40}};
    Add(flange);
    const double before = Volume(body);
    const double whole = FlatPatternOf(session, body).value.areaMm2;
    FeatureNode cut = Sheet(FeatureType::SheetMetalCut, Sketch(Drawing().Rect({80, 15}, {120, 35}), StandardPlane::XY, 2), {}, body,
                            FaceNear(body, {50, 25, 2}, {0, 0, 1}));
    const auto id = Add(cut);
    EXPECT_LT(Volume(body), before - 20 * 20 * 2 + 1) << "the flat piece from 80 to 100";
    EXPECT_NEAR(session.GetBodyBoundingBox(body).value.max.z, 40, 1.0e-3);

    ASSERT_TRUE(session.SetParameter(id, param::kAcrossBends, 1).ok);
    const auto across = FlatPatternOf(session, body);
    ASSERT_TRUE(across.ok) << across.error;
    EXPECT_NEAR(across.value.areaMm2, whole - 40 * 20, 0.1);
    EXPECT_EQ(across.value.bends.size(), 1u);

    ASSERT_TRUE(session.SetParameter(id, param::kExtent, 1).ok);
    ASSERT_TRUE(session.SetParameter(id, param::kDepth, 1).ok);
    EXPECT_NEAR(before - Volume(body), 20 * 20 * 1, 80);
    cut.referenceFeatureId = Sketch(Drawing().Rect({200, 200}, {210, 210}), StandardPlane::XY, 2);
    cut.targetFaceId = FaceNear(body, {20, 25, 2}, {0, 0, 1});
    EXPECT_NE(Fails(cut).find("nothing would be cut"), std::string::npos);
    cut.targetFaceId = FaceNear(body, {106, 25, 20}, {1, 0, 0});
    EXPECT_NE(Fails(cut).find("parallel to the sketch"), std::string::npos);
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

TEST_F(SheetMetalFeatureTest, HolesCutWhileUnfoldedGoAcrossTheBend) {
    const auto section = Sketch(Drawing().Chain({{0, 30}, {0, 0}, {60, 0}}, false));
    const auto contour = Add(Sheet(FeatureType::SheetMetalContour, section, {{"thickness", 2}, {"width", 40}, {"bendRadius", 3}, {"kFactor", 0.5}}));
    const auto body = BodyOf(contour);
    const auto stays = FaceNear(body, {30, 2, 20}, {0, 1, 0});
    EXPECT_NE(Fails(Sheet(FeatureType::SheetMetalRefold, {}, {}, body)).find("Unfold it first"), std::string::npos);
    Add(Sheet(FeatureType::SheetMetalUnfold, {}, {}, body, stays));
    const auto box = session.GetBodyBoundingBox(body).value;
    EXPECT_NEAR(box.max.y - box.min.y, 2, 1.0e-4);
    const double flat = Volume(body);

    // Through the middle of the bend, which starts 5 mm from the corner
    const double middle = 5 - kPi / 2 * 4 / 2;
    const auto circle = Sketch(Drawing().Circle(On(StandardPlane::XZ, {middle, 0, 20}), 5), StandardPlane::XZ, 0);
    FeatureNode cut = Extrude(circle, ExtrudeExtent::ThroughAll, body, kernel::BooleanOp::Cut);
    cut.parameters["side"] = static_cast<double>(ExtrudeSide::AlongNormal);
    Add(cut);
    EXPECT_NEAR(Volume(body), flat - 25 * kPi * 2, 0.01);
    const auto refold = Add(Sheet(FeatureType::SheetMetalRefold, {}, {}, body));
    EXPECT_NEAR(session.GetBodyBoundingBox(body).value.max.y, 30, 1.0e-3);
    ExpectFlat(body, 25 + 55 + kPi / 2 * 4, 40, 1);
    EXPECT_NE(Fails(Sheet(FeatureType::SheetMetalRefold, {}, {}, body)).find("Unfold it first"), std::string::npos);

    // It all follows a change of the sheet.
    ASSERT_TRUE(session.SetParameter(contour, param::kWidth, 60).ok);
    ExpectFlat(body, 25 + 55 + kPi / 2 * 4, 60, 1);
    EXPECT_TRUE(session.GetFeature(refold).has_value());
}

TEST_F(SheetMetalFeatureTest, PunchHitsEveryPointOfItsSketch) {
    const auto body = BodyOf(Add(Sheet(FeatureType::SheetMetalFace, Sketch(Drawing().Rect({0, 0}, {100, 40})), {{"thickness", 2}})));
    Drawing points;
    points.Point({20, 20});
    points.Point({60, 20});
    const auto places = Sketch(points, StandardPlane::XY, 2);
    const auto top = FaceNear(body, {50, 20, 2}, up);
    const auto punch = Add(Sheet(FeatureType::SheetMetalPunch, places, {{"length", 10}}, body, top));
    EXPECT_NEAR(Volume(body), 8000 - 2 * 25 * kPi * 2, 0.01);
    ASSERT_TRUE(session.SetParameter(punch, param::kKind, 1).ok);
    EXPECT_NEAR(Volume(body), 8000 - 2 * 50 * 2, 0.01);
    ASSERT_TRUE(session.SetParameter(punch, param::kKind, 3).ok);
    EXPECT_NEAR(session.GetBodyBoundingBox(body).value.max.z, 4, 1.0e-3);
    EXPECT_NE(Fails(Sheet(FeatureType::SheetMetalPunch, Sketch(Drawing().Rect({0, 0}, {5, 5}), StandardPlane::XY, 2), {}, body, top)).find("no points"),
              std::string::npos);
}

TEST_F(SheetMetalFeatureTest, RollAndLoftMakeSheets) {
    const auto line = Sketch(Drawing().Chain({{20, 0}, {20, 30}}, false));
    const auto rolled = BodyOf(Add(Sheet(FeatureType::SheetMetalRoll, line, {{"thickness", 1}, {"angleDeg", 180}, {"kFactor", 0.5}, {"side", 1}})));
    ExpectFlat(rolled, kPi * 20.5, 30, 0 + 1);

    FeatureNode loft;
    loft.type = FeatureType::SheetMetalLoft;
    loft.referenceFeatureIds = {Sketch(Drawing().Rect({-40, -30}, {40, 30}))};
    loft.parameters = {{"thickness", 1}, {"bendRadius", 1}, {"count", 3}};
    EXPECT_NE(Fails(loft).find("two different sketches"), std::string::npos);
    loft.referenceFeatureIds.push_back(Sketch(Drawing().Circle({0, 0}, 20), StandardPlane::XY, 50));
    const auto id = Add(loft);
    const auto duct = BodyOf(id);
    auto flat = FlatPatternOf(session, duct);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_EQ(flat.value.bends.size(), 12u);
    ASSERT_TRUE(session.SetParameter(id, param::kCount, 5).ok);
    flat = FlatPatternOf(session, duct);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_EQ(flat.value.bends.size(), 20u);
    const auto rule = FindSheetMetalRule(session.ListFeatures(), duct);
    ASSERT_TRUE(rule.has_value());
    EXPECT_DOUBLE_EQ(rule->thicknessMm, 1.0);
}

} // namespace
