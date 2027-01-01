#include "sketch_model_fixture.hpp"

#include <algorithm>

// The library lists the faces of an offset by their places in memory. What a user selected has to stay the same face.

namespace {

using namespace spark3d;
using namespace spark3d::document;
using namespace spark3d::tests;
using kernel::HollowSpec;
using kernel::KernelAdapter;

/// The places of all faces and edges, in the order in which they are listed.
std::vector<Vec3> Listed(const kernel::Shape& shape) {
    std::vector<Vec3> places;
    for (const auto& face : KernelAdapter::EnumerateFaces(shape)) {
        places.push_back(face.centroid);
    }
    for (const auto& edge : KernelAdapter::EnumerateEdges(shape)) {
        places.push_back(edge.midpoint);
    }
    return places;
}

class SteadyOrderTest : public SketchModelTest {
protected:
    /// Makes the same shape several times, each time from a copy at other places in memory.
    void IsSteady(const kernel::Shape& body, const std::function<kernel::Result<kernel::Shape>(const kernel::Shape&)>& make) {
        const auto text = KernelAdapter::SerializeBrep(body);
        ASSERT_TRUE(text) << text.error;
        std::vector<Vec3> first;
        for (std::size_t round = 0; round < 6; ++round) {
            for (std::size_t i = 0; i < 400; ++i) {
                moved_.emplace_back(16 + (i * i * (round + 7)) % 300);
            }
            const auto copy = KernelAdapter::DeserializeBrep(text.value);
            ASSERT_TRUE(copy) << copy.error;
            const auto made = make(copy.value);
            ASSERT_TRUE(made) << made.error;
            EXPECT_TRUE(KernelAdapter::Validate(made.value).isValid);
            kept_.push_back(made.value);
            const auto listed = Listed(made.value);
            if (round == 0) {
                first = listed;
            }
            ASSERT_EQ(listed.size(), first.size());
            for (std::size_t i = 0; i < listed.size(); ++i) {
                const double off = std::abs(listed[i].x - first[i].x) + std::abs(listed[i].y - first[i].y) + std::abs(listed[i].z - first[i].z);
                ASSERT_LT(off, 1e-6) << "round " << round << ", place " << i;
            }
        }
    }

private:
    std::vector<std::vector<char>> moved_;
    std::vector<kernel::Shape> kept_;
};

TEST_F(SteadyOrderTest, AShellListsItsFacesInTheSameOrderEachTime) {
    const auto box = KernelAdapter::MakeBox(40, 30, 20).value;
    const auto pin = KernelAdapter::MakeCylinder(6, 30, {{15, 12, -5}, {0, 0, 1}}).value;
    const auto lump = KernelAdapter::Boolean(box, pin, BooleanOp::Fuse);
    ASSERT_TRUE(lump) << lump.error;
    HollowSpec inside;
    inside.inside = 1.5;
    inside.openFaces = {5};
    HollowSpec outside = inside;
    std::swap(outside.inside, outside.outside);
    HollowSpec closed = inside;
    closed.openFaces.clear();
    HollowSpec uneven = inside;
    uneven.otherFaces = {0};
    uneven.otherThickness = 3;
    for (const auto& body : {box, lump.value}) {
        for (const auto& walls : {inside, outside, closed, uneven}) {
            IsSteady(body, [&](const kernel::Shape& copy) { return KernelAdapter::HollowSolid(copy, walls); });
        }
    }
}

TEST_F(SteadyOrderTest, AHoleInAShellStaysInItsWall) {
    const auto body = Box(40, 30, 20);
    FeatureNode pin = From(FeatureType::ExtrudeSketch, Sketch(Drawing().Circle({15, 12}, 6)), body);
    pin.parameters = {{param::kDistance, 25}};
    Add(pin);
    FeatureNode shell = From(FeatureType::Shell, {}, body);
    shell.targetFaceIds = {FaceWhere(body, [](const auto& f) { return f.normal.z > 0.9 && f.centroid.z > 24; })};
    shell.parameters = {{param::kThickness, -2}};
    Add(shell);
    const auto isLeft = [](const kernel::FaceInfo& f) { return f.normal.x > 0.9 && f.centroid.x < 10; };
    const auto wall = FaceWhere(body, isLeft);
    FeatureNode hole = From(FeatureType::Hole, {}, body);
    hole.targetFaceId = wall;
    hole.parameters = {{param::kDiameter, 4}, {param::kThroughAll, 0}, {param::kDepth, 1}};
    Add(hole);
    std::vector<std::vector<char>> moved;
    std::vector<std::unique_ptr<ICommandSession>> copies;
    for (std::size_t round = 0; round < 12; ++round) {
        for (std::size_t i = 0; i < 400; ++i) {
            moved.emplace_back(16 + (i * i * (round + 7)) % 300);
        }
        copies.push_back(session.Copy());
        ASSERT_TRUE(copies.back()->Rebuild().ok);
        const auto faces = copies.back()->ListFaces(body);
        const auto found = std::ranges::find(faces, wall, &FaceRef::id);
        ASSERT_NE(found, faces.end());
        EXPECT_TRUE(isLeft(found->info)) << "the name went to another face, round " << round;
    }
}

TEST_F(SteadyOrderTest, ASketchAtAPlaceOfItsOwnStaysThere) {
    FeatureNode f;
    f.type = FeatureType::Sketch;
    f.sketch = std::make_shared<const SketchData>(Drawing().Circle({0, 0}, 5).Data());
    f.parameters = {{param::kPlane, static_cast<double>(StandardPlane::XY)}, {param::kOffset, 13}};
    const auto id = Add(f);
    const auto height = [&] { return session.GetFeature(id)->plane.origin.z; };
    ASSERT_NEAR(height(), 13, 1e-9);
    ASSERT_TRUE(session.SetParameter(id, param::kPlane, static_cast<double>(StandardPlane::Free)).ok);
    EXPECT_NEAR(height(), 13, 1e-9);
    ASSERT_TRUE(session.Rebuild().ok);
    EXPECT_NEAR(height(), 13, 1e-9) << "each rebuild moved it by the offset again";
    const auto refused = session.SetParameter(id, param::kOffset, 20);
    EXPECT_FALSE(refused.ok);
    EXPECT_NE(refused.error.find("no offset"), std::string::npos) << refused.error;
}

} // namespace
