#include "sketch_model_fixture.hpp"

#include <algorithm>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>

// The faces that a feature makes have to keep their names when the part changes its size, or a hole jumps to another face.
// wall_names_tests.cpp has the same for the walls of a Shell.

namespace {

using namespace spark3d;
using namespace spark3d::tests;

class FaceOriginsTest : public SketchModelTest {
protected:
    /// A plate with a size that the tests change
    void MakePlate() {
        outline_ = Sketch(Drawing().Rect({0, 0}, {40, 60}));
        FeatureNode plate = From(FeatureType::ExtrudeSketch, outline_);
        plate.parameters = {{param::kDistance, 5}};
        plate_ = Add(plate);
        body_ = BodyOf(plate_);
    }

    /// A round bar along an edge of the plate. It comes out above, below and beside it, and ends inside of it.
    std::string AddBar() {
        FeatureNode bar = From(FeatureType::ExtrudeSketch, Sketch(Drawing().Circle({0, 0}, 10), StandardPlane::XZ, -10), body_);
        bar.parameters = {{param::kDistance, 30}};
        return Add(bar);
    }

    [[nodiscard]] std::map<std::string, kernel::FaceInfo> FacesOf(const std::string& feature) const {
        std::map<std::string, kernel::FaceInfo> out;
        for (const auto& face : session.ListFaces(body_)) {
            if (face.id.starts_with(body_ + "/face/" + feature + "/")) {
                out[face.id] = face.info;
            }
        }
        return out;
    }

    [[nodiscard]] std::map<std::string, Vec3> EdgesOf(const std::string& feature) const {
        std::map<std::string, Vec3> out;
        for (const auto& edge : session.ListEdges(body_)) {
            if (edge.id.starts_with(body_ + "/edge/" + feature + "/")) {
                out[edge.id] = edge.info.midpoint;
            }
        }
        return out;
    }

    void SetWidth(double width) {
        FeatureNode f = *session.GetFeature(outline_);
        f.sketch = std::make_shared<const SketchData>(Drawing().Rect({0, 0}, {40, width}).Data());
        const auto done = session.UpdateFeature(f);
        ASSERT_TRUE(done.ok) << done.error;
    }

    void SetHeight(double height) {
        const auto done = session.SetParameter(plate_, param::kDistance, height);
        ASSERT_TRUE(done.ok) << done.error;
    }

    /// Changes the plate, and expects that each face of `feature` still looks the same way, and that at the first size
    /// everything is where it was.
    void ExpectSteady(const std::string& feature) {
        const auto faces = FacesOf(feature);
        const auto edges = EdgesOf(feature);
        ASSERT_GE(faces.size(), 2U);
        const auto compare = [&](const std::string& when) {
            for (const auto& [id, now] : FacesOf(feature)) {
                const auto was = faces.find(id);
                if (was == faces.end()) {
                    continue;
                }
                EXPECT_EQ(now.surfaceType, was->second.surfaceType) << id << when;
                if (now.surfaceType == kernel::FaceSurfaceType::Plane) {
                    const Vec3& a = now.normal;
                    const Vec3& b = was->second.normal;
                    EXPECT_GT(a.x * b.x + a.y * b.y + a.z * b.z, 0.99) << id << when;
                }
            }
        };
        for (const double height : {12.0, 8.0, 3.0, 5.0}) {
            SetHeight(height);
            compare(", height " + std::to_string(height));
        }
        for (const double width : {45.0, 20.0, 70.0, 60.0}) {
            SetWidth(width);
            compare(", width " + std::to_string(width));
        }
        const auto after = FacesOf(feature);
        ASSERT_EQ(after.size(), faces.size());
        for (const auto& [id, was] : faces) {
            ASSERT_TRUE(after.contains(id)) << id;
            ExpectAt(after.at(id).centroid, was.centroid, id);
        }
        const auto edgesAfter = EdgesOf(feature);
        ASSERT_EQ(edgesAfter.size(), edges.size());
        for (const auto& [id, was] : edges) {
            ASSERT_TRUE(edgesAfter.contains(id)) << id;
            ExpectAt(edgesAfter.at(id), was, id);
        }
    }

    static void ExpectAt(const Vec3& now, const Vec3& was, const std::string& id) {
        EXPECT_LT(std::hypot(now.x - was.x, now.y - was.y, now.z - was.z), 1.0e-5) << id;
    }

    std::string outline_;
    std::string plate_;
    std::string body_;
};

TEST_F(FaceOriginsTest, AJoinedExtrusion) {
    MakePlate();
    ExpectSteady(AddBar());
}

TEST_F(FaceOriginsTest, AHoleStaysInTheEndOfAJoinedBar) {
    MakePlate();
    const auto bar = AddBar();
    FeatureNode hole = From(FeatureType::Hole, {}, body_);
    for (const auto& [id, face] : FacesOf(bar)) {
        if (face.surfaceType == kernel::FaceSurfaceType::Plane && face.normal.y < -0.9) {
            hole.targetFaceId = id;
        }
    }
    hole.parameters = {{param::kDiameter, 3}, {param::kThroughAll, 0}, {param::kDepth, 4}, {param::kOffsetU, 0}, {param::kOffsetV, 0}};
    const auto made = Add(hole);
    const auto middle = [&] {
        for (const auto& [id, face] : FacesOf(made)) {
            if (face.surfaceType == kernel::FaceSurfaceType::Cylinder) {
                return face.centroid;
            }
        }
        ADD_FAILURE() << "no hole";
        return Vec3{};
    };
    const double y = middle().y;
    for (const double height : {12.0, 8.0, 3.0, 5.0}) {
        SetHeight(height);
        EXPECT_NEAR(middle().y, y, 1.0e-6) << height;
    }
}

TEST_F(FaceOriginsTest, ACut) {
    MakePlate();
    // The slot is open to the side, and deeper than a thin plate.
    FeatureNode cut = From(FeatureType::ExtrudeSketch, Sketch(Drawing().Rect({-5, 10}, {15, 25}).Rect({20, 30}, {50, 42})), body_, BooleanOp::Cut);
    cut.parameters = {{param::kDistance, 4}};
    ExpectSteady(Add(cut));
}

TEST_F(FaceOriginsTest, ARevolution) {
    MakePlate();
    Drawing profile;
    profile.Rect({0, 10}, {12, 40});
    FeatureNode turned = From(FeatureType::RevolveSketch, Sketch(profile), body_);
    turned.parameters = {{param::kAngleDeg, 200}, {param::kAxisLine, kSketchAxisV}};
    ExpectSteady(Add(turned));
}

TEST_F(FaceOriginsTest, ASweep) {
    MakePlate();
    const auto at = [&](double x, double z) { return On(StandardPlane::XZ, {x, 30, z}); };
    const auto path = Sketch(Drawing().Chain({at(20, 2), at(20, 30), at(50, 30)}, false), StandardPlane::XZ, -30);
    FeatureNode sweep = From(FeatureType::SweepSketch, Sketch(Drawing().Rect({15, 20}, {25, 40}), StandardPlane::XY, 2), body_);
    sweep.referenceFeatureIds = {path};
    ExpectSteady(Add(sweep));
}

TEST_F(FaceOriginsTest, AnotherBodyThatIsJoined) {
    MakePlate();
    const auto other = Box(30, 12, 30, {-10, 20, -10});
    FeatureNode join;
    join.type = FeatureType::Boolean;
    join.targetBodyId = body_;
    join.toolBodyId = other;
    join.booleanOp = BooleanOp::Fuse;
    ExpectSteady(Add(join));
}

TEST_F(FaceOriginsTest, HolesOfASketch) {
    MakePlate();
    FeatureNode holes = From(FeatureType::Hole, Sketch(Drawing().Mark({10, 10}).Mark({30, 12}).Mark({20, 18}), StandardPlane::XY, 20), body_);
    holes.parameters = {{param::kDiameter, 4}, {param::kThroughAll, 1}};
    ExpectSteady(Add(holes));
}

TEST_F(FaceOriginsTest, TheFirstFacesOfABody) {
    // A plate with a fin, drawn in one sketch. The fin moves past the end of the plate, which gives other faces.
    const auto finAt = [](double x) { return Drawing().Rect({0, 0}, {40, 5}).Rect({x, 3}, {x + 6, 20}); };
    outline_ = Sketch(finAt(10));
    FeatureNode plate = From(FeatureType::ExtrudeSketch, outline_);
    plate.parameters = {{param::kDistance, 30}};
    plate_ = Add(plate);
    body_ = BodyOf(plate_);
    const auto normals = [&] {
        std::map<std::string, Vec3> out;
        for (const auto& face : session.ListFaces(body_)) {
            out[face.id] = face.info.normal;
        }
        return out;
    };
    const auto before = normals();
    for (const double x : {37.0, 34.0, -3.0, 10.0}) {
        FeatureNode f = *session.GetFeature(outline_);
        f.sketch = std::make_shared<const SketchData>(finAt(x).Data());
        const auto done = session.UpdateFeature(f);
        ASSERT_TRUE(done.ok) << done.error;
        for (const auto& [id, normal] : normals()) {
            if (const auto was = before.find(id); was != before.end()) {
                EXPECT_GT(normal.x * was->second.x + normal.y * was->second.y + normal.z * was->second.z, 0.99) << id << ", fin at " << x;
            }
        }
    }
    EXPECT_EQ(normals().size(), before.size());
}

TEST_F(FaceOriginsTest, TheSameNumbersAsInOlderVersionsAtFirst) {
    MakePlate();
    const auto bar = AddBar();
    int next = 0;
    for (const auto& face : session.ListFaces(body_)) { // In the order of the kernel
        if (face.id.starts_with(body_ + "/face/" + bar + "/")) {
            EXPECT_EQ(face.id, body_ + "/face/" + bar + "/" + std::to_string(next++));
        }
    }
    EXPECT_GE(next, 3);
}

} // namespace
