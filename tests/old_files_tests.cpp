// Files that earlier versions of SPARK3D wrote must open and give the same part. The programs of 2026-12-22, 2026-12-25 and
// 2027-01-01 wrote the three files in data/old_files, with the sizes that are expected here. They hold the same model, but
// the one of version 1 has no Shell: that program gave its walls other numbers at each start and could not open such a part
// itself.
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::document;
using spark3d::kernel::FaceSurfaceType;
using spark3d::kernel::Vec3;

struct OldFile {
    std::string name;
    bool hasShell;
    double volume;
    double secondHoleV; // Version 1 counted the place of a hole from the area that earlier holes had left.
};

class OldFilesTest : public ::testing::TestWithParam<OldFile> {
protected:
    void SetUp() override { Open(std::filesystem::path(SPARK3D_OLD_FILES) / GetParam().name); }

    void Open(const std::filesystem::path& path) {
        const auto read = LoadDocument(path);
        ASSERT_TRUE(read) << read.error;
        const auto loaded = session.LoadState(read.value);
        ASSERT_TRUE(loaded.ok) << loaded.error;
    }

    /// The places of the holes, which are 5 mm and 4 mm wide.
    [[nodiscard]] std::vector<Vec3> Holes() const {
        std::vector<Vec3> out;
        for (const auto& face : session.ListFaces("body_1")) {
            const auto& box = face.info.bounds;
            const bool isOnTop = std::abs(box.SizeX() - 5.0) < 0.001 && std::abs(box.SizeY() - 5.0) < 0.001;
            const bool isInSide = std::abs(box.SizeY() - 4.0) < 0.001 && std::abs(box.SizeZ() - 4.0) < 0.001;
            if (face.info.surfaceType == FaceSurfaceType::Cylinder && (isOnTop || isInSide)) {
                out.push_back(face.info.centroid);
            }
        }
        std::ranges::sort(out, {}, [](const Vec3& at) { return std::pair(at.x, at.y); });
        return out;
    }

    /// In a plate of this height. The holes from the top go through, the one in the side is 5 mm deep.
    void ExpectHoles(double height) const {
        const bool hasShell = GetParam().hasShell;
        const double top = hasShell ? height + 1.0 : height / 2.0;
        const auto holes = Holes();
        ASSERT_EQ(holes.size(), 3U);
        const std::vector<Vec3> expected{{45.0, 15.0, top}, {45.0, GetParam().secondHoleV, top}, {hasShell ? 81.0 : 77.5, 25.0, height / 2.0}};
        for (std::size_t i = 0; i < expected.size(); ++i) {
            const auto nearest = std::ranges::min(holes, {}, [&](const Vec3& at) { return std::hypot(at.x - expected[i].x, at.y - expected[i].y, at.z - expected[i].z); });
            EXPECT_NEAR(nearest.x, expected[i].x, i == 1 ? 0.03 : 1.0e-6) << i;
            EXPECT_NEAR(nearest.y, expected[i].y, 1.0e-6) << i;
            EXPECT_NEAR(nearest.z, expected[i].z, 1.0e-6) << i;
        }
    }

    void ExpectThePart() const {
        const auto bodies = session.ListBodies();
        ASSERT_EQ(bodies.size(), 2U);
        EXPECT_EQ(bodies[0].name, "Plate");
        EXPECT_EQ(bodies[1].name, "Pin");
        EXPECT_NEAR(session.GetBodyVolume("body_1").value, GetParam().volume, 1.0e-3);
        EXPECT_NEAR(session.GetBodyVolume("body_2").value, 4618.141200777, 1.0e-6);
        EXPECT_EQ(session.ListFaces("body_1").size(), GetParam().hasShell ? 30U : 14U);
        ExpectHoles(20.0);
    }

    DocumentSession session;
};

TEST_P(OldFilesTest, OpensWithTheSamePart) {
    ExpectThePart();
    std::vector<std::string> names;
    for (const auto& feature : session.ListFeatures()) {
        EXPECT_FALSE(feature.suppressed) << feature.name;
        names.push_back(feature.name);
    }
    std::vector<std::string> expected{"Outline", "Plate", "Corners", "Shell", "Hole", "Second hole", "Side hole", "Pin"};
    if (!GetParam().hasShell) {
        std::erase(expected, "Shell");
    }
    EXPECT_EQ(names, expected);
}

TEST_P(OldFilesTest, CanStillBeEdited) {
    const auto higher = session.SetGlobalParameter("Height", "30");
    ASSERT_TRUE(higher.ok) << higher.error;
    EXPECT_NEAR(session.GetBodyBoundingBox("body_1").value.max.z, GetParam().hasShell ? 32.0 : 30.0, 1.0e-5);
    ExpectHoles(30.0);
    const auto back = session.SetGlobalParameter("Height", "20");
    ASSERT_TRUE(back.ok) << back.error;
    ExpectThePart();
}

TEST_P(OldFilesTest, KeepsThePartWhenItIsSavedAgain) {
    const auto path = std::filesystem::temp_directory_path() / ("spark3d_saved_again_" + GetParam().name + ".SPARK");
    const auto saved = SaveDocument(session.ExportState(), path);
    ASSERT_TRUE(saved) << saved.error;
    Open(path);
    std::filesystem::remove(path);
    ExpectThePart();
}

/// The program of 2027-01-01 numbered the faces of a joined bar by their order, and lost the hole in its end when the plate
/// got thicker. It wrote this file, which does not say what the faces come from.
TEST(OldFileTest, AHoleStaysInTheEndOfAJoinedBar) {
    const auto read = LoadDocument(std::filesystem::path(SPARK3D_OLD_FILES) / "version_3_joined_bar.SPARK");
    ASSERT_TRUE(read) << read.error;
    DocumentSession session;
    ASSERT_TRUE(session.LoadState(read.value).ok);
    const auto expectTheHole = [&](const std::string& when) {
        const auto faces = session.ListFaces("body_1");
        const auto hole = std::ranges::find_if(faces, [](const auto& face) {
            return face.info.surfaceType == FaceSurfaceType::Cylinder && std::abs(face.info.bounds.SizeX() - 3.0) < 0.001;
        });
        ASSERT_NE(hole, faces.end()) << when;
        EXPECT_NEAR(hole->info.centroid.y, -8.0, 1.0e-6) << when;
    };
    expectTheHole("as opened");
    for (const double height : {12.0, 8.0, 3.0, 5.0}) {
        const auto done = session.SetParameter("feat_2", param::kDistance, height);
        ASSERT_TRUE(done.ok) << done.error;
        expectTheHole("height " + std::to_string(height));
    }
    EXPECT_NEAR(session.GetBodyVolume("body_1").value, 19959.8921, 1.0e-3);
}

INSTANTIATE_TEST_SUITE_P(Versions, OldFilesTest,
                         ::testing::Values(OldFile{"version_1.spark3d", false, 78533.7166941154, 45.0497155110964},
                                           OldFile{"version_2.spark3d", true, 18875.0220558294, 45.0},
                                           OldFile{"version_3.SPARK", true, 18875.0220558294, 45.0}),
                         [](const auto& info) { return "Version" + std::to_string(info.index + 1); });

} // namespace
