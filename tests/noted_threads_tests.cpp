#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/noted_threads.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace {

using namespace spark3d::document;
using spark3d::kernel::FaceSurfaceType;
using spark3d::kernel::Vec3;

class NotedThreadsTest : public ::testing::Test {
protected:
    std::string Add(const FeatureNode& f) {
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        return result.affectedBodyIds.empty() ? std::string() : result.affectedBodyIds.back();
    }

    std::string Box(double dx, double dy, double dz, Vec3 origin = {}) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.origin = origin;
        f.parameters = {{"dx", dx}, {"dy", dy}, {"dz", dz}};
        return Add(f);
    }

    [[nodiscard]] std::string Top(const std::string& body) const {
        std::string id;
        double highest = -1.0e9;
        for (const auto& face : session.ListFaces(body)) {
            if (face.info.surfaceType == FaceSurfaceType::Plane && face.info.normal.z > 0.999 && face.info.centroid.z > highest) {
                highest = face.info.centroid.z;
                id = face.id;
            }
        }
        return id;
    }

    /// A tapped hole of M8 x 1.25 from above
    FeatureNode Tapped(const std::string& body, std::map<std::string, double> more) const {
        FeatureNode f;
        f.type = FeatureType::Hole;
        f.targetBodyId = body;
        f.targetFaceId = Top(body);
        f.parameters = {{"diameter", 8.0}, {"tapped", 1.0}, {"pitch", 1.25}, {"threadClass", 0.0}};
        for (const auto& [name, value] : more) {
            f.parameters[name] = value;
        }
        return f;
    }

    [[nodiscard]] std::vector<NotedThread> On(const std::string& body) const {
        const auto all = NotedThreads(session);
        const auto found = all.find(body);
        return found == all.end() ? std::vector<NotedThread>{} : found->second;
    }

    /// The height at which a thread starts.
    [[nodiscard]] double StartOf(const std::string& body, const NotedThread& thread) const {
        const auto wall = spark3d::kernel::DescribeCylinderFace(session.GetBodyShape(body).value, thread.face);
        EXPECT_TRUE(wall.ok) << wall.error;
        return wall.value.axis.origin.z + (thread.fromFarEnd ? wall.value.length * wall.value.axis.direction.z : 0.0);
    }

    DocumentSession session;
};

TEST_F(NotedThreadsTest, TappedHoleStartsAtItsMouth) {
    const auto block = Box(40, 40, 20);
    Add(Tapped(block, {{"depth", 15.0}, {"threadDepth", 12.0}}));
    const auto threads = On(block);
    ASSERT_EQ(threads.size(), 1U);
    EXPECT_NEAR(threads[0].pitch, 1.25, 1.0e-9);
    EXPECT_NEAR(threads[0].length, 12.0, 1.0e-9);
    EXPECT_NEAR(StartOf(block, threads[0]), 20.0, 1.0e-6);
    EXPECT_EQ(threads[0].tolerance, "6H");
    EXPECT_FALSE(threads[0].unified);
    EXPECT_FALSE(threads[0].isCut);
}

TEST_F(NotedThreadsTest, ThroughHoleStartsWhereItWasDrilled) {
    const auto block = Box(40, 40, 20);
    Add(Tapped(block, {{"throughAll", 1.0}, {"threadDepth", 12.0}}));
    const auto threads = On(block);
    ASSERT_EQ(threads.size(), 1U);
    EXPECT_NEAR(threads[0].length, 12.0, 1.0e-9);
    EXPECT_NEAR(StartOf(block, threads[0]), 20.0, 1.0e-6);
}

TEST_F(NotedThreadsTest, CounterboreCountsForTheNoteOnly) {
    const auto block = Box(40, 40, 20);
    Add(Tapped(block, {{"kind", 1.0}, {"depth", 18.0}, {"threadDepth", 12.0}, {"headDiameter", 14.0}, {"headDepth", 4.0}}));
    const auto threads = On(block);
    ASSERT_EQ(threads.size(), 1U);
    EXPECT_NEAR(threads[0].length, 8.0, 1.0e-6);
    EXPECT_NEAR(threads[0].depth, 12.0, 1.0e-9);
    EXPECT_NEAR(StartOf(block, threads[0]), 16.0, 1.0e-6);
}

TEST_F(NotedThreadsTest, InchThreadsAndPlainHoles) {
    const auto block = Box(40, 40, 20);
    Add(Tapped(block, {{"diameter", 25.4 / 4.0}, {"pitch", 25.4 / 20.0}, {"depth", 15.0}, {"threadClass", 0.0}}));
    auto threads = On(block);
    ASSERT_EQ(threads.size(), 1U);
    EXPECT_TRUE(threads[0].unified);
    EXPECT_EQ(threads[0].tolerance, "2B");
    EXPECT_EQ(threads[0].length, 0.0) << "All of the hole";

    const auto other = Box(40, 40, 20, {100, 0, 0});
    Add(Tapped(other, {{"tapped", 0.0}, {"depth", 15.0}}));
    EXPECT_TRUE(On(other).empty());
}

TEST_F(NotedThreadsTest, CopiesInAPatternHaveThemToo) {
    const auto block = Box(100, 40, 20);
    auto hole = Tapped(block, {{"depth", 15.0}, {"threadDepth", 12.0}});
    hole.id = "tap";
    Add(hole);
    FeatureNode pattern;
    pattern.type = FeatureType::PatternRectangular;
    pattern.targetBodyId = block;
    pattern.referenceFeatureIds = {"tap"};
    pattern.parameters = {{"countX", 3.0}, {"spacingX", 20.0}};
    Add(pattern);
    const auto threads = On(block);
    ASSERT_EQ(threads.size(), 3U);
    for (const auto& thread : threads) {
        EXPECT_NEAR(StartOf(block, thread), 20.0, 1.0e-6);
        EXPECT_NEAR(thread.length, 12.0, 1.0e-9);
    }
}

TEST_F(NotedThreadsTest, PlacedPartsAndStandardScrewsKeepTheirs) {
    const auto file = std::filesystem::temp_directory_path() / "spark3d_noted_threads.spark3d";
    Box(10, 10, 10, {-50, 0, 0}); // So that the faces of the block do not come first
    const auto block = Box(40, 40, 20);
    Add(Tapped(block, {{"depth", 15.0}, {"threadDepth", 12.0}}));
    ASSERT_TRUE(SaveDocument(session.ExportState(), file).ok);

    ComponentLibrary library;
    DocumentSession assembly;
    const auto place = [&](const std::string& name, Vec3 at, Vec3 turned) {
        FeatureNode f;
        f.type = FeatureType::Component;
        f.componentFile = name;
        f.component = library.Load(name);
        f.plane = PlaceFromAngles(at, turned);
        const auto result = assembly.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        return result.ok ? result.affectedBodyIds.at(0) : std::string();
    };
    const auto placed = place(ComponentFileName(file), {0, 0, 100}, {180, 0, 0});
    const auto full = place("library:iso-4017?size=M8&length=30", {}, {});
    const auto partly = place("library:iso-4014?size=M8&length=80", {}, {90, 0, 0});
    const auto nut = place("library:iso-4032?size=M8", {}, {});
    const auto threads = NotedThreads(assembly);
    const auto wallOf = [&](const std::string& body) { return spark3d::kernel::DescribeCylinderFace(assembly.GetBodyShape(body).value, threads.at(body).at(0).face); };

    ASSERT_TRUE(threads.contains(placed));
    ASSERT_EQ(threads.at(placed).size(), 1U);
    EXPECT_NEAR(wallOf(placed).value.radius, 3.375, 1.0e-6);
    EXPECT_NEAR(threads.at(placed)[0].length, 12.0, 1.0e-9);
    ASSERT_TRUE(threads.contains(full));
    EXPECT_NEAR(wallOf(full).value.radius, 4.0, 1.0e-6);
    EXPECT_EQ(threads.at(full)[0].length, 0.0);
    ASSERT_TRUE(threads.contains(partly));
    EXPECT_NEAR(threads.at(partly)[0].length, 22.0 - 0.6 * 1.25, 1.0e-6) << "ISO 888: twice the diameter and 6";
    EXPECT_FALSE(threads.contains(nut)) << "Its hole has the size of the screw";
    std::filesystem::remove(file);
}

TEST_F(NotedThreadsTest, BoltedJointHasItsThreads) {
    const auto lower = Box(60, 40, 30);
    const auto upper = Box(60, 40, 12, {0, 0, 30});
    FeatureNode f;
    f.type = FeatureType::BoltedJoint;
    f.targetBodyId = upper;
    f.targetFaceId = Top(upper);
    f.toolBodyIds = {lower};
    f.parameters = {{param::kDiameter, 8.0}, {param::kEnd, static_cast<double>(BoltEnd::ThreadedHole)}};
    const auto result = session.AddFeature(f);
    ASSERT_TRUE(result.ok) << result.error;
    const auto bolt = session.ListFeatures().back().outputBodyId;
    const auto inBlock = On(lower);
    ASSERT_EQ(inBlock.size(), 1U);
    EXPECT_NEAR(StartOf(lower, inBlock[0]), 30.0, 1.0e-6);
    EXPECT_TRUE(On(upper).empty());
    const auto onBolt = On(bolt);
    ASSERT_EQ(onBolt.size(), 1U);
    const auto wall = spark3d::kernel::DescribeCylinderFace(session.GetBodyShape(bolt).value, onBolt[0].face);
    const double other = wall.value.axis.origin.z + (onBolt[0].fromFarEnd ? 0.0 : wall.value.length * wall.value.axis.direction.z);
    EXPECT_LT(StartOf(bolt, onBolt[0]), other) << "It begins at the tip";
}

} // namespace
