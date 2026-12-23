#include "spark3d/document/component.hpp"
#include "spark3d/document/decals.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

namespace {

using namespace spark3d::document;
using spark3d::kernel::CoveredParts;
using spark3d::kernel::DecalPlace;
using spark3d::kernel::FaceSurfaceType;
using spark3d::kernel::OnPicture;
using spark3d::kernel::Vec3;

class DecalTest : public ::testing::Test {
protected:
    static std::string AddTo(DocumentSession& to, const FeatureNode& f) {
        const auto result = to.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        return result.affectedBodyIds.empty() ? std::string() : result.affectedBodyIds.back();
    }

    std::string Box(double dx, double dy, double dz, Vec3 origin = {}) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.origin = origin;
        f.parameters = {{"dx", dx}, {"dy", dy}, {"dz", dz}};
        return AddTo(session, f);
    }

    std::string Cylinder(double radius, double height) {
        FeatureNode f;
        f.type = FeatureType::Cylinder;
        f.parameters = {{"radius", radius}, {"height", height}};
        return AddTo(session, f);
    }

    [[nodiscard]] std::string FaceToward(const std::string& body, const Vec3& way) const {
        for (const auto& face : session.ListFaces(body)) {
            const Vec3& n = face.info.normal;
            if (face.info.surfaceType == FaceSurfaceType::Plane && n.x * way.x + n.y * way.y + n.z * way.z > 0.999) {
                return face.id;
            }
        }
        return {};
    }

    /// A picture that is half as high as wide
    static FeatureNode Picture(const std::string& body, const std::string& face, double width) {
        FeatureNode f;
        f.type = FeatureType::Decal;
        f.name = "Logo";
        f.targetBodyId = body;
        f.targetFaceIds = {face};
        f.parameters = {{"width", width}};
        f.picture = std::make_shared<const PictureFile>(PictureFile{"logo.png", std::string("\x89PNG\0data", 9), 0.5});
        return f;
    }

    static void ExpectAt(const DecalPlace& place, const Vec3& point, const Vec3& normal, double u, double v) {
        const auto found = OnPicture(place, point, normal);
        ASSERT_TRUE(found.has_value());
        EXPECT_NEAR(found->u, u, 1.0e-6);
        EXPECT_NEAR(found->v, v, 1.0e-6);
    }

    DocumentSession session;
};

TEST_F(DecalTest, LiesInTheMiddleOfAFlatFaceAndStandsUpright) {
    const auto block = Box(100, 60, 40);
    AddTo(session, Picture(block, FaceToward(block, {0, 0, 1}), 40.0));
    AddTo(session, Picture(block, FaceToward(block, {0, -1, 0}), 20.0));
    const auto decals = DecalsOf(session);
    ASSERT_EQ(decals.size(), 2U);
    ASSERT_EQ(decals[0].faces.size(), 1U);
    EXPECT_EQ(decals[0].bodyId, block);
    const Vec3 up{0, 0, 1};
    ExpectAt(decals[0].place, {50, 30, 40}, up, 0.5, 0.5);
    ExpectAt(decals[0].place, {30.001, 20.001, 40}, up, 0.000025, 0.00005);
    ExpectAt(decals[0].place, {60, 35, 40}, up, 0.75, 0.75);
    EXPECT_FALSE(OnPicture(decals[0].place, {71, 30, 40}, up)) << "Beside the picture";
    EXPECT_FALSE(OnPicture(decals[0].place, {50, 30, 0}, {0, 0, -1})) << "On the far side";
    ExpectAt(decals[1].place, {55, 0, 22}, {0, -1, 0}, 0.75, 0.7);
    EXPECT_EQ(session.ListBodies().size(), 1U);
    EXPECT_NEAR(session.ListBodies()[0].volume, 240000.0, 1.0e-6) << "It changes no shape";
}

TEST_F(DecalTest, MovesTurnsAndMirrors) {
    const auto block = Box(100, 60, 40);
    auto f = Picture(block, FaceToward(block, {0, 0, 1}), 40.0);
    f.parameters["offsetU"] = 10.0;
    f.parameters["offsetV"] = -5.0;
    f.parameters["turnDeg"] = 90.0;
    auto place = DecalOf(session, f).place;
    const Vec3 up{0, 0, 1};
    ExpectAt(place, {60, 25, 40}, up, 0.5, 0.5);
    ExpectAt(place, {60, 35, 40}, up, 0.75, 0.5); // Its right side is at the back now.
    f.parameters["flipped"] = 1.0;
    place = DecalOf(session, f).place;
    ExpectAt(place, {60, 35, 40}, up, 0.25, 0.5);
}

TEST_F(DecalTest, StaysWhenAHoleTakesAPartOfItsFaceAway) {
    const auto block = Box(100, 60, 40);
    const auto top = FaceToward(block, {0, 0, 1});
    AddTo(session, Picture(block, top, 40.0));
    FeatureNode hole;
    hole.type = FeatureType::Hole;
    hole.targetBodyId = block;
    hole.targetFaceId = top;
    hole.parameters = {{"diameter", 20.0}, {"depth", 10.0}, {"offsetU", 35.0}, {"offsetV", 5.0}};
    AddTo(session, hole);
    const auto decals = DecalsOf(session);
    ASSERT_EQ(decals.size(), 1U);
    ExpectAt(decals[0].place, {50, 30, 40}, {0, 0, 1}, 0.5, 0.5);
}

TEST_F(DecalTest, WrapsAroundARoundFace) {
    const auto rod = Cylinder(10.0, 50.0);
    std::string wall;
    for (const auto& face : session.ListFaces(rod)) {
        wall = face.info.surfaceType == FaceSurfaceType::Cylinder ? face.id : wall;
    }
    auto f = Picture(rod, wall, 20.0);
    const auto at = [](double degrees, double z) {
        const double angle = degrees * std::numbers::pi / 180.0;
        return std::pair{Vec3{10.0 * std::cos(angle), 10.0 * std::sin(angle), z}, Vec3{std::cos(angle), std::sin(angle), 0.0}};
    };
    auto place = DecalOf(session, f).place;
    EXPECT_NEAR(place.radius, 10.0, 1.0e-9);
    EXPECT_FALSE(place.isHole);
    const auto front = at(-90.0, 25.0);
    ExpectAt(place, front.first, front.second, 0.5, 0.5);
    // A quarter of the width is half a radius along the wall.
    const auto right = at(-90.0 + 0.5 * 180.0 / std::numbers::pi, 27.5);
    ExpectAt(place, right.first, right.second, 0.75, 0.75);
    EXPECT_FALSE(OnPicture(place, at(90.0, 25.0).first, at(90.0, 25.0).second));

    f.parameters["offsetU"] = 10.0 * std::numbers::pi; // To the back
    f.parameters["offsetV"] = 5.0;
    place = DecalOf(session, f).place;
    ExpectAt(place, at(90.0, 30.0).first, at(90.0, 30.0).second, 0.5, 0.5);
    ExpectAt(place, at(90.0 + 0.5 * 180.0 / std::numbers::pi, 30.0).first, at(90.0 + 0.5 * 180.0 / std::numbers::pi, 30.0).second, 0.75, 0.5);
}

TEST_F(DecalTest, OnTheWallOfAHoleIsReadableFromInside) {
    const auto block = Box(60, 60, 40);
    FeatureNode hole;
    hole.type = FeatureType::Hole;
    hole.targetBodyId = block;
    hole.targetFaceId = FaceToward(block, {0, 0, 1});
    hole.parameters = {{"diameter", 40.0}, {"depth", 40.0}, {"throughAll", 1.0}};
    AddTo(session, hole);
    std::string wall;
    for (const auto& face : session.ListFaces(block)) {
        wall = face.info.surfaceType == FaceSurfaceType::Cylinder ? face.id : wall;
    }
    const auto place = DecalOf(session, Picture(block, wall, 20.0)).place;
    EXPECT_TRUE(place.isHole);
    // The place is at y = 10 and looks to +y. For someone who looks at it, -x is on the right.
    ExpectAt(place, {30, 10, 20}, {0, 1, 0}, 0.5, 0.5);
    const auto beside = OnPicture(place, {30.0 - 20.0 * std::sin(0.1), 30.0 - 20.0 * std::cos(0.1), 20}, {std::sin(0.1), std::cos(0.1), 0});
    ASSERT_TRUE(beside.has_value());
    EXPECT_NEAR(beside->u, 0.6, 1.0e-6);
}

TEST_F(DecalTest, CoversPartsOfTriangles) {
    DecalPlace flat;
    flat.width = 10.0;
    flat.height = 10.0;
    const auto area = [](const auto& parts) {
        double all = 0.0;
        for (const auto& outline : parts) {
            for (std::size_t i = 0; i < outline.size(); ++i) {
                const auto& a = outline[i].onPicture;
                const auto& b = outline[(i + 1) % outline.size()].onPicture;
                all += 0.5 * (a.u * b.v - b.u * a.v);
                EXPECT_NEAR(outline[i].shares[0] + outline[i].shares[1] + outline[i].shares[2], 1.0, 1.0e-9);
            }
        }
        return all;
    };
    EXPECT_NEAR(area(CoveredParts(flat, {Vec3{-100, -100, 0}, {100, -100, 0}, {0, 200, 0}})), 1.0, 1.0e-9) << "All of it";
    EXPECT_NEAR(area(CoveredParts(flat, {Vec3{0, 0, 0}, {5, 0, 0}, {0, 5, 0}})), 0.125, 1.0e-9) << "All of the triangle";
    EXPECT_NEAR(area(CoveredParts(flat, {Vec3{0, 0, 0}, {10, 0, 0}, {0, 10, 0}})), 0.25, 1.0e-9) << "Cut at a corner";
    EXPECT_TRUE(CoveredParts(flat, {Vec3{6, 0, 0}, {16, 0, 0}, {6, 10, 0}}).empty());

    // A band around a rod: the wall of a prism with 24 sides, with the jump of the angle among them
    DecalPlace round = flat;
    round.normal = {-1, 0, 0};
    round.right = {0, -1, 0};
    round.up = {0, 0, 1};
    round.axis = {0, 0, 1};
    round.radius = 10.0;
    for (const double width : {15.0, 20.0 * std::numbers::pi}) {
        round.width = width;
        double all = 0.0;
        for (int i = 0; i < 24; ++i) {
            const double a = i * std::numbers::pi / 12.0;
            const double b = (i + 1) * std::numbers::pi / 12.0;
            const Vec3 low{10 * std::cos(a), 10 * std::sin(a), -20};
            const Vec3 next{10 * std::cos(b), 10 * std::sin(b), -20};
            const Vec3 high{low.x, low.y, 20};
            const Vec3 last{next.x, next.y, 20};
            all += area(CoveredParts(round, {low, next, last})) + area(CoveredParts(round, {low, last, high}));
        }
        EXPECT_NEAR(all, 1.0, 1.0e-9);
    }
}

TEST_F(DecalTest, IsRefusedWithoutPictureFaceOrSize) {
    const auto block = Box(10, 10, 10);
    const auto top = FaceToward(block, {0, 0, 1});
    auto f = Picture(block, top, 5.0);
    f.picture = nullptr;
    EXPECT_FALSE(session.AddFeature(f).ok);
    f = Picture(block, top, 0.0);
    EXPECT_FALSE(session.AddFeature(f).ok);
    f = Picture(block, top, 5.0);
    f.targetFaceIds.clear();
    EXPECT_FALSE(session.AddFeature(f).ok);
    f = Picture(block, top, 5.0);
    f.parameters["opacity"] = 150.0;
    EXPECT_FALSE(session.AddFeature(f).ok);
    f = Picture(block, top, 5.0);
    f.picture = std::make_shared<const PictureFile>(PictureFile{"line.png", "x", 0.0});
    EXPECT_FALSE(session.AddFeature(f).ok);
}

TEST_F(DecalTest, IsSavedAndFollowsAPlacedPart) {
    const auto file = std::filesystem::temp_directory_path() / "spark3d_decals.spark3d";
    Box(10, 10, 10, {-50, 0, 0}); // So that the faces of the block do not come first
    const auto block = Box(100, 60, 40);
    auto f = Picture(block, FaceToward(block, {0, 0, 1}), 40.0);
    f.parameters["opacity"] = 75.0;
    AddTo(session, f);
    ASSERT_TRUE(SaveDocument(session.ExportState(), file).ok);

    ComponentLibrary library;
    DocumentSession assembly;
    FeatureNode part;
    part.type = FeatureType::Component;
    part.componentFile = ComponentFileName(file);
    part.component = library.Load(part.componentFile);
    ASSERT_TRUE(part.component);
    ASSERT_EQ(part.component->decals.size(), 1U);
    EXPECT_EQ(part.component->decals[0].picture->data, f.picture->data);
    EXPECT_EQ(part.component->decals[0].picture->name, "logo.png");
    part.plane = PlaceFromAngles({200, 0, 0}, {0, 0, 90});
    const auto placed = AddTo(assembly, part);
    FeatureNode mirror;
    mirror.type = FeatureType::Mirror;
    mirror.targetBodyId = placed;
    mirror.parameters = {{"plane", 0.0}};
    AddTo(assembly, mirror);

    const auto decals = DecalsOf(assembly);
    ASSERT_EQ(decals.size(), 2U);
    EXPECT_DOUBLE_EQ(decals[0].opacity, 0.75);
    const Vec3 up{0, 0, 1};
    ExpectAt(decals[0].place, {170, 50, 40}, up, 0.5, 0.5);
    ExpectAt(decals[0].place, {170, 60, 40}, up, 0.75, 0.5);
    ExpectAt(decals[1].place, {-170, 50, 40}, up, 0.5, 0.5);
    ExpectAt(decals[1].place, {-170, 60, 40}, up, 0.25, 0.5); // Text stays readable.
    for (const auto& decal : decals) {
        ASSERT_EQ(decal.faces.size(), 1U);
        const auto faces = assembly.ListFaces(decal.bodyId);
        const auto face = std::find_if(faces.begin(), faces.end(), [&](const auto& each) { return each.currentIndex == decal.faces[0]; });
        ASSERT_NE(face, faces.end());
        EXPECT_NEAR(face->info.normal.z, 1.0, 1.0e-9);
        EXPECT_NEAR(face->info.area, 6000.0, 1.0e-6);
    }
    std::filesystem::remove(file);
}

} // namespace
