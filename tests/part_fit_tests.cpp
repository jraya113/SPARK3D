#include "sketch_model_fixture.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/part_fit.hpp"

namespace spark3d::tests {
namespace {

using kernel::KernelAdapter;
using kernel::Shape;

class PartFitTest : public ::testing::Test {
protected:
    static Shape Plate(double height, double hole, std::vector<double> at) {
        Shape out = KernelAdapter::MakeBox(80, 40, height).value;
        for (const double x : at) {
            const auto rod = KernelAdapter::MakeCylinder(0.5 * hole, height + 2, {{x, 20, -1}, {0, 0, 1}}).value;
            out = KernelAdapter::Boolean(out, rod, BooleanOp::Cut).value;
        }
        return out;
    }
    std::string Place(const char* name, const Shape& shape, kernel::Plane3 place) {
        auto part = std::make_shared<ComponentPart>();
        part->name = name;
        part->file = std::string("/") + name + ".spark3d";
        part->shape = shape;
        part->bounds = KernelAdapter::ComputeBoundingBox(shape).value;
        FeatureNode f;
        f.type = FeatureType::Component;
        f.name = name;
        f.componentFile = part->file;
        f.component = part;
        f.plane = place;
        if (session.ListFeatures().empty()) {
            f.parameters[param::kGrounded] = 1.0;
        }
        const auto added = session.AddFeature(f);
        EXPECT_TRUE(added.ok) << added.error;
        return added.ok ? added.affectedBodyIds.at(0) : std::string();
    }
    int Freedom(const std::string& body) const {
        const auto features = session.ListFeatures();
        return session.GetAssemblyState().freedom.at(ComponentOfBody(features, body).component->id);
    }
    DocumentSession session;
};

TEST_F(PartFitTest, PartsAreHeldWhereTheyLie) {
    Place("base", Plate(10, 9, {15, 60}), {{0, 0, 0}, {0, 0, 1}, {1, 0, 0}});
    const auto lid = Place("lid", Plate(5, 9, {15, 60}), {{0, 0, 10}, {0, 0, 1}, {1, 0, 0}});
    ASSERT_EQ(Freedom(lid), 6);
    const auto before = session.GetBodyBoundingBox(lid).value;
    const auto ideas = SuggestConstraints(session);
    EXPECT_EQ(ideas.size(), 3U) << "two holes and the faces between the plates";
    ASSERT_TRUE(session.AddFeatures(ideas).ok);
    EXPECT_EQ(Freedom(lid), 0);
    const auto after = session.GetBodyBoundingBox(lid).value;
    EXPECT_NEAR(after.min.x, before.min.x, 1e-4);
    EXPECT_NEAR(after.min.z, before.min.z, 1e-4);
    EXPECT_TRUE(SuggestConstraints(session).empty()) << "nothing is left to hold";
}

TEST_F(PartFitTest, APartFindsItsPlaceByItsHoles) {
    Place("base", Plate(10, 9, {15, 60}), {{0, 0, 0}, {0, 0, 1}, {1, 0, 0}});
    const auto lid = Place("lid", Plate(5, 9, {15, 60}), {{150, 90, 40}, {0, 1, 0}, {0, 0, 1}});
    const auto places = FindFittingPlaces(session, lid);
    ASSERT_FALSE(places.empty());
    EXPECT_EQ(places.front().matches, 2);
    ASSERT_TRUE(session.SetComponentPlaces({places.front().place}).ok);
    const auto box = session.GetBodyBoundingBox(lid).value;
    EXPECT_NEAR(box.max.z - box.min.z, 5, 1e-3) << "flat on the base";
    EXPECT_TRUE(std::abs(box.min.z - 10) < 1e-3 || std::abs(box.max.z) < 1e-3) << box.min.z;
    ASSERT_TRUE(session.AddFeatures(SuggestConstraints(session, lid)).ok);
    EXPECT_EQ(Freedom(lid), 0);
}

TEST_F(PartFitTest, APinFindsAHole) {
    Place("base", Plate(10, 8.2, {30}), {{0, 0, 0}, {0, 0, 1}, {1, 0, 0}});
    const auto shank = KernelAdapter::MakeCylinder(4, 9, {{0, 0, -9}, {0, 0, 1}}).value;
    const auto pin = KernelAdapter::Boolean(KernelAdapter::MakeCylinder(7, 4, {{0, 0, 0}, {0, 0, 1}}).value, shank, BooleanOp::Fuse).value;
    const auto body = Place("pin", pin, {{200, 0, 0}, {1, 0, 0}, {0, 1, 0}});
    const auto places = FindFittingPlaces(session, body);
    ASSERT_FALSE(places.empty());
    ASSERT_TRUE(session.SetComponentPlaces({places.front().place}).ok);
    const auto box = session.GetBodyBoundingBox(body).value;
    EXPECT_NEAR(0.5 * (box.min.x + box.max.x), 30, 1e-3);
    EXPECT_NEAR(0.5 * (box.min.y + box.max.y), 20, 1e-3);
    EXPECT_TRUE(std::abs(box.max.z - 14) < 1e-3 || std::abs(box.min.z + 4) < 1e-3) << "the head lies on the plate";
}

} // namespace
} // namespace spark3d::tests
