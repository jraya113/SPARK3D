// The feature Weld in a document: its bodies, its facts, files, and Weld All Joints.
#include "spark3d/document/bill_of_materials.hpp"
#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/document/welds.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>

namespace {

using namespace spark3d;
using namespace spark3d::document;
using kernel::Vec3;

class WeldFeatureTest : public ::testing::Test {
protected:
    CommandResult Try(const FeatureNode& f) { return session.AddFeature(f); }
    std::string Add(const FeatureNode& f) {
        const auto made = Try(f);
        EXPECT_TRUE(made.ok) << made.error;
        return made.ok ? made.affectedBodyIds.front() : std::string();
    }
    std::string Box(const Vec3& origin, const Vec3& size) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.name = "Plate";
        f.origin = origin;
        f.parameters = {{param::kDx, size.x}, {param::kDy, size.y}, {param::kDz, size.z}};
        return Add(f);
    }
    /// The flat face of a body that looks this way and lies furthest there.
    std::string Face(const std::string& body, const Vec3& way) const {
        std::string out;
        double most = -1.0e9;
        for (const auto& face : session.ListFaces(body)) {
            const auto along = [&](const Vec3& v) { return v.x * way.x + v.y * way.y + v.z * way.z; };
            if (along(face.info.normal) > 0.999 && along(face.info.centroid) > most) {
                most = along(face.info.centroid);
                out = face.id;
            }
        }
        EXPECT_FALSE(out.empty());
        return out;
    }
    FeatureNode Weld(WeldKind kind, const std::string& one, const Vec3& oneWay, const std::string& two, const Vec3& twoWay,
                     std::map<std::string, double> parameters = {}) const {
        FeatureNode f;
        f.type = FeatureType::Weld;
        f.name = "Weld";
        f.targetBodyId = one;
        f.targetFaceIds = {Face(one, oneWay)};
        f.toolBodyId = two;
        f.toolFaceId = Face(two, twoWay);
        f.parameters = std::move(parameters);
        f.parameters[param::kKind] = static_cast<double>(kind);
        return f;
    }
    double Volume(const std::string& body) const {
        const auto volume = session.GetBodyVolume(body);
        return volume ? volume.value : 0.0;
    }
    std::vector<std::string> Bodies() const {
        std::vector<std::string> out;
        for (const auto& body : session.ListBodies()) {
            out.push_back(body.id);
        }
        return out;
    }

    DocumentSession session;
};

TEST_F(WeldFeatureTest, AFilletIsABodyThatFollowsTheParts) {
    const auto plate = Box({-100, -100, -10}, {200, 200, 10});
    const auto post = Box({0, 0, 0}, {50, 50, 80});
    auto weld = Weld(WeldKind::Fillet, post, {1, 0, 0}, plate, {0, 0, 1}, {{param::kLeg, 6}, {param::kAllAround, 1}});
    weld.text = "ER70S-6";
    const auto made = Try(weld);
    ASSERT_TRUE(made.ok) << made.error;
    ASSERT_EQ(session.ListBodies().size(), 3u);
    const auto body = made.affectedBodyIds.front();
    EXPECT_NEAR(Volume(body), 3888.0, 1.0e-2);
    const auto facts = DescribeWeld(session, *session.GetFeature(made.affectedFeatureIds.front()));
    ASSERT_TRUE(facts) << facts.error;
    EXPECT_NEAR(facts.value.length, 200.0, 1.0e-6);
    EXPECT_NEAR(facts.value.volume, 3888.0, 1.0e-2);
    EXPECT_EQ(facts.value.filler, "ER70S-6");
    EXPECT_EQ(facts.value.pieces, 1);

    // A larger post gets a longer weld.
    const auto postStep = session.ListFeatures().at(1).id;
    ASSERT_TRUE(session.SetParameter(postStep, param::kDx, 70.0).ok);
    EXPECT_NEAR(Volume(body), 240.0 * 18.0 + 288.0, 1.0e-2);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(Volume(body), 3888.0, 1.0e-2);
}

TEST_F(WeldFeatureTest, AGrooveCutsBothPlates) {
    const auto left = Box({-60, 0, 0}, {60, 100, 10});
    const auto right = Box({0, 0, 0}, {60, 100, 10});
    const double before = Volume(left);
    const std::map<std::string, double> sizes{{param::kRootGap, 2}, {param::kRootFace, 2}, {param::kAngleDeg, 60}};
    const auto made = Try(Weld(WeldKind::V, left, {0, 0, 1}, right, {0, 0, 1}, sizes));
    ASSERT_TRUE(made.ok) << made.error;
    const double slope = 32.0 * std::tan(std::numbers::pi / 6.0);
    EXPECT_NEAR(Volume(left), before - 100.0 * (10.0 + slope), 1.0e-2);
    EXPECT_NEAR(Volume(right), before - 100.0 * (10.0 + slope), 1.0e-2);
    EXPECT_NEAR(Volume(left) + Volume(right) + Volume(made.affectedBodyIds.front()), 2.0 * before, 1.0e-2);
    // The facts come from the parts as they are now, with the groove.
    const auto facts = DescribeWeld(session, session.ListFeatures().back());
    ASSERT_TRUE(facts) << facts.error;
    EXPECT_NEAR(facts.value.length, 100.0, 1.0e-6);
    EXPECT_NEAR(facts.value.volume, 200.0 * (10.0 + slope), 1.0e-2);
}

TEST_F(WeldFeatureTest, ComesBackFromAFile) {
    const auto left = Box({-60, 0, 0}, {60, 100, 10});
    const auto right = Box({0, 0, 0}, {60, 100, 10});
    Add(Weld(WeldKind::V, left, {0, 0, 1}, right, {0, 0, 1}, {{param::kRootGap, 2}}));
    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto state = ParseDocument(text.value);
    ASSERT_TRUE(state) << state.error;
    DocumentSession other;
    ASSERT_TRUE(other.LoadState(state.value).ok);
    EXPECT_EQ(other.ListFeatures().back(), session.ListFeatures().back());
    ASSERT_TRUE(other.Rebuild().ok);
    EXPECT_NEAR(other.GetBodyVolume(left).value, Volume(left), 1.0e-6);
}

TEST_F(WeldFeatureTest, SpotsTakeNoFiller) {
    const auto lower = Box({0, 0, 0}, {100, 40, 2});
    const auto upper = Box({0, 0, 2}, {100, 40, 2});
    FeatureNode sketch;
    sketch.type = FeatureType::Sketch;
    sketch.name = "Spots";
    sketch.plane = {{0, 0, 4}, {0, 0, 1}, {1, 0, 0}};
    sketch.parameters[param::kPlane] = static_cast<double>(StandardPlane::Free);
    auto data = std::make_shared<SketchData>();
    data->points = {{1, 20, 20}, {2, 60, 20}};
    data->nextId = 3;
    sketch.sketch = data;
    const auto drawn = Try(sketch);
    ASSERT_TRUE(drawn.ok) << drawn.error;
    auto weld = Weld(WeldKind::Spot, lower, {0, 0, 1}, upper, {0, 0, 1}, {{param::kWidth, 6}});
    weld.referenceFeatureId = session.ListFeatures().back().id;
    const double before = Volume(lower) + Volume(upper);
    const auto body = Add(weld);
    EXPECT_NEAR(Volume(body), 2.0 * std::numbers::pi * 9.0 * 2.0, 1.0e-2);
    EXPECT_NEAR(Volume(lower) + Volume(upper) + Volume(body), before, 1.0e-2);
    const auto facts = DescribeWeld(session, session.ListFeatures().back());
    ASSERT_TRUE(facts) << facts.error;
    EXPECT_EQ(facts.value.pieces, 2);
    EXPECT_FALSE(TakesFiller(facts.value.kind));
}

TEST_F(WeldFeatureTest, SurfacingAddsALayer) {
    const auto plate = Box({0, 0, 0}, {50, 40, 10});
    FeatureNode f;
    f.type = FeatureType::Weld;
    f.name = "Layer";
    f.targetBodyId = plate;
    f.targetFaceIds = {Face(plate, {0, 0, 1})};
    f.parameters = {{param::kKind, static_cast<double>(WeldKind::Surfacing)}, {param::kThickness, 3}};
    EXPECT_NEAR(Volume(Add(f)), 6000.0, 1.0e-3);
}

TEST_F(WeldFeatureTest, WeldMetalIsWeighedAndNotCounted) {
    const auto plate = Box({-100, -100, -10}, {200, 200, 10});
    const auto one = Box({-80, 0, 0}, {50, 50, 80});
    const auto two = Box({20, 0, 0}, {50, 50, 80});
    ASSERT_TRUE(SetBodyMaterials(session, {one}, "Aluminum 6061").ok);
    std::vector<std::string> welds;
    for (const auto& post : {one, two}) {
        auto weld = Weld(WeldKind::Fillet, post, {1, 0, 0}, plate, {0, 0, 1}, {{param::kLeg, 6}, {param::kAllAround, 1}});
        weld.text = "ER4043";
        welds.push_back(Add(weld));
    }
    EXPECT_EQ(BodyMaterials(session).at(welds[0]), "Aluminum 6061");
    EXPECT_FALSE(BodyMaterials(session).contains(welds[1])) << "that of the document";
    const auto density = [](const std::string& material, const ComponentPart*) { return material == "Steel" ? 7850.0 : 2700.0; };
    const auto weldLines = [&] {
        auto lines = BillOfMaterials(session, "Steel", "Steel", density);
        std::erase_if(lines, [](const BomLine& line) { return !line.isWeld; });
        return lines;
    };
    EXPECT_EQ(weldLines().size(), 2u) << "one for each material";
    ASSERT_TRUE(SetBodyMaterials(session, {one}, "").ok);
    const auto lines = weldLines();
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_EQ(lines[0].name, "Weld metal ER4043");
    EXPECT_EQ(lines[0].count, 1);
    EXPECT_EQ(lines[0].bodies, welds);
    EXPECT_NEAR(lines[0].massKg, 2.0 * 3888.0e-9 * 7850.0, 1.0e-6);
    EXPECT_EQ(PartsOnly(BillOfMaterials(session, "Steel", "Steel", density)).size(), 3u) << "plate, posts, weld metal";
}

TEST_F(WeldFeatureTest, SaysWhatIsWrong) {
    const auto plate = Box({-100, -100, -10}, {200, 200, 10});
    const auto post = Box({0, 0, 0}, {50, 50, 80});
    const auto far = Box({0, 0, 200}, {50, 50, 80});
    EXPECT_FALSE(Try(Weld(WeldKind::Fillet, far, {1, 0, 0}, plate, {0, 0, 1})).ok);
    EXPECT_FALSE(Try(Weld(WeldKind::Fillet, post, {1, 0, 0}, plate, {0, 0, 1}, {{param::kLeg, 0}})).ok);
    auto lost = Weld(WeldKind::Fillet, post, {1, 0, 0}, plate, {0, 0, 1});
    lost.toolBodyId = "body_99";
    EXPECT_FALSE(Try(lost).ok);
    EXPECT_FALSE(Try(Weld(WeldKind::Spot, post, {1, 0, 0}, plate, {0, 0, 1})).ok); // No sketch
    EXPECT_EQ(session.ListBodies().size(), 3u);
}

TEST_F(WeldFeatureTest, WeldsAllJoints) {
    const auto plate = Box({-200, -200, -10}, {400, 400, 10});
    Box({-100, -100, 0}, {50, 50, 80}); // Two posts
    Box({50, 50, 0}, {50, 50, 80});
    Box({-200, 0, 0}, {400, 8, 60}); // A wall from edge to edge
    const auto more = Box({200, -200, -10}, {100, 400, 10}); // Another plate beside the first one
    const auto welds = ProposeWelds(session, Bodies(), {});
    ASSERT_TRUE(welds) << welds.error;
    int around = 0;
    int bothSides = 0;
    int grooves = 0;
    for (const auto& weld : welds.value) {
        const auto value = [&](const char* name) { const auto it = weld.parameters.find(name); return it == weld.parameters.end() ? 0.0 : it->second; };
        around += value(param::kAllAround) != 0.0 ? 1 : 0;
        bothSides += value(param::kBothSides) != 0.0 ? 1 : 0;
        grooves += value(param::kKind) == static_cast<double>(WeldKind::V) ? 1 : 0;
        const auto made = Try(weld);
        EXPECT_TRUE(made.ok) << made.error;
    }
    EXPECT_EQ(around, 2);
    EXPECT_EQ(bothSides, 1);
    EXPECT_EQ(grooves, 1);
    EXPECT_EQ(welds.value.size(), 4u);
    EXPECT_LT(Volume(more), 100.0 * 400.0 * 10.0);
    // Everything is welded now.
    const auto again = ProposeWelds(session, {plate, "body_2", "body_3", "body_4", more}, {});
    ASSERT_TRUE(again) << again.error;
    for (const auto& weld : again.value) {
        ADD_FAILURE() << weld.targetBodyId << " " << weld.toolBodyId << " " << weld.parameters.at(param::kKind);
    }
}

} // namespace
