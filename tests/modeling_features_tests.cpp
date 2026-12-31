#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <numbers>
#include <string>
#include <vector>

namespace {

using namespace spark3d::document;
using spark3d::kernel::FaceSurfaceType;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Vec3;
constexpr double kPi = std::numbers::pi;

class ModelingFeaturesTest : public ::testing::Test {
protected:
    FeatureNode Feature(FeatureType type, std::map<std::string, double> parameters = {}) {
        FeatureNode f;
        f.type = type;
        f.parameters = std::move(parameters);
        return f;
    }

    /// Adds a feature that must succeed, and returns the body it made or changed.
    std::string Add(const FeatureNode& f) {
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        return result.affectedBodyIds.empty() ? std::string() : result.affectedBodyIds.back();
    }

    std::string AddBox(double dx, double dy, double dz, Vec3 origin = {}) {
        auto f = Feature(FeatureType::Box, {{"dx", dx}, {"dy", dy}, {"dz", dz}});
        f.origin = origin;
        return Add(f);
    }

    std::string Face(const std::string& body, Vec3 normal) const {
        for (const auto& f : session.ListFaces(body)) {
            const Vec3& n = f.info.normal;
            if (f.info.surfaceType == FaceSurfaceType::Plane &&
                n.x * normal.x + n.y * normal.y + n.z * normal.z > 0.999) {
                return f.id;
            }
        }
        ADD_FAILURE() << "no such face on " << body;
        return {};
    }

    std::string RoundFace(const std::string& body) const {
        for (const auto& f : session.ListFaces(body)) {
            if (f.info.surfaceType == FaceSurfaceType::Cylinder) {
                return f.id;
            }
        }
        ADD_FAILURE() << "no round face on " << body;
        return {};
    }

    FeatureNode On(FeatureNode f, const std::string& body, const std::string& face = {}) const {
        f.targetBodyId = body;
        f.targetFaceId = face;
        return f;
    }

    double Volume(const std::string& body) const { return session.GetBodyVolume(body).value; }
    double Area(const std::string& body) const {
        return KernelAdapter::ComputeSurfaceArea(session.GetBodyShape(body).value).value;
    }

    /// Expects a refusal that leaves the document as it was.
    void ExpectRefused(const FeatureNode& f, const std::string& reason) {
        const auto features = session.ListFeatures().size();
        const auto bodies = session.ListBodies().size();
        const auto result = session.AddFeature(f);
        EXPECT_FALSE(result.ok);
        EXPECT_NE(result.error.find(reason), std::string::npos) << result.error;
        EXPECT_EQ(session.ListFeatures().size(), features);
        EXPECT_EQ(session.ListBodies().size(), bodies);
    }

    DocumentSession session;
    const Vec3 up{0, 0, 1};
    const Vec3 right{1, 0, 0};
};

TEST_F(ModelingFeaturesTest, HoleRemovesItsVolumeAtTheChosenPosition) {
    const auto box = AddBox(40, 40, 20);
    Add(On(Feature(FeatureType::Hole, {{"diameter", 6}, {"depth", 10}, {"offsetU", 8}}), box,
           Face(box, up)));
    EXPECT_NEAR(Volume(box), 32000.0 - kPi * 9.0 * 10.0, 1.0e-3);
    ExpectRefused(On(Feature(FeatureType::Hole, {{"offsetU", 100}}), box, Face(box, up)),
                  "does not touch");
}

TEST_F(ModelingFeaturesTest, HoleTypesUseTheirHeads) {
    const auto cbore = AddBox(40, 40, 20);
    Add(On(Feature(FeatureType::Hole, {{"kind", 1}, {"diameter", 6}, {"throughAll", 1},
                                       {"headDiameter", 12}, {"headDepth", 5}}),
           cbore, Face(cbore, up)));
    EXPECT_NEAR(Volume(cbore), 32000.0 - kPi * (36.0 * 5.0 + 9.0 * 15.0), 1.0e-3);

    const auto csink = AddBox(40, 40, 20, {100, 0, 0});
    Add(On(Feature(FeatureType::Hole, {{"kind", 2}, {"diameter", 6}, {"throughAll", 1},
                                       {"headDiameter", 12}, {"headAngleDeg", 90}}),
           csink, Face(csink, up)));
    const double cone = kPi * 3.0 / 3.0 * (36.0 + 18.0 + 9.0);
    EXPECT_NEAR(Volume(csink), 32000.0 - cone - kPi * 9.0 * 17.0, 1.0e-3);
}

TEST_F(ModelingFeaturesTest, ClearanceHoleFollowsTheScrewSize) {
    const auto box = AddBox(40, 40, 20);
    Add(On(Feature(FeatureType::Hole, {{"kind", 3}, {"diameter", 8}, {"throughAll", 1}}), box,
           Face(box, up)));
    EXPECT_NEAR(Volume(box), 32000.0 - kPi * 4.5 * 4.5 * 20.0, 1.0e-3); // M8 screw, 9 mm hole
    ExpectRefused(
        On(Feature(FeatureType::Hole, {{"kind", 3}, {"diameter", 7.3}}), box, Face(box, up)),
        "no standard clearance hole");
}

TEST_F(ModelingFeaturesTest, HoleFollowsItsFaceWhenTheBodyChanges) {
    const auto box = AddBox(40, 40, 20);
    Add(On(Feature(FeatureType::Hole, {{"diameter", 6}, {"depth", 10}}), box, Face(box, up)));
    ASSERT_TRUE(session.SetParameter("feat_1", "dz", 30).ok);
    EXPECT_NEAR(Volume(box), 48000.0 - kPi * 9.0 * 10.0, 1.0e-3);
}

TEST_F(ModelingFeaturesTest, ThreadIsStoredButDoesNotChangeTheSolid) {
    const auto rod = Add(Feature(FeatureType::Cylinder, {{"radius", 4}, {"height", 30}}));
    const double before = Volume(rod);
    Add(On(Feature(FeatureType::Thread, {{"pitch", 1.25}, {"length", 20}}), rod, RoundFace(rod)));
    EXPECT_EQ(session.ListFeatures().back().type, FeatureType::Thread);
    EXPECT_DOUBLE_EQ(Volume(rod), before);
    ExpectRefused(On(Feature(FeatureType::Thread, {{"length", 31}}), rod, RoundFace(rod)), "longer");
    ExpectRefused(On(Feature(FeatureType::Thread), rod, Face(rod, up)), "cylindrical face");
}

TEST_F(ModelingFeaturesTest, RibStandsOnTheSelectedFace) {
    const auto box = AddBox(40, 40, 20);
    Add(On(Feature(FeatureType::Rib, {{"length", 30}, {"thickness", 4}, {"depth", 12}}), box,
           Face(box, up)));
    EXPECT_NEAR(Volume(box), 32000.0 + 30.0 * 4.0 * 12.0, 1.0e-3);
    EXPECT_NEAR(session.GetBodyBoundingBox(box).value.max.z, 32.0, 1.0e-3);
}

TEST_F(ModelingFeaturesTest, DraftTiltsASideFace) {
    const auto box = AddBox(40, 40, 20);
    Add(On(Feature(FeatureType::Draft, {{"angleDeg", 5}}), box, Face(box, right)));
    const double wedge = 0.5 * 20.0 * 20.0 * std::tan(5.0 * kPi / 180.0) * 40.0;
    EXPECT_NEAR(std::abs(Volume(box) - 32000.0), wedge, 1.0e-2);
    ExpectRefused(On(Feature(FeatureType::Draft), box, Face(box, up)), "right angle");
}

TEST_F(ModelingFeaturesTest, SweepMakesATubeBody) {
    const auto tube = Add(Feature(FeatureType::Sweep, {{"radius", 5}, {"length", 60}, {"rise", 30}}));
    const double path = std::hypot(30.0, 7.5) + std::hypot(30.0, 22.5);
    EXPECT_NEAR(Volume(tube), kPi * 25.0 * path, kPi * 25.0 * path * 0.05);
    EXPECT_TRUE(session.ValidateAll());
}

TEST_F(ModelingFeaturesTest, PatternsRepeatTheBodyAndUniteOverlaps) {
    const auto apart = AddBox(10, 10, 10);
    Add(On(Feature(FeatureType::PatternRectangular,
                   {{"countX", 3}, {"spacingX", 20}, {"countY", 2}, {"spacingY", 20}}),
           apart));
    EXPECT_NEAR(Volume(apart), 6000.0, 1.0e-3);

    const auto overlapping = AddBox(10, 10, 10, {0, 100, 0});
    Add(On(Feature(FeatureType::PatternRectangular, {{"countX", 2}, {"spacingX", 5}}), overlapping));
    EXPECT_NEAR(Volume(overlapping), 1500.0, 1.0e-3);
    ExpectRefused(On(Feature(FeatureType::PatternRectangular, {{"countX", 1}}), apart), "two copies");

    const auto ring = AddBox(10, 10, 10, {50, 200, 0});
    auto axis = Feature(FeatureType::WorkAxis, {{"axis", 2}, {"dy", 200}});
    axis.id = "axis";
    Add(axis);
    auto circular = On(Feature(FeatureType::PatternCircular, {{"count", 4}}), ring);
    circular.referenceFeatureId = "axis";
    Add(circular);
    EXPECT_NEAR(Volume(ring), 4000.0, 1.0e-3);
    EXPECT_NEAR(session.GetBodyBoundingBox(ring).value.min.x, -60.0, 1.0e-3);
}

TEST_F(ModelingFeaturesTest, MirrorUsesOriginAndWorkPlanes) {
    const auto box = AddBox(10, 10, 10, {5, 0, 0});
    Add(On(Feature(FeatureType::Mirror, {{"plane", 0}}), box));
    EXPECT_NEAR(Volume(box), 2000.0, 1.0e-3);
    EXPECT_NEAR(session.GetBodyBoundingBox(box).value.min.x, -15.0, 1.0e-3);

    auto plane = On(Feature(FeatureType::WorkPlane, {{"offset", 5}}), box, Face(box, up));
    plane.id = "plane";
    Add(plane);
    auto mirror = On(Feature(FeatureType::Mirror), box);
    mirror.referenceFeatureId = "plane";
    Add(mirror);
    EXPECT_NEAR(Volume(box), 4000.0, 1.0e-3);
    EXPECT_NEAR(session.GetBodyBoundingBox(box).value.max.z, 30.0, 1.0e-3);
    mirror.referenceFeatureId = "nothing";
    ExpectRefused(mirror, "Work plane not found");
}

TEST_F(ModelingFeaturesTest, WorkFeaturesAddNoBody) {
    Add(Feature(FeatureType::WorkPlane, {{"plane", 2}, {"offset", 10}}));
    Add(Feature(FeatureType::WorkAxis, {{"axis", 0}}));
    Add(Feature(FeatureType::WorkPoint, {{"dx", 1}, {"dy", 2}, {"dz", 3}}));
    EXPECT_EQ(session.ListFeatures().size(), 3u);
    EXPECT_TRUE(session.ListBodies().empty());
}

TEST_F(ModelingFeaturesTest, FastenerStandsOnTheSelectedFace) {
    const auto box = AddBox(40, 40, 20);
    const auto bolt = Add(On(Feature(FeatureType::Fastener, {{"diameter", 8}, {"length", 25}}), box,
                             Face(box, right)));
    EXPECT_NE(bolt, box);
    EXPECT_EQ(session.ListBodies().size(), 2u);
    const auto bounds = session.GetBodyBoundingBox(bolt).value;
    EXPECT_NEAR(bounds.min.x, 40.0 - 25.0, 1.0e-3);
    EXPECT_NEAR(bounds.max.x, 40.0 + 0.65 * 8.0, 1.0e-3);
}

TEST_F(ModelingFeaturesTest, MateAndFlushMoveTheSecondBody) {
    const auto a = AddBox(40, 40, 20);
    const auto b = AddBox(10, 10, 10, {100, 15, 0});
    auto mate = On(Feature(FeatureType::Mate, {{"kind", 0}, {"offset", 2}}), b, Face(b, right));
    mate.toolBodyId = a;
    mate.toolFaceId = Face(a, up);
    Add(mate);
    EXPECT_NEAR(session.GetBodyBoundingBox(b).value.min.z, 22.0, 1.0e-6);
    EXPECT_NEAR(Volume(b), 1000.0, 1.0e-6);

    // A second constraint may slide the body, but must not undo the first.
    auto flush = On(Feature(FeatureType::Mate, {{"kind", 1}}), b, Face(b, {0, 1, 0}));
    flush.toolBodyId = a;
    flush.toolFaceId = Face(a, {0, 1, 0});
    Add(flush);
    EXPECT_NEAR(session.GetBodyBoundingBox(b).value.max.y, 40.0, 1.0e-6);
    EXPECT_NEAR(session.GetBodyBoundingBox(b).value.min.z, 22.0, 1.0e-6);

    mate.parameters["offset"] = 9;
    ExpectRefused(mate, "break the earlier constraint");
}

TEST_F(ModelingFeaturesTest, AngleConstraintTurnsTheBody) {
    const auto a = AddBox(40, 40, 20);
    const auto b = AddBox(10, 10, 10, {100, 0, 0});
    const auto face = Face(b, up);
    auto angle = On(Feature(FeatureType::Mate, {{"kind", 2}, {"angleDeg", 30}}), b, face);
    angle.toolBodyId = a;
    angle.toolFaceId = Face(a, up);
    Add(angle);
    const auto plane = session.GetFacePlane(b, face); // The face keeps its ID when it turns.
    ASSERT_TRUE(plane.ok) << plane.error;
    EXPECT_NEAR(plane.value.normal.z, std::cos(kPi / 6.0), 1.0e-6);
}

TEST_F(ModelingFeaturesTest, JointLinesUpTwoAxes) {
    const auto a = AddBox(40, 40, 20);
    Add(On(Feature(FeatureType::Hole, {{"diameter", 8}, {"throughAll", 1}}), a, Face(a, up)));
    auto pin = Feature(FeatureType::Cylinder, {{"radius", 4}, {"height", 20}});
    pin.origin = {100, 0, 0};
    pin.direction = {0, 1, 0};
    const auto b = Add(pin);
    auto joint = On(Feature(FeatureType::Joint, {{"kind", 3}, {"offset", 5}}), b, RoundFace(b));
    joint.toolBodyId = a;
    joint.toolFaceId = RoundFace(a);
    Add(joint);
    const auto box = session.GetBodyBoundingBox(b).value;
    EXPECT_NEAR(0.5 * (box.min.x + box.max.x), 20.0, 1.0e-3);
    EXPECT_NEAR(0.5 * (box.min.y + box.max.y), 20.0, 1.0e-3);
    EXPECT_NEAR(std::abs(0.5 * (box.min.z + box.max.z) - 10.0), 5.0, 1.0e-3);

    joint.toolFaceId = Face(a, up);
    ExpectRefused(joint, "two flat faces or two cylindrical faces");
}

TEST_F(ModelingFeaturesTest, SheetMetalBendsBuildOnTheFaceTheyBelongTo) {
    auto sheet = Feature(FeatureType::SheetMetalFace, {{"width", 50}, {"length", 100}, {"thickness", 2}});
    sheet.origin = {200, 0, 0};
    const auto body = Add(sheet);
    EXPECT_NEAR(Volume(body), 10000.0, 1.0e-3);
    Add(On(Feature(FeatureType::SheetMetalFlange, {{"length", 30}, {"angleDeg", 90}}), body));
    EXPECT_GT(Volume(body), 10000.0 + 20.0 * 50.0 * 2.0);
    EXPECT_NEAR(session.GetBodyBoundingBox(body).value.min.x, 200.0, 1.0e-3);
    // Without an edge, a fold goes to the end of the sheet, and that is taken now.
    ExpectRefused(On(Feature(FeatureType::SheetMetalHem), body), "Pick a straight edge");

    const auto rule = FindSheetMetalRule(session.ListFeatures(), body);
    ASSERT_TRUE(rule.has_value());
    EXPECT_DOUBLE_EQ(rule->thicknessMm, 2.0);
    const auto flat = FlatPatternOf(session, body);
    ASSERT_TRUE(flat.ok) << flat.error;
    EXPECT_NEAR(flat.value.widthMm, 50.0, 1.0e-3);
    EXPECT_EQ(flat.value.bends.size(), 1u);
}

TEST_F(ModelingFeaturesTest, SheetMetalFoldsGoOnChosenEdgesAndAfterHoles) {
    const auto body = Add(Feature(FeatureType::SheetMetalFace, {{"width", 50}, {"length", 100}, {"thickness", 2}}));
    auto hole = On(Feature(FeatureType::Hole, {{"throughAll", 1}, {"diameter", 6}}), body, Face(body, up));
    Add(hole);
    const auto edgeAt = [&](double x, double y, double z) {
        for (const auto& e : session.ListEdges(body)) {
            const auto& m = e.info.midpoint;
            if (std::hypot(m.x - x, m.y - y, m.z - z) < 1.0e-3) {
                return e.id;
            }
        }
        return std::string();
    };
    auto flange = On(Feature(FeatureType::SheetMetalFlange, {{"length", 20}, {"bendRadius", 3}}), body);
    flange.name = "Side";
    flange.targetEdgeIds = {edgeAt(50, 0, 2), edgeAt(50, 50, 2)};
    Add(flange);
    auto hem = On(Feature(FeatureType::SheetMetalHem, {{"kind", 0}, {"length", 10}, {"gap", 1}}), body);
    hem.name = "Hem";
    hem.targetEdgeIds = {edgeAt(100, 25, 2)};
    Add(hem);

    const auto check = [&]() {
        const auto flat = FlatPatternOf(session, body);
        ASSERT_TRUE(flat.ok) << flat.error;
        std::vector<std::string> names;
        for (const auto& bend : flat.value.bends) {
            names.push_back(bend.id);
        }
        std::sort(names.begin(), names.end());
        EXPECT_EQ(names, (std::vector<std::string>{"Hem", "Side", "Side (2)"}));
        EXPECT_EQ(std::count_if(flat.value.outline.begin(), flat.value.outline.end(),
                                [](const auto& c) { return c.kind == spark3d::kernel::SketchCurveKind::Circle; }), 1);
    };
    check();
    ASSERT_TRUE(session.Rebuild().ok);
    check();
}

TEST_F(ModelingFeaturesTest, SheetMetalFoldsNeedASheet) {
    ExpectRefused(On(Feature(FeatureType::SheetMetalFlange), AddBox(40, 40, 2)), "Select a straight edge");
    const auto solid = FlatPatternOf(session, AddBox(40, 40, 40, {100, 0, 0}));
    EXPECT_TRUE(solid.ok); // A thick plate is a sheet, too
}

TEST_F(ModelingFeaturesTest, PatchClosesAHoleRimOrCoversAFace) {
    const auto box = AddBox(40, 30, 20);
    Add(On(Feature(FeatureType::Hole, {{"diameter", 6}, {"throughAll", 1}}), box, Face(box, up)));
    const auto cover = Add(On(Feature(FeatureType::BoundaryPatch), box, Face(box, up)));
    EXPECT_NEAR(Area(cover), 1200.0, 1.0e-3);

    std::string rim;
    std::string straight;
    for (const auto& e : session.ListEdges(box)) {
        (std::abs(e.info.length - 6.0 * kPi) < 1.0e-3 ? rim : straight) = e.id;
    }
    auto patch = On(Feature(FeatureType::BoundaryPatch), box);
    patch.targetEdgeIds = {rim};
    EXPECT_NEAR(Area(Add(patch)), 9.0 * kPi, 1.0e-3);
    patch.targetEdgeIds = {straight};
    ExpectRefused(patch, "closed loop");
}

TEST_F(ModelingFeaturesTest, SurfacesCanBeExtendedTrimmedAndThickened) {
    const auto box = AddBox(40, 30, 20);
    const auto sheet = Add(On(Feature(FeatureType::ExtendSurface, {{"distance", 5}}), box, Face(box, up)));
    EXPECT_NEAR(Area(sheet), 50.0 * 40.0, 1.0e-3);

    const auto cutter = AddBox(20, 100, 100, {-15, -20, -20});
    auto trim = On(Feature(FeatureType::TrimSurface), sheet);
    trim.toolBodyId = cutter;
    Add(trim);
    EXPECT_NEAR(Area(sheet), 40.0 * 40.0, 1.0e-3);
    trim.targetBodyId = box;
    ExpectRefused(trim, "works on surfaces");

    const auto plate = Add(On(Feature(FeatureType::ThickenFace, {{"thickness", 3}}), sheet,
                              session.ListFaces(sheet).front().id));
    EXPECT_NEAR(Volume(plate), 40.0 * 40.0 * 3.0, 1.0e-3);
}

TEST_F(ModelingFeaturesTest, StitchTurnsAClosedSetOfSurfacesIntoASolid) {
    const auto box = AddBox(40, 30, 20);
    auto stitch = Feature(FeatureType::StitchSurfaces);
    for (const auto& face : session.ListFaces(box)) {
        stitch.toolBodyIds.push_back(Add(On(Feature(FeatureType::BoundaryPatch), box, face.id)));
    }
    ASSERT_EQ(session.ListBodies().size(), 7u);
    const auto solid = Add(stitch);
    EXPECT_EQ(session.ListBodies().size(), 2u);
    EXPECT_NEAR(std::abs(Volume(solid)), 24000.0, 1.0e-3);
    ASSERT_TRUE(session.Rebuild().ok);
    EXPECT_EQ(session.ListBodies().size(), 2u);
    ASSERT_TRUE(session.Undo().ok);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListBodies().size(), 7u);

    auto apart = Feature(FeatureType::StitchSurfaces);
    for (const double x : {0.0, 200.0}) {
        auto loft = Feature(FeatureType::LoftSurface);
        loft.origin = {x, 300, 0};
        apart.toolBodyIds.push_back(Add(loft));
    }
    ExpectRefused(apart, "do not meet");
}

TEST_F(ModelingFeaturesTest, MissingTargetsAreReported) {
    for (int i = static_cast<int>(FeatureType::Hole); i <= static_cast<int>(FeatureType::ThickenFace);
         ++i) {
        const auto type = static_cast<FeatureType>(i);
        const bool needsBody = BodyEffectOf(type) == BodyEffect::Changes ||
                               type == FeatureType::BoundaryPatch ||
                               type == FeatureType::ExtendSurface ||
                               type == FeatureType::ThickenFace || type == FeatureType::StitchSurfaces;
        if (needsBody) {
            EXPECT_FALSE(session.AddFeature(Feature(type)).ok) << i;
        }
    }
    EXPECT_TRUE(session.ListFeatures().empty());
}

TEST_F(ModelingFeaturesTest, AFeatureCanBeChangedAndSuppressed) {
    const auto box = AddBox(10, 10, 10);
    Add(On(Feature(FeatureType::Hole, {{"diameter", 4}, {"throughAll", 1}}), box, Face(box, up)));
    const double drilled = Volume(box);

    auto hole = session.ListFeatures().back();
    hole.name = "Bore";
    hole.suppressed = true;
    ASSERT_TRUE(session.UpdateFeature(hole).ok);
    EXPECT_NEAR(Volume(box), 1000.0, 1.0e-6);
    EXPECT_EQ(session.ListFeatures().back().name, "Bore");
    hole.suppressed = false;
    hole.parameters["diameter"] = 2.0;
    ASSERT_TRUE(session.UpdateFeature(hole).ok);
    EXPECT_NEAR(Volume(box), 1000.0 - kPi * 10.0, 1.0e-6);

    auto wrong = hole;
    wrong.parameters["colour"] = 1.0;
    EXPECT_FALSE(session.UpdateFeature(wrong).ok);
    wrong = hole;
    wrong.type = FeatureType::Rib;
    EXPECT_FALSE(session.UpdateFeature(wrong).ok);
    EXPECT_NEAR(Volume(box), 1000.0 - kPi * 10.0, 1.0e-6);

    ASSERT_TRUE(session.Undo().ok); // One step for every change
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(Volume(box), drilled, 1.0e-6);
}

TEST_F(ModelingFeaturesTest, OnlyFeaturesThatNothingNeedsCanBeRemoved) {
    const auto box = AddBox(10, 10, 10);
    Add(On(Feature(FeatureType::Hole, {{"diameter", 4}, {"throughAll", 1}}), box, Face(box, up)));
    const auto features = session.ListFeatures();
    EXPECT_FALSE(session.RemoveFeature(features.front().id).ok); // The hole is in this box.
    EXPECT_FALSE(session.RemoveFeature("feat_99").ok);
    EXPECT_EQ(session.ListFeatures().size(), 2u);
    ASSERT_TRUE(session.RemoveFeature(features.back().id).ok);
    EXPECT_NEAR(Volume(box), 1000.0, 1.0e-6);
    ASSERT_TRUE(session.RemoveFeature(features.front().id).ok);
    EXPECT_TRUE(session.ListBodies().empty());
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.ListBodies().size(), 1u);
}

TEST_F(ModelingFeaturesTest, EdgesPlaceAHole) {
    const auto box = AddBox(40, 30, 20);
    const auto edge = [&](Vec3 middle) {
        for (const auto& each : session.ListEdges(box)) {
            const Vec3& m = each.info.midpoint;
            if (std::abs(m.x - middle.x) + std::abs(m.y - middle.y) + std::abs(m.z - middle.z) < 1.0e-6) {
                return each.id;
            }
        }
        ADD_FAILURE() << "no such edge";
        return std::string();
    };
    const auto center = [&]() {
        for (const auto& f : session.ListFaces(box)) {
            if (f.info.surfaceType == FaceSurfaceType::Cylinder) {
                return f.info.centroid;
            }
        }
        return Vec3{};
    };
    auto hole = On(Feature(FeatureType::Hole, {{"diameter", 6}, {"throughAll", 1}, {"offsetU", 5}, {"offsetV", -2}, {"edgeDistance1", 8}, {"edgeDistance2", 11}}),
                   box, Face(box, up));
    hole.targetEdgeIds = {edge({0, 15, 20})};
    Add(hole);
    EXPECT_NEAR(center().x, 8.0, 1.0e-6);
    EXPECT_NEAR(center().y, 10.0, 1.0e-6); // Where the offsets put it
    hole.id = "feat_2";
    hole.targetEdgeIds.push_back(edge({20, 30, 20}));
    ASSERT_TRUE(session.UpdateFeature(hole).ok);
    EXPECT_NEAR(center().x, 8.0, 1.0e-6);
    EXPECT_NEAR(center().y, 19.0, 1.0e-6);
    ASSERT_TRUE(session.SetParameter("feat_1", "dx", 60).ok); // It keeps its distance from the edges.
    EXPECT_NEAR(center().x, 8.0, 1.0e-6);

    auto wrong = hole;
    wrong.id.clear();
    wrong.targetEdgeIds = {edge({0, 15, 20}), edge({60, 15, 20})};
    ExpectRefused(wrong, "run the same way");

    // A round edge gives the center.
    std::string rim;
    for (const auto& each : session.ListEdges(box)) {
        if (each.info.curveType == spark3d::kernel::EdgeCurveType::Circle && each.info.center.z > 19.0) {
            rim = each.id;
        }
    }
    const double before = Volume(box);
    auto wider = On(Feature(FeatureType::Hole, {{"diameter", 10}, {"depth", 4}, {"offsetU", 9}}), box, Face(box, up));
    wider.targetEdgeIds = {rim};
    Add(wider);
    EXPECT_NEAR(before - Volume(box), kPi * (25.0 - 9.0) * 4.0, 1.0e-3);
}

TEST_F(ModelingFeaturesTest, ASpotfaceCountsTheDepthFromItsBottom) {
    const auto box = AddBox(40, 40, 20);
    Add(On(Feature(FeatureType::Hole, {{"kind", kSpotfaceHole}, {"diameter", 6}, {"depth", 10}, {"headDiameter", 14}, {"headDepth", 2}}), box,
           Face(box, up)));
    EXPECT_NEAR(Volume(box), 32000.0 - kPi * (49.0 * 2.0 + 9.0 * 10.0), 1.0e-3);
}

TEST_F(ModelingFeaturesTest, APipeThreadMakesTheHoleNarrower) {
    const auto box = AddBox(40, 40, 30);
    auto hole = On(Feature(FeatureType::Hole, {{"diameter", 16}, {"pitch", 1.8}, {"tapped", 1}, {"taperThread", 1}, {"depth", 20}, {"threadDepth", 16}}), box, Face(box, up));
    Add(hole);
    const double cone = kPi * 16.0 / 3.0 * (64.0 + 8.0 * 7.5 + 7.5 * 7.5); // 1 in 16 of the diameter
    EXPECT_NEAR(Volume(box), 48000.0 - cone - kPi * 7.5 * 7.5 * 4.0, 1.0e-2);
    hole.parameters["modeled"] = 1;
    ExpectRefused(hole, "taper cannot be cut");
}

TEST_F(ModelingFeaturesTest, AShellHasWallsOfItsOwnOrToBothSides) {
    const auto box = AddBox(40, 30, 20);
    auto shell = On(Feature(FeatureType::Shell, {{"thickness", -2}, {"otherWalls", 1}, {"otherThickness", 5}}), box);
    shell.targetFaceIds = {Face(box, up), Face(box, right)};
    Add(shell);
    EXPECT_NEAR(Volume(box), 24000.0 - 33.0 * 26.0 * 18.0, 1.0e-3);
    EXPECT_TRUE(session.ValidateBody(box).isValid);

    const auto other = AddBox(40, 30, 20, {100, 0, 0});
    auto both = On(Feature(FeatureType::Shell, {{"thickness", -2}, {"thickness2", 1}}), other);
    both.targetFaceIds = {Face(other, up)};
    Add(both);
    const double inner = 36.0 * 26.0 * 18.0;
    EXPECT_GT(Volume(other), 24000.0 - inner + 0.9 * (40.0 * 30.0 + 140.0 * 20.0)); // Its outer edges are round
    EXPECT_LT(Volume(other), 42.0 * 32.0 * 21.0 - inner + 1.0e-3);
    EXPECT_TRUE(session.ValidateBody(other).isValid);
}

TEST_F(ModelingFeaturesTest, AShellSaysThatItsWallIsTooThick) {
    const auto box = AddBox(40, 30, 20);
    auto shell = On(Feature(FeatureType::Shell, {{"thickness", -15}}), box);
    shell.targetFaceIds = {Face(box, up)};
    for (const double thickness : {-15.0, -16.0, -19.0, -20.0, -25.0, -50.0}) {
        shell.parameters["thickness"] = thickness;
        const auto result = session.AddFeature(shell);
        EXPECT_FALSE(result.ok) << thickness;
        EXPECT_NE(result.error.find("too thick"), std::string::npos) << thickness << ": " << result.error;
    }
    EXPECT_NEAR(Volume(box), 24000.0, 1.0e-6);
    shell.parameters["thickness"] = -14.0;
    Add(shell);
    EXPECT_NEAR(Volume(box), 24000.0 - 12.0 * 2.0 * 6.0, 1.0e-3);
}

/// Joining two boxes to an L leaves its flat sides in pieces, and the library refuses to hollow that.
TEST_F(ModelingFeaturesTest, AShellWorksOnABodyThatWasJoined) {
    const auto foot = AddBox(60, 50, 6, {-30, -50, 0});
    const auto back = AddBox(60, 6, 50, {-30, -6, 0});
    auto join = On(Feature(FeatureType::Boolean), foot);
    join.toolBodyId = back;
    Add(join);
    const double solid = 60.0 * (50.0 * 6.0 + 6.0 * 44.0);
    ASSERT_NEAR(Volume(foot), solid, 1.0e-3);
    ASSERT_GT(session.ListFaces(foot).size(), 8U) << "the sides are no longer in pieces, so this tests nothing";

    const auto shellWith = [&](auto opens) {
        auto shell = On(Feature(FeatureType::Shell, {{"thickness", -2}}), foot);
        for (const auto& face : session.ListFaces(foot)) {
            if (opens(face.info)) {
                shell.targetFaceIds.push_back(face.id);
            }
        }
        return shell;
    };
    // A 2 mm wall along the outline of the L. It is round at the inner corner.
    const double inner = 46.0 * 2.0 + 2.0 * 44.0 + (4.0 - kPi);
    const auto isEnd = [](const auto& face) { return std::abs(face.normal.x) > 0.999; };
    Add(shellWith(isEnd));
    EXPECT_NEAR(Volume(foot), solid - 60.0 * inner, 1.0e-2);
    EXPECT_TRUE(session.ValidateBody(foot).isValid);
    ASSERT_TRUE(session.Undo().ok);

    // Without an open face, the ends have a wall too.
    Add(shellWith([](const auto&) { return false; }));
    EXPECT_NEAR(Volume(foot), solid - 56.0 * inner, 1.0e-2);
    EXPECT_TRUE(session.ValidateBody(foot).isValid);
    ASSERT_TRUE(session.Undo().ok);

    // Walls of another thickness at the bottom
    auto two = shellWith(isEnd);
    two.targetFaceIds.push_back(Face(foot, {0, 0, -1}));
    two.parameters["otherWalls"] = 1;
    two.parameters["otherThickness"] = 3;
    Add(two);
    EXPECT_GT(Volume(foot), solid - 60.0 * inner + 0.9 * 60.0 * 46.0);
    EXPECT_TRUE(session.ValidateBody(foot).isValid);
}

/// Opening one piece of a divided side must not open the rest of that side.
TEST_F(ModelingFeaturesTest, AShellOpensOnlyTheChosenPieceOfASide) {
    const auto foot = AddBox(60, 50, 6, {-30, -50, 0});
    const auto back = AddBox(60, 6, 50, {-30, -6, 0});
    auto join = On(Feature(FeatureType::Boolean), foot);
    join.toolBodyId = back;
    Add(join);
    auto shell = On(Feature(FeatureType::Shell, {{"thickness", -2}}), foot);
    for (const auto& face : session.ListFaces(foot)) {
        if (std::abs(face.info.normal.x) > 0.999 && face.info.centroid.z > 10.0) {
            shell.targetFaceIds.push_back(face.id);
        }
    }
    ASSERT_EQ(shell.targetFaceIds.size(), 2U);
    const auto result = session.AddFeature(shell);
    if (result.ok) { // The ends of the foot stay closed, so there is more left than with open ends.
        EXPECT_GT(Volume(foot), 22988.5 + 1.0);
        EXPECT_TRUE(session.ValidateBody(foot).isValid);
    } else {
        EXPECT_NEAR(Volume(foot), 60.0 * (50.0 * 6.0 + 6.0 * 44.0), 1.0e-3);
    }
}

TEST_F(ModelingFeaturesTest, AShellWithoutAnOpenFaceIsHollowInside) {
    const auto box = AddBox(80, 60, 30);
    const auto shellOf = [&](double thickness) { return On(Feature(FeatureType::Shell, {{"thickness", thickness}}), box); };
    Add(shellOf(-2));
    EXPECT_NEAR(Volume(box), 144000.0 - 76.0 * 56.0 * 26.0, 1.0e-3);
    EXPECT_TRUE(session.ValidateBody(box).isValid);
    EXPECT_EQ(session.ListFaces(box).size(), 12U);
    ASSERT_TRUE(session.Undo().ok);

    Add(shellOf(2)); // Walls around the body, with round edges
    EXPECT_GT(Volume(box), 2.0 * (2.0 * 80.0 * 60.0 + 2.0 * 80.0 * 30.0 + 2.0 * 60.0 * 30.0));
    EXPECT_LT(Volume(box), 84.0 * 64.0 * 34.0 - 144000.0);
    ASSERT_TRUE(session.Undo().ok);

    for (const double thickness : {-15.0, -16.0, -29.0, -31.0, -35.0, -100.0}) {
        const auto result = session.AddFeature(shellOf(thickness));
        EXPECT_FALSE(result.ok) << thickness;
        EXPECT_NE(result.error.find("too thick"), std::string::npos) << thickness << ": " << result.error;
    }
    // Two sizes that turn inside out look like a body again.
    const auto bar = AddBox(80, 30, 30, {0, 100, 0});
    EXPECT_FALSE(session.AddFeature(On(Feature(FeatureType::Shell, {{"thickness", -20}}), bar)).ok);
    EXPECT_NEAR(Volume(bar), 72000.0, 1.0e-6);
}

TEST_F(ModelingFeaturesTest, AChamferCoversAPartOfAnEdge) {
    const auto box = AddBox(40, 30, 20);
    std::string edge;
    for (const auto& each : session.ListEdges(box)) {
        if (each.info.midpoint.y < 1.0e-6 && each.info.midpoint.z > 19.9 && each.info.length > 39.0) {
            edge = each.id;
        }
    }
    auto chamfer = On(Feature(FeatureType::Chamfer, {{"distance", 3}, {"partLength", 10}, {"partStart", 5}}), box);
    chamfer.targetEdgeIds = {edge};
    Add(chamfer);
    EXPECT_NEAR(Volume(box), 24000.0 - 4.5 * 10.0, 1.0e-3);
    ASSERT_FALSE(session.SetParameter("feat_2", "partStart", 31).ok);
}

TEST_F(ModelingFeaturesTest, PatternsFillADistanceAndGoBothWays) {
    const auto box = AddBox(10, 10, 10);
    Add(On(Feature(FeatureType::PatternRectangular, {{"countX", 5}, {"countY", 1}, {"spacingX", 80}, {"total", 1}, {"bothSides", 1}}), box));
    EXPECT_NEAR(Volume(box), 5000.0, 1.0e-6);
    auto bounds = session.GetBodyBoundingBox(box).value;
    EXPECT_NEAR(bounds.min.x, -40.0, 1.0e-3);
    EXPECT_NEAR(bounds.max.x, 50.0, 1.0e-3);

    const auto turned = AddBox(10, 10, 10, {50, -5, 0});
    Add(On(Feature(FeatureType::PatternCircular, {{"count", 3}, {"angleDeg", 90}, {"total", 0}, {"bothSides", 1}}), turned));
    bounds = session.GetBodyBoundingBox(turned).value;
    EXPECT_NEAR(bounds.min.y, -60.0, 1.0e-3);
    EXPECT_NEAR(bounds.max.y, 60.0, 1.0e-3);
    EXPECT_NEAR(bounds.min.x, -5.0, 1.0e-3);
}

} // namespace
TEST_F(ModelingFeaturesTest, TappedHoleIsDrilledForItsThread) {
    const auto box = AddBox(40, 40, 20);
    auto hole = On(Feature(FeatureType::Hole, {{"diameter", 8}, {"depth", 15}, {"tapped", 1}, {"pitch", 1.25}, {"threadDepth", 12}}),
                   box, Face(box, up));
    Add(hole);
    const double drilled = 32000.0 - kPi * 3.375 * 3.375 * 15.0; // 6.75 mm drill
    EXPECT_NEAR(Volume(box), drilled, 1.0e-3);

    ASSERT_TRUE(session.SetParameter("feat_2", "modeled", 1).ok);
    const double groove = drilled - Volume(box);
    EXPECT_GT(groove, 0.35 * kPi * (16.0 - 3.375 * 3.375) * 12.0);
    EXPECT_LT(groove, 0.75 * kPi * (16.0 - 3.375 * 3.375) * 12.0);
    EXPECT_TRUE(session.ValidateBody(box).isValid);

    hole.parameters["threadDepth"] = 16;
    hole.parameters["offsetU"] = 12;
    ExpectRefused(hole, "deeper than the hole");
    hole.parameters["pitch"] = 5;
    ExpectRefused(hole, "pitch does not fit");
}

TEST_F(ModelingFeaturesTest, AThreadGoesThroughBothWallsOfAGap) {
    const auto box = AddBox(40, 40, 30);
    // A slot that is open at three sides leaves two plates that hang together at the back.
    auto cut = Feature(FeatureType::Boolean);
    cut.targetBodyId = box;
    cut.toolBodyId = AddBox(35, 40, 10, {0, 0, 10});
    cut.booleanOp = spark3d::kernel::BooleanOp::Cut;
    const auto frame = Add(cut);
    const double before = Volume(frame);
    std::string top; // The bottom of the slot points up too.
    for (const auto& face : session.ListFaces(frame)) {
        if (face.info.normal.z > 0.999 && face.info.centroid.z > 25.0) {
            top = face.id;
        }
    }
    Add(On(Feature(FeatureType::Hole, {{"diameter", 6}, {"throughAll", 1}, {"tapped", 1}, {"pitch", 1}, {"modeled", 1}}),
           frame, top));
    const double one = (before - Volume(frame)) / 20.0; // Per mm of both walls
    EXPECT_GT(one, kPi * 2.5 * 2.5 * 1.1);
    EXPECT_LT(one, kPi * 9.0);
}

TEST_F(ModelingFeaturesTest, PatternsLeaveOutChosenCopies) {
    const auto plate = AddBox(100, 60, 5);
    Add(On(Feature(FeatureType::Hole, {{"diameter", 4}, {"throughAll", 1}}), plate, Face(plate, up)));
    auto pattern = On(Feature(FeatureType::PatternRectangular, {{"countX", 3}, {"countY", 2}, {"spacingX", 15}, {"spacingY", 20}}), plate);
    pattern.referenceFeatureIds = {"feat_2"};
    pattern.skippedCopies = {PatternCopy(1), PatternCopy(2, 1)};
    Add(pattern);
    const double hole = kPi * 4.0 * 5.0;
    EXPECT_NEAR(Volume(plate), 30000.0 - 4.0 * hole, 1.0e-3); // Of six
    ASSERT_TRUE(session.SetParameter("feat_3", "countX", 4).ok);
    EXPECT_NEAR(Volume(plate), 30000.0 - 6.0 * hole, 1.0e-3); // Of eight, without the same two

    const auto path = std::filesystem::temp_directory_path() / "spark3d_skipped_copies.spark3d";
    ASSERT_TRUE(SaveDocument(session.ExportState(), path));
    const auto loaded = LoadDocument(path);
    std::filesystem::remove(path);
    ASSERT_TRUE(loaded) << loaded.error;
    EXPECT_EQ(loaded.value.features.back().skippedCopies, pattern.skippedCopies);

    auto round = On(Feature(FeatureType::PatternCircular, {{"count", 3}}), plate);
    round.referenceFeatureIds = {"feat_2"};
    round.skippedCopies = {1, 2};
    ExpectRefused(round, "Every copy is left out");
}

TEST_F(ModelingFeaturesTest, FacesAreSplitAndStaySplit) {
    const auto box = AddBox(40, 30, 20);
    const auto countUp = [&]() {
        int count = 0;
        for (const auto& face : session.ListFaces(box)) {
            count += face.info.normal.z > 0.999 && std::abs(face.info.centroid.z - 20.0) < 1.0e-6 ? 1 : 0;
        }
        return count;
    };
    const auto corner = session.GetBodyBoundingBox(box).value.min;
    auto split = On(Feature(FeatureType::SplitFace, {{"plane", 0}, {"offset", corner.x + 15.0}}), box);
    split.targetFaceIds = {Face(box, up)};
    const auto front = Face(box, {0, -1, 0});
    Add(split);
    EXPECT_NEAR(Volume(box), 24000.0, 1.0e-6);
    EXPECT_EQ(session.ListFaces(box).size(), 7u); // Only the chosen face is divided
    EXPECT_EQ(countUp(), 2);
    EXPECT_TRUE(session.ValidateBody(box).isValid);
    EXPECT_EQ(Face(box, {0, -1, 0}), front);

    // Moving another face joins what it makes with its neighbors, but not the two halves.
    Add(On(Feature(FeatureType::PushPullFace, {{"offset", 5}}), box, front));
    EXPECT_NEAR(Volume(box), 28000.0, 1.0e-6);
    EXPECT_GE(countUp(), 2);

    split.parameters["offset"] = 1000;
    split.targetFaceIds = {Face(box, up)};
    ExpectRefused(split, "does not divide");
}
