#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/render/building_looks.hpp"
#include "spark3d/render/renderer.hpp"
#include "spark3d/render/trees.hpp"
#include "spark3d/render/shape_mesh.hpp"

#include "denoiser.hpp"
#include "environment.hpp"
#include "geometry.hpp"
#include "lamps.hpp"
#include "smoothing.hpp"
#include "surface.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <random>
#include <set>
#include <sstream>

using namespace spark3d;
using namespace spark3d::render;

namespace {

std::shared_ptr<const Mesh> MeshOf(const std::string& id, const kernel::Result<kernel::Shape>& shape) {
    EXPECT_TRUE(shape) << shape.error;
    const auto mesh = MeshOfShape(id, shape.value);
    EXPECT_TRUE(mesh) << mesh.error;
    return mesh.value;
}

std::shared_ptr<const Mesh> Box(const std::string& id = "box", kernel::Vec3 corner = {-10.0, -10.0, 0.0}) {
    return MeshOf(id, kernel::KernelAdapter::MakeBox(20.0, 20.0, 20.0, corner));
}
std::shared_ptr<const Mesh> Ball(double radius = 10.0, kernel::Vec3 center = {0.0, 0.0, 10.0}) {
    return MeshOf("ball", kernel::KernelAdapter::MakeSphere(radius, center));
}

/// A photo of surroundings that shine the same from every side.
std::shared_ptr<const Image> EvenLight(float light) {
    auto image = std::make_shared<Image>();
    image->width = 16;
    image->height = 8;
    image->pixels.assign(128, {light, light, light});
    return image;
}

/// A photo of a dark room with light straight above. It lights level ground as much as every other photo.
std::shared_ptr<const Image> LightFromAbove() {
    auto image = std::make_shared<Image>();
    image->width = 16;
    image->height = 32;
    image->pixels.assign(512, {});
    std::fill_n(image->pixels.begin(), 16, Vec3f{1.0F, 1.0F, 1.0F});
    return image;
}

Scene SceneOf(std::shared_ptr<const Mesh> mesh, const Material& material) {
    Scene scene;
    scene.objects.push_back({std::move(mesh), material, {}});
    scene.ground = Ground::None;
    return scene;
}

Camera FromTheFront() {
    Camera camera;
    camera.position = {0.0F, -100.0F, 10.0F};
    camera.target = {0.0F, 0.0F, 10.0F};
    camera.viewAngle = 25.0F;
    return camera;
}

std::array<int, 4> PixelOf(const Picture& picture, double x, double y) {
    const auto column = static_cast<std::size_t>(x * picture.width);
    const auto row = static_cast<std::size_t>(y * picture.height);
    const std::size_t at = 4 * (row * static_cast<std::size_t>(picture.width) + column);
    return {picture.rgba[at], picture.rgba[at + 1], picture.rgba[at + 2], picture.rgba[at + 3]};
}

Picture Render(const Scene& scene, const Camera& camera, int passes = 8, ToneSettings tone = {}, RenderSize size = {60, 40}) {
    const auto picture = RenderPicture(std::make_shared<PreparedScene>(scene), camera, size, passes, tone);
    EXPECT_TRUE(picture.has_value());
    return picture.value_or(Picture{});
}

std::string HdrHeader(int width, int height) {
    return "#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y " + std::to_string(height) + " +X " + std::to_string(width) + "\n";
}

} // namespace

TEST(RenderHdr, ReadsPlainPixels) {
    std::string file = HdrHeader(2, 1);
    file += std::string("\x80\x40\x20\x81", 4); // 1, 0.5, 0.25
    file += std::string("\x80\x80\x80\x83", 4); // 4, 4, 4
    std::istringstream in(file);
    const auto image = ReadHdr(in);
    ASSERT_TRUE(image) << image.error;
    ASSERT_EQ(image.value.width, 2);
    ASSERT_EQ(image.value.height, 1);
    EXPECT_NEAR(image.value.At(0, 0).x, 1.0F, 0.01F);
    EXPECT_NEAR(image.value.At(0, 0).y, 0.5F, 0.01F);
    EXPECT_NEAR(image.value.At(0, 0).z, 0.25F, 0.01F);
    EXPECT_NEAR(image.value.At(1, 0).x, 4.0F, 0.04F);
}

TEST(RenderHdr, ReadsPackedLines) {
    std::string file = HdrHeader(8, 1);
    file += std::string("\x02\x02\x00\x08", 4);
    file += std::string("\x88\x80", 2);                         // Eight times the same red
    file += std::string("\x08\x00\x10\x20\x30\x40\x50\x60\x70", 9); // Eight different greens
    file += std::string("\x88\x00", 2);
    file += std::string("\x88\x81", 2);
    std::istringstream in(file);
    const auto image = ReadHdr(in);
    ASSERT_TRUE(image) << image.error;
    EXPECT_NEAR(image.value.At(7, 0).x, 1.0F, 0.01F);
    EXPECT_LT(image.value.At(1, 0).y, image.value.At(6, 0).y);
}

TEST(RenderHdr, RefusesDamagedFiles) {
    const std::vector<std::string> files{
        "",
        "not a picture",
        HdrHeader(2, 2) + "abc",
        HdrHeader(-4, 2),
        HdrHeader(2000000000, 2000000000),
        HdrHeader(8, 1) + std::string("\x02\x02\x00\x08\xff\x80", 6), // Runs past the end of the line
    };
    for (const auto& file : files) {
        std::istringstream in(file);
        EXPECT_FALSE(ReadHdr(in)) << file.substr(0, 60);
    }
    EXPECT_FALSE(ReadHdr(std::filesystem::path("no such file.hdr")));
}

TEST(RenderMaterials, HaveUniqueNamesAndSensibleValues) {
    std::set<std::string> ids;
    std::set<std::string> names;
    for (const auto& m : MaterialLibrary()) {
        EXPECT_TRUE(ids.insert(m.id).second) << m.id;
        EXPECT_TRUE(names.insert(m.name).second) << m.name;
        EXPECT_FALSE(m.group.empty()) << m.id;
        EXPECT_LE(MaxOf(m.color), 1.0F) << m.id;
        EXPECT_GE(m.roughness, 0.0F) << m.id;
        EXPECT_LE(m.roughness, 1.0F) << m.id;
        EXPECT_EQ(FindMaterial(m.id), &m);
    }
    EXPECT_GE(ids.size(), 60U);
    EXPECT_EQ(FindMaterial("no such material"), nullptr);
}

TEST(RenderMesh, KeepsFacesAndSharpEdges) {
    const auto box = Box();
    EXPECT_EQ(box->bodyId, "box");
    EXPECT_EQ(box->triangles.size(), 12U);
    EXPECT_EQ(std::set<int>(box->faceOfTriangle.begin(), box->faceOfTriangle.end()).size(), 6U);
    std::set<int> edges;
    for (const auto& edge : box->sharpEdges) {
        edges.insert(edge.edge);
        EXPECT_NEAR(Dot(edge.normalA, edge.normalB), 0.0F, 1.0e-4F);
    }
    EXPECT_EQ(edges.size(), 12U);
    EXPECT_TRUE(Ball()->sharpEdges.empty());
}

TEST(RenderMesh, RefusesEmptyShapes) {
    EXPECT_FALSE(MeshOfShape("nothing", kernel::Shape{}));
}

TEST(RenderMesh, NormalsPointOutwards) {
    const auto ball = Ball(10.0, {0.0, 0.0, 0.0});
    for (std::size_t i = 0; i < ball->positions.size(); ++i) {
        EXPECT_GT(Dot(Normalized(ball->positions[i]), ball->normals[i]), 0.99F);
    }
}

TEST(RenderGeometry, FindsTheSameTriangleAsTryingAll) {
    const std::vector<std::shared_ptr<const Mesh>> meshes{Ball(), Box("box", {5.0, 5.0, 0.0})};
    // With Embree, and with the tree that takes its place on tablets.
    const Geometry geometry(meshes);
    const Geometry own(meshes, true);
    EXPECT_FALSE(own.UsesEmbree());
#ifdef SPARK3D_HAS_EMBREE
    EXPECT_TRUE(geometry.UsesEmbree());
#endif
    std::mt19937 random(7);
    std::uniform_real_distribution<float> place(-30.0F, 30.0F);
    int found = 0;
    for (int i = 0; i < 300; ++i) {
        const Vec3f from{place(random), place(random), place(random)};
        const Ray ray{from, Normalized(Vec3f{place(random), place(random), place(random)} * 0.4F - from)};
        float nearest = std::numeric_limits<float>::max();
        for (const auto& mesh : meshes) {
            for (const auto& t : mesh->triangles) {
                const Vec3f a = mesh->positions[t[0]];
                const Vec3f ab = mesh->positions[t[1]] - a;
                const Vec3f ac = mesh->positions[t[2]] - a;
                const Vec3f n = Cross(ab, ac);
                const float distance = Dot(a - ray.from, n) / Dot(ray.direction, n);
                const Vec3f p = ray.from + ray.direction * distance - a;
                const float u = Dot(Cross(p, ac), n) / Dot(n, n);
                const float v = Dot(Cross(ab, p), n) / Dot(n, n);
                if (distance > 0.0F && u >= 0.0F && v >= 0.0F && u + v <= 1.0F) {
                    nearest = std::min(nearest, distance);
                }
            }
        }
        found += nearest < 1.0e30F ? 1 : 0;
        for (const Geometry* tree : {&geometry, &own}) {
            const Hit hit = tree->FirstHit(ray, std::numeric_limits<float>::max());
            EXPECT_EQ(tree->IsBlocked(ray, std::numeric_limits<float>::max()), hit.found);
            if (nearest < 1.0e30F) {
                EXPECT_NEAR(hit.distance, nearest, 1.0e-2F);
                const auto spot = tree->PlaceOf(ray, hit);
                EXPECT_GT(std::abs(Dot(spot.normal, spot.flatNormal)), 0.9F);
                EXPECT_FALSE(tree->IsBlocked(ray, nearest * 0.99F));
            } else {
                EXPECT_FALSE(hit.found);
            }
        }
    }
    EXPECT_GT(found, 50);
}

TEST(RenderGeometry, WorksWithoutTriangles) {
    const Geometry geometry({});
    EXPECT_FALSE(geometry.FirstHit({{0.0F, 0.0F, 0.0F}, {0.0F, 0.0F, 1.0F}}, 1.0e30F).found);
}

TEST(RenderGeometry, RoundsSharpEdgesOnlyNearby) {
    const auto box = Box();
    const std::vector<Object> objects{{box, {}, {}}};
    const Geometry geometry({box});
    const EdgeRounding edges(geometry, objects, 1.0F);
    const auto normalAt = [&](float x) {
        const Ray ray{{x, 0.0F, 50.0F}, {0.0F, 0.0F, -1.0F}};
        return edges.Bend(geometry.PlaceOf(ray, geometry.FirstHit(ray, 1.0e30F)));
    };
    EXPECT_NEAR(normalAt(0.0F).z, 1.0F, 1.0e-5F);
    EXPECT_NEAR(normalAt(8.5F).z, 1.0F, 1.0e-5F);
    EXPECT_GT(normalAt(9.9F).x, 0.5F);
    EXPECT_LT(normalAt(-9.9F).x, -0.5F);
}

TEST(RenderLight, DensityMatchesHowOftenDirectionsArePicked) {
    for (const auto lighting : {Lighting::SoftStudio, Lighting::DarkStudio, Lighting::SunAndSky, Lighting::Overcast}) {
        Scene scene;
        scene.lighting = lighting;
        const Environment light(scene);
        std::mt19937 random(3);
        std::uniform_real_distribution<float> unit(0.0F, 0.99999F);
        double level = 0.0;
        double whole = 0.0;
        constexpr int kCount = 60000;
        for (int i = 0; i < kCount; ++i) {
            const auto sample = light.Pick({unit(random), unit(random)});
            ASSERT_GT(sample.density, 0.0F);
            EXPECT_NEAR(light.Density(sample.direction) / sample.density, 1.0F, 0.05F);
            level += std::max(0.0F, sample.direction.z) * Luminance(sample.light) / sample.density;
            // The densities of all directions add up to one.
            const float z = 2.0F * unit(random) - 1.0F;
            const float phi = 2.0F * kPi * unit(random);
            const float r = std::sqrt(1.0F - z * z);
            whole += static_cast<double>(light.Density({r * std::cos(phi), r * std::sin(phi), z})) * 4.0 * kPi;
        }
        EXPECT_NEAR(level / kCount / Luminance(light.OnLevelGround()), 1.0, 0.03);
        if (lighting != Lighting::SunAndSky) { // The sun is too small to be found by chance
            EXPECT_NEAR(whole / kCount, 1.0, 0.1);
        }
    }
}

TEST(RenderLight, AllSetupsLightALevelSurfaceAlike) {
    Scene scene;
    const float usual = Luminance(Environment(scene).OnLevelGround());
    for (const auto lighting : {Lighting::ProductTent, Lighting::DarkStudio, Lighting::WarmRoom, Lighting::SunAndSky, Lighting::Overcast}) {
        scene.lighting = lighting;
        EXPECT_NEAR(Luminance(Environment(scene).OnLevelGround()) / usual, 1.0F, 0.05F);
    }
}

TEST(RenderSurface, NoMaterialAddsLight) {
    std::mt19937 random(11);
    std::uniform_real_distribution<float> unit(0.0F, 0.99999F);
    const Vec3f up{0.0F, 0.0F, 1.0F};
    for (const auto& material : MaterialLibrary()) {
        if (material.transmission > 0.0F) {
            continue;
        }
        for (const float tilt : {0.1F, 0.8F, 1.35F}) {
            const Vec3f out{std::sin(tilt), 0.0F, std::cos(tilt)};
            double sum = 0.0;
            constexpr int kCount = 3000;
            for (int i = 0; i < kCount; ++i) {
                Surface surface = SurfaceAt(material, {50.0F * unit(random), 50.0F * unit(random), 0.0F}, up, up, unit(random));
                surface.normal = up;
                surface.coatNormal = up;
                const Bounce bounce = SampleReflection(surface, out, unit(random), {unit(random), unit(random)});
                sum += bounce.valid ? MaxOf(bounce.weight) : 0.0F;
            }
            EXPECT_LT(sum / kCount, 1.06) << material.id << " at " << tilt;
            EXPECT_GT(sum / kCount, 0.0) << material.id << " at " << tilt;
        }
    }
}

TEST(RenderPicture, WhiteBallDisappearsInEvenWhiteLight) {
    // Every white surface sends all light on, so in even light it looks like its surroundings.
    Material white;
    white.color = {1.0F, 1.0F, 1.0F};
    white.metallic = 1.0F;
    white.roughness = 0.3F;
    Scene scene = SceneOf(Ball(), white);
    scene.lighting = Lighting::Photo;
    scene.photo = EvenLight(0.5F);
    scene.backdrop = Backdrop::Surroundings;
    const Picture picture = Render(scene, FromTheFront(), 64, {Tone::Straight, 0.0F, true});
    const auto middle = PixelOf(picture, 0.5, 0.5);
    const auto corner = PixelOf(picture, 0.02, 0.02);
    for (std::size_t i = 0; i < 3; ++i) {
        EXPECT_NEAR(middle[i], corner[i], 6);
    }
}

/// The same scene in dim light gets as bright as in strong light, as for the eye.
TEST(RenderPicture, AutomaticBrightnessEvensOutTheLight) {
    const auto brightness = [](float strength, bool automatic) {
        Scene scene;
        scene.objects.push_back({Box(), {}, {}});
        scene.lightStrength = strength;
        ToneSettings tone;
        tone.automatic = automatic;
        const auto prepared = std::make_shared<const PreparedScene>(std::move(scene));
        Camera camera;
        camera.position = {60.0F, -60.0F, 50.0F};
        const auto picture = RenderPicture(prepared, camera, {48, 32}, 8, tone);
        double sum = 0.0;
        for (std::size_t i = 0; i < picture->rgba.size(); i += 4) {
            sum += picture->rgba[i];
        }
        return sum / static_cast<double>(picture->rgba.size() / 4);
    };
    EXPECT_LT(brightness(0.02F, false), 0.5 * brightness(1.0F, false));
    EXPECT_NEAR(brightness(0.02F, true), brightness(1.0F, true), 6.0);
}

TEST(RenderBuildings, NamesOfMaterialsGiveLooks) {
    const auto look = [](const char* name, BuildingSide side = BuildingSide::Any) {
        const auto* found = LookOfBuildingMaterial(name, side);
        return found ? found->id : std::string();
    };
    EXPECT_EQ(look("Brick, Fired Clay"), "brick_wall");
    EXPECT_EQ(look("Clay tiles", BuildingSide::Roof), "roof_tiles_red");
    EXPECT_EQ(look("Beton C30/37"), "concrete");
    EXPECT_EQ(look("Oak"), "wood_oak");
    EXPECT_EQ(look("Oak", BuildingSide::Floor), "wood_floor");
    EXPECT_EQ(look("Gipskarton"), "plaster");
    EXPECT_EQ(look("Something"), "");
}

TEST(RenderBuildings, TreesStandAroundTheHouseAndNotInTheWay) {
    TreePlaces places{{0.0F, 0.0F, 0.0F}, {10000.0F, 8000.0F, 6000.0F}, {{5000.0F, -20000.0F, 1600.0F}}, 12};
    const auto trees = MakeTrees(places, -150.0F);
    ASSERT_EQ(trees.size(), 24U);
    for (const auto& tree : trees) {
        float x = 0.0F;
        float y = 0.0F;
        for (const auto& p : tree.mesh->positions) {
            EXPECT_GE(p.z, -400.0F);
            x += p.x / static_cast<float>(tree.mesh->positions.size());
            y += p.y / static_cast<float>(tree.mesh->positions.size());
        }
        EXPECT_FALSE(x > 0.0F && x < 10000.0F && y > 0.0F && y < 8000.0F) << "inside the house";
        EXPECT_FALSE(std::abs(x - 5000.0F) < 2000.0F && y < 0.0F) << "before the camera";
    }
    places.cameras.clear();
    places.count = 1000000;
    EXPECT_LE(MakeTrees(places, 0.0F).size(), 2U * kMostTrees);
}

TEST(RenderPicture, IsTheSameEachTime) {
    const Scene scene = SceneOf(Box(), *FindMaterial("steel_machined"));
    EXPECT_EQ(Render(scene, FromTheFront()).rgba, Render(scene, FromTheFront()).rgba);
}

TEST(RenderPicture, BackdropKeepsItsColorOrIsTransparent) {
    Scene scene = SceneOf(Ball(), *FindMaterial("plastic_red"));
    scene.backdropTop = {0.0F, 0.0F, 1.0F};
    scene.backdropBottom = scene.backdropTop;
    const Picture plain = Render(scene, FromTheFront());
    EXPECT_EQ(PixelOf(plain, 0.02, 0.5), (std::array<int, 4>{0, 0, 255, 255}));
    const auto middle = PixelOf(plain, 0.5, 0.5);
    EXPECT_GT(middle[0], 2 * middle[2]);

    scene.backdrop = Backdrop::Transparent;
    const Picture clear = Render(scene, FromTheFront());
    EXPECT_EQ(PixelOf(clear, 0.02, 0.5)[3], 0);
    EXPECT_EQ(PixelOf(clear, 0.5, 0.5)[3], 255);
}

TEST(RenderPicture, InvisibleFloorShowsOnlyTheShadow) {
    Scene scene = SceneOf(Box(), *FindMaterial("plastic_gray"));
    scene.ground = Ground::Shadow;
    scene.lighting = Lighting::SunAndSky;
    scene.sunHeight = 50.0F;
    scene.backdrop = Backdrop::Transparent;
    Camera above;
    above.position = {0.0F, -1.0F, 200.0F};
    above.target = {0.0F, 0.0F, 0.0F};
    above.viewAngle = 25.0F;
    const Picture picture = Render(scene, above, 48);
    int darkest = 0;
    for (int y = 0; y < picture.height; ++y) {
        for (int x = 0; x < picture.width; ++x) {
            const auto pixel = PixelOf(picture, (x + 0.5) / picture.width, (y + 0.5) / picture.height);
            if (pixel[0] + pixel[1] + pixel[2] == 0) {
                darkest = std::max(darkest, pixel[3]);
            }
        }
    }
    EXPECT_GT(darkest, 100);                         // The shadow
    EXPECT_LT(PixelOf(picture, 0.02, 0.02)[3], 60); // Open ground
}

/// Looks down at the top of a box that a lamp above it lights.
Scene UnderALamp(const Lamp& lamp) {
    Material white = *FindMaterial("plastic_white");
    white.color = {0.5F, 0.5F, 0.5F};
    white.roughness = 1.0F;
    white.coat = 0.0F;
    Scene scene = SceneOf(Box(), white);
    scene.lighting = Lighting::Dark;
    scene.lamps.push_back(lamp);
    return scene;
}
Camera FromAbove() {
    Camera camera;
    camera.position = {0.0F, -1.0F, 200.0F};
    camera.target = {0.0F, 0.0F, 20.0F};
    camera.viewAngle = 7.0F;
    return camera;
}

TEST(RenderLamps, AreAsBrightAtTheirTargetAsOtherLight) {
    Lamp lamp;
    lamp.position = {0.0F, 0.0F, 100.0F};
    lamp.target = {0.0F, 0.0F, 20.0F};
    const int beside = PixelOf(Render(UnderALamp(lamp), FromAbove(), 48), 0.5, 0.5)[1];
    lamp.position = {0.0F, 0.0F, 400.0F};
    const int away = PixelOf(Render(UnderALamp(lamp), FromAbove(), 48), 0.5, 0.5)[1];
    lamp.radius = 60.0F;
    const int large = PixelOf(Render(UnderALamp(lamp), FromAbove(), 48), 0.5, 0.5)[1];
    Scene even = UnderALamp({});
    even.lamps.clear();
    even.lighting = Lighting::Photo;
    // From above as well, because a surface gives back less of the light that comes in at a low angle.
    even.photo = LightFromAbove();
    const int usual = PixelOf(Render(even, FromAbove(), 48), 0.5, 0.5)[1];
    EXPECT_GT(usual, 80);
    EXPECT_NEAR(beside, usual, 6);
    EXPECT_NEAR(away, usual, 6);
    EXPECT_NEAR(large, usual, 6);
}

TEST(RenderLamps, HaveAColorABeamAndAShadow) {
    Lamp lamp;
    lamp.position = {5.0F, 0.0F, 100.0F};
    lamp.target = {5.0F, 0.0F, 20.0F};
    lamp.color = {1.0F, 0.1F, 0.1F};
    lamp.beam = 6.0F; // About 8 mm wide on the box
    Scene scene = UnderALamp(lamp);
    const Picture spot = Render(scene, FromAbove(), 48);
    const auto lit = PixelOf(spot, 0.5 + 5.0 / 33.0, 0.5);
    EXPECT_GT(lit[0], lit[1] + 60);
    EXPECT_LT(PixelOf(spot, 0.5 - 5.0 / 33.0, 0.5)[0], 5);

    // Something between the lamp and the box keeps the light away. Something behind the lamp does not.
    scene.lamps[0].beam = 0.0F;
    scene.objects.push_back({MeshOf("lid", kernel::KernelAdapter::MakeBox(4.0, 4.0, 1.0, {3.0, -2.0, 60.0})), scene.objects[0].material, {}});
    Camera beside = FromAbove();
    beside.position = {-150.0F, -1.0F, 120.0F};
    beside.target = {5.0F, 0.0F, 20.0F};
    beside.viewAngle = 2.0F;
    EXPECT_LT(PixelOf(Render(scene, beside, 48), 0.5, 0.5)[0], 40);
    scene.lamps[0].position.z = 55.0F;
    EXPECT_GT(PixelOf(Render(scene, beside, 48), 0.5, 0.5)[0], 80);
}

TEST(RenderLamps, AreReflectedButNotSeen) {
    Material mirror = *FindMaterial("steel_polished");
    mirror.roughness = 0.05F;
    Scene scene = SceneOf(Ball(), mirror);
    scene.lighting = Lighting::Dark;
    scene.backdrop = Backdrop::Color;
    scene.backdropTop = scene.backdropBottom = {0.2F, 0.2F, 0.2F};
    Lamp lamp;
    lamp.position = {0.0F, -60.0F, 10.0F}; // Between the camera and the ball
    lamp.target = {0.0F, 0.0F, 10.0F};
    lamp.radius = 5.0F;
    scene.lamps.push_back(lamp);
    const Picture picture = Render(scene, FromTheFront(), 48);
    EXPECT_GT(PixelOf(picture, 0.5, 0.5)[1], 240);
    EXPECT_LT(PixelOf(picture, 0.5, 0.35)[1], 40);
    EXPECT_NEAR(PixelOf(picture, 0.02, 0.5)[1], PixelOf(picture, 0.98, 0.5)[1], 1);
}

TEST(RenderLamps, TwoWaysToFindALampGiveTheSameLight) {
    // The renderer weighs directions towards the lamp against directions of the surface. The
    // average over both must be the light that falls on the surface.
    Lamp lamp;
    lamp.position = {30.0F, 0.0F, 50.0F};
    lamp.target = {0.0F, 0.0F, 0.0F};
    lamp.radius = 15.0F;
    Lamp second = lamp;
    second.position = {-20.0F, 10.0F, 40.0F};
    const Lamps lamps({lamp, second});
    std::mt19937 dice(3);
    std::uniform_real_distribution<float> any(0.0F, 1.0F);
    const Vec3f from{};
    double picked = 0.0;
    double met = 0.0;
    constexpr int kTries = 400000;
    for (int i = 0; i < kTries; ++i) {
        const auto sample = lamps.Pick(from, any(dice), {any(dice), any(dice)});
        picked += static_cast<double>(sample.light.y * sample.direction.z / sample.density) / kTries;
        // All directions of the upper half, each as likely as any other
        const float z = any(dice);
        const float around = 6.2831853F * any(dice);
        const float level = std::sqrt(1.0F - z * z);
        const Ray ray{from, {level * std::cos(around), level * std::sin(around), z}};
        met += static_cast<double>(lamps.Along(ray, 1.0e6F, from, 0.0F).y * z) * 6.2831853 / kTries;
    }
    double whole = 0.0;
    for (const auto& light : lamps.OnLevelGround(from)) {
        whole += static_cast<double>(light.y);
    }
    EXPECT_NEAR(picked, whole, 0.01 * whole);
    EXPECT_NEAR(met, whole, 0.03 * whole);
}

TEST(RenderPicture, SingleFacesCanHaveTheirOwnMaterial) {
    const auto box = Box();
    Scene scene = SceneOf(box, *FindMaterial("plastic_blue"));
    const auto prepared = std::make_shared<PreparedScene>(scene);
    const auto front = PickInPicture(*prepared, FromTheFront(), 1.5, 0.5, 0.5);
    ASSERT_TRUE(front.has_value());
    EXPECT_EQ(front->bodyId, "box");
    EXPECT_NEAR(front->point.y, -10.0F, 1.0e-3F);
    EXPECT_NEAR(front->distance, 90.0F, 1.0e-2F);
    EXPECT_FALSE(PickInPicture(*prepared, FromTheFront(), 1.5, 0.01, 0.5).has_value());

    scene.objects[0].faceMaterials.emplace_back(front->face, *FindMaterial("plastic_red"));
    const auto pixel = PixelOf(Render(scene, FromTheFront()), 0.5, 0.5);
    EXPECT_GT(pixel[0], pixel[2]);
}

TEST(RenderPicture, ADecalShowsItsPictureOnItsFaceOnly) {
    Scene scene = SceneOf(Box(), *FindMaterial("plastic_white"));
    const auto front = PickInPicture(PreparedScene(scene), FromTheFront(), 1.5, 0.5, 0.5);
    ASSERT_TRUE(front.has_value());
    auto picture = std::make_shared<Picture>();
    *picture = {2, 2, {255, 0, 0, 255, 0, 0, 255, 255,     // Red and blue above
                       0, 255, 0, 255, 255, 255, 255, 0}}; // Green and nothing below
    Decal decal;
    decal.picture = picture;
    decal.faces = {front->face};
    decal.place.middle = {0.0, -10.0, 10.0};
    decal.place.normal = {0.0, -1.0, 0.0};
    decal.place.right = {1.0, 0.0, 0.0};
    decal.place.up = {0.0, 0.0, 1.0};
    decal.place.width = 16.0;
    decal.place.height = 16.0;
    scene.objects[0].decals = {decal};
    const auto shown = Render(scene, FromTheFront());
    const auto strongest = [&](double x, double y) {
        const auto pixel = PixelOf(shown, x, y);
        const int least = std::min({pixel[0], pixel[1], pixel[2]});
        const int most = std::max({pixel[0], pixel[1], pixel[2]});
        return most - least < 40 ? -1 : pixel[0] == most ? 0 : pixel[1] == most ? 1 : 2;
    };
    // The picture is 44 mm high at the face, and 1.5 times as wide.
    EXPECT_EQ(strongest(0.42, 0.37), 0);
    EXPECT_EQ(strongest(0.58, 0.37), 2);
    EXPECT_EQ(strongest(0.42, 0.63), 1);
    EXPECT_EQ(strongest(0.58, 0.63), -1) << "See-through";

    scene.objects[0].decals[0].faces = {front->face + 1};
    const auto bare = PixelOf(Render(scene, FromTheFront()), 0.42, 0.37);
    EXPECT_LT(std::abs(static_cast<int>(bare[0]) - static_cast<int>(bare[2])), 40);
}

TEST(RenderPicture, GlassLetsTheBackgroundThrough) {
    Scene scene = SceneOf(Box(), *FindMaterial("glass"));
    scene.objects.push_back({Box("behind", {-10.0, 40.0, 0.0}), *FindMaterial("plastic_red"), {}});
    const auto pixel = PixelOf(Render(scene, FromTheFront(), 32), 0.5, 0.5);
    EXPECT_GT(pixel[0], pixel[1] + 30);
}

TEST(RenderPicture, StopsWhenAsked) {
    const auto scene = std::make_shared<PreparedScene>(SceneOf(Ball(), {}));
    std::atomic<bool> cancel{false};
    const auto picture = RenderPicture(scene, FromTheFront(), {60, 40}, 1000000, {}, &cancel, [&](int) { cancel = true; });
    EXPECT_FALSE(picture.has_value());
}

TEST(RenderPicture, WorksForAnEmptySceneAndTinyPictures) {
    Scene scene;
    EXPECT_EQ(Render(scene, FromTheFront(), 2, {}, {1, 1}).rgba.size(), 4U);
    scene.lighting = Lighting::Photo; // Without a photo
    EXPECT_EQ(Render(scene, FromTheFront(), 1, {}, {2, 3}).rgba.size(), 24U);
}

TEST(RenderPicture, ParallelViewShowsTheChosenHeight) {
    Camera camera = FromTheFront();
    camera.parallel = true;
    camera.parallelHeight = 40.0F;
    const PreparedScene scene(SceneOf(Box(), {}));
    EXPECT_TRUE(PickInPicture(scene, camera, 1.0, 0.5, 0.26).has_value());
    EXPECT_FALSE(PickInPicture(scene, camera, 1.0, 0.5, 0.24).has_value());
}

namespace {

constexpr int kGrainWidth = 64;
constexpr int kGrainHeight = 32;

/// Two gray halves with grain.
std::vector<PixelFacts> GrainyHalves() {
    std::vector<PixelFacts> pixels;
    std::mt19937 random(5);
    std::normal_distribution<float> grain(0.0F, 0.1F);
    for (int y = 0; y < kGrainHeight; ++y) {
        for (int x = 0; x < kGrainWidth; ++x) {
            const bool left = x < kGrainWidth / 2;
            const float light = (left ? 0.4F : 0.8F) + grain(random);
            pixels.push_back({{light, light, light}, 0.01F, {1.0F, 1.0F, 1.0F}, {left ? 1.0F : 0.0F, 0.0F, left ? 0.0F : 1.0F}});
        }
    }
    return pixels;
}

double GrainOf(const std::vector<PixelFacts>& pixels) {
    double error = 0.0;
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        const double off = static_cast<double>(pixels[i].light.x) - (i % kGrainWidth < kGrainWidth / 2 ? 0.4 : 0.8);
        error += off * off;
    }
    return std::sqrt(error / static_cast<double>(pixels.size()));
}

} // namespace

TEST(RenderSmoothing, RemovesGrainButKeepsBorders) {
    auto pixels = GrainyHalves();
    RemoveGrain(pixels, kGrainWidth, kGrainHeight);
    EXPECT_LT(GrainOf(pixels), 0.03);
}

TEST(RenderSmoothing, DenoiserRemovesGrainButKeepsBorders) {
    auto pixels = GrainyHalves();
#ifdef SPARK3D_HAS_DENOISER
    ASSERT_TRUE(Denoise(pixels, kGrainWidth, kGrainHeight));
    EXPECT_LT(GrainOf(pixels), 0.03);
#else
    EXPECT_FALSE(Denoise(pixels, kGrainWidth, kGrainHeight));
    EXPECT_GT(GrainOf(pixels), 0.09); // Left alone
#endif
}

TEST(RenderSmoothing, RemovesSingleBrightDots) {
    std::vector<PixelFacts> pixels(25, PixelFacts{{0.2F, 0.2F, 0.2F}, 0.0F, {}, {}});
    pixels[12].light = {50.0F, 50.0F, 50.0F};
    RemoveDots(pixels, 5, 5, 8);
    EXPECT_LT(pixels[12].light.x, 0.3F);
    EXPECT_FLOAT_EQ(pixels[0].light.x, 0.2F);
}
