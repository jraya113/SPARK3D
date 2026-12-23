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

TEST_F(SheetMetalFeatureTest, FoldsFollowTheThicknessOfTheirSheet) {
    const auto id = Add(Sheet(FeatureType::SheetMetalFace, Sketch(Drawing().Rect({0, 0}, {100, 40}))));
    const auto body = BodyOf(id);
    ASSERT_TRUE(session.SetParameter(id, param::kBendRadius, 2).ok);
    const auto fold = [&](FeatureType type, Vec3 at, double radius) {
        FeatureNode f;
        f.type = type;
        f.targetBodyId = body;
        f.targetEdgeIds = {EdgeNear(body, at)};
        f.parameters = {{"length", 20}, {param::kReliefWidth, 2}, {param::kReliefDepth, 3}, {param::kCornerSize, 8}, {param::kBendRadius, radius}};
        return Add(f);
    };
    const auto flange = fold(FeatureType::SheetMetalFlange, {100, 20, 2}, 2);
    const auto own = fold(FeatureType::SheetMetalFlange, {0, 20, 2}, 5);
    const auto value = [&](const std::string& feature, const char* name) { return session.GetFeature(feature)->parameters.at(name); };

    auto sheet = *session.GetFeature(id);
    sheet.parameters[param::kThickness] = 3;
    sheet.parameters[param::kBendRadius] = 3;
    const auto changed = session.UpdateFeature(sheet);
    ASSERT_TRUE(changed.ok) << changed.error;
    EXPECT_NEAR(value(flange, param::kBendRadius), 3, 1.0e-9);
    EXPECT_NEAR(value(flange, param::kReliefWidth), 3, 1.0e-9);
    EXPECT_NEAR(value(flange, param::kReliefDepth), 4.5, 1.0e-9);
    EXPECT_NEAR(value(flange, param::kCornerSize), 12, 1.0e-9);
    EXPECT_NEAR(value(own, param::kBendRadius), 5, 1.0e-9) << "a radius of its own stays";
    const auto flat = FlatPatternOf(session, body);
    ASSERT_TRUE(flat.ok) << flat.error;
    ASSERT_TRUE(session.Undo());
    EXPECT_NEAR(value(flange, param::kBendRadius), 2, 1.0e-9) << "one step takes everything back";

    // With only the thickness, as from the tablet or a script, the sheet takes its radius along.
    ASSERT_TRUE(session.SetParameter(id, param::kThickness, 1).ok);
    EXPECT_NEAR(value(id, param::kBendRadius), 1, 1.0e-9);
    EXPECT_NEAR(value(flange, param::kBendRadius), 1, 1.0e-9);
    ASSERT_TRUE(session.SetParameter(id, param::kBendRadius, 4).ok);
    ASSERT_TRUE(session.SetParameter(id, param::kThickness, 2).ok);
    EXPECT_NEAR(value(id, param::kBendRadius), 4, 1.0e-9);

    // The rule takes over what followed the sheet.
    ASSERT_TRUE(UseSheetMetalStyle(session, CommonSheetMetalStyles().front(), true).ok);
    EXPECT_EQ(session.GetFeature(flange)->formulas.at(param::kReliefDepth), kSheetReliefDepth);
    ASSERT_TRUE(session.SetGlobalParameters({{kSheetThickness, "4"}}).ok);
    EXPECT_NEAR(value(flange, param::kReliefDepth), 6, 1.0e-9);
    EXPECT_NEAR(value(flange, param::kCornerSize), 16, 1.0e-9);
}

TEST_F(SheetMetalFeatureTest, ValuesOfASheetComeFromItsRule) {
    const auto evaluate = [&](const std::string& formula) -> std::optional<double> {
        const auto result = session.EvaluateFormula(formula);
        return result ? std::optional(result.value) : std::nullopt;
    };
    const auto aluminum = SheetRuleFor(session, "Aluminum 5754");
    EXPECT_FALSE(aluminum.isOfDocument);
    const auto radius = [&](double thickness) { return SheetValueFor(aluminum, kSheetBendRadius, {{}, thickness}, evaluate)->value; };
    EXPECT_NEAR(radius(3), 3, 1.0e-9);
    EXPECT_NEAR(radius(6), 6, 1.0e-9);
    EXPECT_NEAR(radius(8), 16, 1.0e-9) << "EN 485-2 asks for twice the thickness here";
    EXPECT_NEAR(SheetValueFor(aluminum, kSheetKFactor, {{}, 8}, evaluate)->value, 0.41, 1.0e-9);
    EXPECT_EQ(SheetRuleFor(session, "Oak").style.name, "Default");

    ASSERT_TRUE(session.SetGlobalParameters({{"Plate", "3"}}).ok);
    const auto linked = SheetValueFor(aluminum, kSheetReliefDepth, {"Plate * 2", 6}, evaluate);
    ASSERT_TRUE(linked);
    EXPECT_NEAR(linked->value, 9, 1.0e-9);
    EXPECT_NE(linked->formula.find("Plate"), std::string::npos);

    ASSERT_TRUE(UseSheetMetalStyle(session, CommonSheetMetalStyles().at(3), false).ok);
    const auto rule = SheetRuleFor(session, "Oak");
    EXPECT_TRUE(rule.isOfDocument);
    EXPECT_EQ(SheetValueFor(rule, kSheetBendRadius, {kSheetThickness, 2}, evaluate)->formula, kSheetBendRadius);
    EXPECT_TRUE(SheetValueFor(rule, kSheetBendRadius, {{}, 3}, evaluate)->formula.empty());
    EXPECT_EQ(SheetValueFor(rule, kSheetKFactor, {{}, 3}, evaluate)->formula, kSheetKFactor) << "the thickness does not matter for it";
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

TEST_F(SheetMetalFeatureTest, TheFlatPatternKnowsItsPunches) {
    // An L of two walls, punched on each. The one on the upright wall is turned into the flat sheet with it.
    const auto body = BodyOf(Add(Sheet(FeatureType::SheetMetalContour, Sketch(Drawing().Chain({{0, 30}, {0, 0}, {60, 0}}, false)), {{"width", 40}})));
    const auto box = session.GetBodyBoundingBox(body).value;
    const double middle = 0.5 * (box.min.z + box.max.z);
    const auto floor = FaceNear(body, {30, 2, middle}, {0, 1, 0});
    const auto info = [&]() {
        for (const auto& face : session.ListFaces(body)) {
            if (face.id == floor) {
                return face.info;
            }
        }
        return kernel::FaceInfo{};
    }();
    FeatureNode sketch;
    sketch.type = FeatureType::Sketch;
    sketch.sketch = std::make_shared<const SketchData>(
        Drawing().Mark(On(StandardPlane::XZ, {30, 0, middle - 8})).Mark(On(StandardPlane::XZ, {45, 0, middle + 8})).Data());
    sketch.parameters = {{param::kPlane, static_cast<double>(StandardPlane::XZ)}, {param::kOffset, 0.0}};
    auto places = Add(sketch);
    const auto normal = session.GetFeature(places)->plane.normal;
    ASSERT_TRUE(session.SetParameter(places, param::kOffset, info.centroid.y * normal.y).ok);
    Add(Sheet(FeatureType::SheetMetalPunch, places, {{param::kKind, 2}, {"length", 12}, {"width", 6}}, body, floor));
    const auto flat = FlatPatternOf(session, body);
    ASSERT_TRUE(flat.ok) << flat.error;
    ASSERT_EQ(flat.value.punches.size(), 1U);
    const auto& punch = flat.value.punches[0];
    EXPECT_EQ(punch.punch.kind, sheetmetal::PunchKind::Slot);
    ASSERT_EQ(punch.places.size(), 2U);
    EXPECT_NEAR(std::hypot(punch.places[0].u - punch.places[1].u, punch.places[0].v - punch.places[1].v), std::hypot(15.0, 16.0), 1.0e-3);
    for (const auto& place : punch.places) { // The ends of the slot are arcs, 3 mm beside its place.
        EXPECT_TRUE(std::any_of(flat.value.outline.begin(), flat.value.outline.end(), [&](const auto& curve) {
            return curve.kind != kernel::SketchCurveKind::Line && std::abs(std::hypot(curve.points[0].u - place.u, curve.points[0].v - place.v)) < 6.5;
        })) << place.u << " " << place.v;
    }
}

TEST_F(SheetMetalFeatureTest, PunchTakesItsOwnShape) {
    const auto body = BodyOf(Add(Sheet(FeatureType::SheetMetalFace, Sketch(Drawing().Rect({0, 0}, {100, 40})), {{"thickness", 2}})));
    const auto places = Sketch(Drawing().Mark({20, 20}).Mark({60, 20}), StandardPlane::XY, 2);
    auto f = Sheet(FeatureType::SheetMetalPunch, places, {{param::kKind, 4}}, body, FaceNear(body, {50, 20, 2}, up));
    EXPECT_NE(Fails(f).find("shape of the punch"), std::string::npos);
    f.sketch = std::make_shared<const SketchData>(Drawing().Chain({{0, 0}, {5, 0}}, false).Data());
    Fails(f);
    // A triangle beside the origin, whose center is the loose point.
    f.sketch = std::make_shared<const SketchData>(Drawing().Chain({{100, 100}, {112, 100}, {100, 106}}, true).Mark({100, 100}).Data());
    const auto punch = Add(f);
    EXPECT_NEAR(Volume(body), 8000 - 2 * 36 * 2, 1.0e-3);
    const auto hasEdge = [&](Vec3 at) {
        const auto edges = session.ListEdges(body);
        return std::any_of(edges.begin(), edges.end(), [&](const EdgeRef& e) {
            const auto& m = e.info.midpoint;
            return std::hypot(m.x - at.x, m.y - at.y, m.z - at.z) < 1.0e-6;
        });
    };
    EXPECT_TRUE(hasEdge({26, 20, 2}));
    ASSERT_TRUE(session.SetParameter(punch, param::kAngleDeg, 90).ok);
    EXPECT_FALSE(hasEdge({26, 20, 2}));
    EXPECT_TRUE(hasEdge({20, 26, 2})) << "counter-clockwise, seen from outside";
    ExpectFlat(body, 100, 40, 0);

    // The shape is saved with the part.
    const auto loaded = ParseDocument(SerializeDocument(session.ExportState()).value);
    ASSERT_TRUE(loaded.ok) << loaded.error;
    DocumentSession other;
    ASSERT_TRUE(other.LoadState(loaded.value).ok);
    EXPECT_NEAR(other.GetBodyVolume(body).value, 8000 - 2 * 36 * 2, 1.0e-3);

    // Shapes that cross make one hole.
    auto crossed = *session.GetFeature(punch);
    crossed.sketch = std::make_shared<const SketchData>(Drawing().Rect({-5, -1}, {5, 1}).Rect({-1, -5}, {1, 5}).Data());
    ASSERT_TRUE(session.UpdateFeature(crossed).ok);
    EXPECT_NEAR(Volume(body), 8000 - 2 * 36 * 2, 1.0e-3);
    ExpectFlat(body, 100, 40, 0);

    // Without a loose point, the middle of the outline.
    const auto outline = PunchOutline(Drawing().Rect({10, 10}, {20, 14}).Data());
    ASSERT_EQ(outline.size(), 4u);
    EXPECT_NEAR(std::abs(outline[0].points[0].u), 5, 1.0e-9);
    EXPECT_NEAR(std::abs(outline[0].points[0].v), 2, 1.0e-9);
}

TEST_F(SheetMetalFeatureTest, FrontSideAndFormingLinesChangeTheFlatPattern) {
    const auto section = Sketch(Drawing().Chain({{0, 30}, {0, 0}, {60, 0}}, false));
    const auto body = BodyOf(Add(Sheet(FeatureType::SheetMetalContour, section, {{"thickness", 2}, {"width", 40}, {"bendRadius", 3}, {"kFactor", 0.5}})));
    const auto before = FlatPatternOf(session, body);
    ASSERT_TRUE(before.ok) << before.error;
    const double volume = Volume(body);

    // The two large sides of the longer leg, one inside of the bend and one outside.
    std::vector<std::string> sides;
    for (const auto& face : session.ListFaces(body)) {
        if (face.info.surfaceType == kernel::FaceSurfaceType::Plane && std::abs(face.info.normal.y) > 0.99 && face.info.area > 1000) {
            sides.push_back(face.id);
        }
    }
    ASSERT_EQ(sides.size(), 2u);
    std::vector<bool> bendsUp;
    for (const auto& side : sides) {
        FeatureNode f;
        f.type = FeatureType::SheetMetalSide;
        f.targetBodyId = body;
        f.targetFaceId = side;
        Add(f);
        const auto flat = FlatPatternOf(session, body);
        ASSERT_TRUE(flat.ok) << flat.error;
        EXPECT_NEAR(flat.value.lengthMm, before.value.lengthMm, 1.0e-6);
        bendsUp.push_back(flat.value.bends.at(0).up);
    }
    EXPECT_NE(bendsUp[0], bendsUp[1]);
    EXPECT_NEAR(Volume(body), volume, 1.0e-9);
    FeatureNode bad;
    bad.type = FeatureType::SheetMetalSide;
    bad.targetBodyId = body;
    Fails(bad);

    // A line across the longer leg, on the side that shows.
    FeatureNode sketch;
    sketch.type = FeatureType::Sketch;
    sketch.targetBodyId = body;
    sketch.targetFaceId = sides[1];
    sketch.parameters = {{param::kPlane, 0}};
    const auto plane = session.PlaneForSketch(sketch);
    ASSERT_TRUE(plane.ok) << plane.error;
    const auto box = session.GetBodyBoundingBox(body).value;
    const auto onPlane = [&](double z) {
        const auto& [o, n, x] = plane.value;
        const Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
        const Vec3 d{40 - o.x, -o.y, z - o.z};
        return Vec2{d.x * x.x + d.y * x.y + d.z * x.z, d.x * y.x + d.y * y.y + d.z * y.z};
    };
    const double middle = 0.5 * (box.min.z + box.max.z);
    sketch.sketch = std::make_shared<const SketchData>(Drawing().Chain({onPlane(middle - 10), onPlane(middle + 10)}, false).Data());
    const auto lines = Add(sketch);
    const auto mark = Add(Sheet(FeatureType::SheetMetalMark, lines, {{param::kAngleDeg, 30}, {param::kBendRadius, 4}}, body, sides[1]));
    auto flat = FlatPatternOf(session, body);
    ASSERT_TRUE(flat.ok) << flat.error;
    ASSERT_EQ(flat.value.bends.size(), 2u);
    const auto& line = flat.value.bends[1];
    EXPECT_TRUE(line.isMark);
    EXPECT_TRUE(line.up);
    EXPECT_NEAR(line.angleDeg, 30, 1.0e-9);
    EXPECT_NEAR(line.radiusMm, 4, 1.0e-9);
    ASSERT_EQ(line.lines.size(), 1u);
    EXPECT_NEAR(std::hypot(line.lines[0].first.u - line.lines[0].second.u, line.lines[0].first.v - line.lines[0].second.v), 20, 1.0e-6);
    EXPECT_NEAR(flat.value.lengthMm, before.value.lengthMm, 1.0e-6);
    const auto motion = UnfoldingOf(session, body);
    ASSERT_TRUE(motion.ok) << motion.error;
    EXPECT_EQ(motion.value.BendLines().back().bend, 1);

    // Seen from the other side, the same line goes down.
    FeatureNode turned;
    turned.type = FeatureType::SheetMetalSide;
    turned.targetBodyId = body;
    turned.targetFaceId = sides[0];
    Add(turned);
    flat = FlatPatternOf(session, body);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_FALSE(flat.value.bends.at(1).up);
    EXPECT_EQ(flat.value.lostMarks, 0);
    ASSERT_TRUE(session.SetParameter(mark, param::kFlipped, 1).ok);
    EXPECT_TRUE(FlatPatternOf(session, body).value.bends.at(1).up);

    // A line that leaves the sheet is counted.
    auto away = *session.GetFeature(lines);
    away.sketch = std::make_shared<const SketchData>(Drawing().Chain({{500, -10}, {500, 10}}, false).Data());
    ASSERT_TRUE(session.UpdateFeature(away).ok);
    EXPECT_EQ(FlatPatternOf(session, body).value.lostMarks, 1);
    Fails(Sheet(FeatureType::SheetMetalMark, section, {}, body, sides[1]));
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

    // Two open sketches make a chute.
    loft.referenceFeatureIds = {Sketch(Drawing().Chain({{160, 40}, {160, 0}, {240, 0}, {240, 40}}, false)),
                                Sketch(Drawing().Chain({{175, 40}, {175, 10}, {225, 10}, {225, 40}}, false), StandardPlane::XY, 60)};
    const auto chute = BodyOf(Add(loft));
    flat = FlatPatternOf(session, chute);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_EQ(flat.value.bends.size(), 2u);
}

} // namespace
