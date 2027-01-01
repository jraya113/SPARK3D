#include "sketch_model_fixture.hpp"
#include "spark3d/kernel/face_order.hpp"
#include "spark3d/kernel/faces_behind.hpp"
#include "spark3d/kernel/surface_features.hpp"
#include "spark3d/package/manifest.hpp"
#include "spark3d/package/package.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>

// The walls that a Shell makes have to keep their names when the part changes its size, or a hole jumps to another wall.

namespace {

using namespace spark3d;
using namespace spark3d::tests;
using nlohmann::json;

class WallNamesTest : public SketchModelTest {
protected:
    /// Which of the faces on top are open. The boss divides them.
    enum class Open { AllOnTop,
                      LargestOnTop };

    /// A box with a round boss on its right side, hollow and open on top, as a user would draw it.
    void MakePart(Open open = Open::AllOnTop) {
        sketch_ = Sketch(Outline(80, 60));
        FeatureNode box = From(FeatureType::ExtrudeSketch, sketch_);
        box.parameters = {{param::kDistance, 40}};
        box_ = Add(box);
        body_ = BodyOf(box_);
        FeatureNode boss = From(FeatureType::ExtrudeSketch, Sketch(Drawing().Circle({40, 0}, 14)), body_);
        boss.parameters = {{param::kDistance, 40}};
        Add(boss);
        FeatureNode shell = From(FeatureType::Shell, {}, body_);
        for (const auto& face : session.ListFaces(body_)) {
            if (face.info.normal.z > 0.9) {
                shell.targetFaceIds.push_back(face.id);
            }
        }
        if (open == Open::LargestOnTop) {
            shell.targetFaceIds = {FaceWhere(body_, [](const auto& f) { return f.normal.z > 0.9 && f.area > 3000; })};
        }
        shell.parameters = {{param::kThickness, -3}};
        shell_ = Add(shell);
    }

    /// A hole through the wall whose inside looks this way.
    std::string HoleInWall(Vec3 normal) {
        FeatureNode hole = From(FeatureType::Hole, {}, body_);
        hole.targetFaceId = InnerWall(normal);
        hole.parameters = {{param::kDiameter, 6}, {param::kThroughAll, 0}, {param::kDepth, 3}};
        return Add(hole);
    }

    std::string InnerWall(Vec3 normal) {
        return FaceWhere(body_, [&](const kernel::FaceInfo& f) {
            const double along = f.normal.x * normal.x + f.normal.y * normal.y + f.normal.z * normal.z;
            const double at = f.centroid.x * normal.x + f.centroid.y * normal.y + (f.centroid.z - 20) * normal.z;
            return f.surfaceType == kernel::FaceSurfaceType::Plane && along > 0.99 && at < 0;
        });
    }

    /// The middle of the hole with a diameter of 6 mm.
    static Vec3 HoleIn(const DocumentSession& document, const std::string& body) {
        for (const auto& face : document.ListFaces(body)) {
            if (face.info.surfaceType == kernel::FaceSurfaceType::Cylinder && std::abs(face.info.area - 18 * kPi) < 0.5) {
                return face.info.centroid;
            }
        }
        ADD_FAILURE() << "no hole";
        return {};
    }

    static void Resize(DocumentSession& document, const std::string& sketch, double length, double width) {
        FeatureNode f = *document.GetFeature(sketch);
        f.sketch = std::make_shared<const SketchData>(Outline(length, width).Data());
        const auto done = document.UpdateFeature(f);
        EXPECT_TRUE(done.ok) << done.error;
    }

    static Drawing Outline(double length, double width) {
        return Drawing().Rect({-length / 2, -width / 2}, {length / 2, width / 2});
    }

    std::string sketch_;
    std::string box_;
    std::string body_;
    std::string shell_;
};

/// The part as a file from before the names were kept: it has none, and two walls are called by each other's number.
void MakeOlder(const std::filesystem::path& path, const std::string& wall, const std::string& other) {
    std::ifstream in(path, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)), {});
    in.close();
    const auto reader = package::Reader::Open(bytes);
    ASSERT_TRUE(reader);
    const auto swapped = [&](std::string text) {
        const auto replace = [&](const std::string& from, const std::string& to) {
            for (auto at = text.find('"' + from + '"'); at != std::string::npos; at = text.find('"' + from + '"', at + 1)) {
                text.replace(at + 1, from.size(), to);
            }
        };
        replace(wall, "?");
        replace(other, wall);
        replace("?", other);
        return json::parse(text);
    };
    json document = swapped(*reader->Read(package::kDocumentEntry));
    for (auto& feature : document.at("features")) {
        EXPECT_TRUE(feature.contains("madeFaces") || feature.at("type") != "Shell");
        feature.erase("madeFaces");
        feature.erase("madeEdges");
        feature.erase("steadyFaces");
    }
    json shapes = swapped(*reader->Read(package::kShapesEntry));
    std::uint64_t hash = 0xcbf29ce484222325U; // As HistoryOf does
    for (const char c : document.at("features").dump()) {
        hash = (hash ^ static_cast<unsigned char>(c)) * 0x100000001b3U;
    }
    std::array<char, 17> history{};
    std::snprintf(history.data(), history.size(), "%016llx", static_cast<unsigned long long>(hash));
    shapes["history"] = history.data();
    std::vector<package::Entry> entries;
    for (const auto& name : reader->Names()) {
        if (name != package::kManifestEntry) {
            const bool isDocument = name == package::kDocumentEntry;
            entries.push_back({name, isDocument                      ? document.dump()
                                     : name == package::kShapesEntry ? shapes.dump()
                                                                     : *reader->Read(name)});
        }
    }
    const auto packed = package::Write(entries);
    ASSERT_TRUE(packed);
    std::ofstream(path, std::ios::binary) << *packed;
}

TEST_F(WallNamesTest, AHoleStaysInItsWallWhenThePartChangesItsSize) {
    MakePart();
    HoleInWall({0, 1, 0});
    EXPECT_NEAR(HoleIn(session, body_).y, -28.5, 1e-6);
    for (const double length : {84.0, 88.0, 100.0, 72.0, 64.0, 80.0}) {
        for (const double width : {60.0, 70.0, 50.0}) {
            Resize(session, sketch_, length, width);
            EXPECT_NEAR(HoleIn(session, body_).y, 1.5 - width / 2, 1e-6) << length << " x " << width;
        }
    }
}

TEST_F(WallNamesTest, AHoleStaysInItsWallWhenTheSidesGetAnotherHeight) {
    for (const Vec3 wall : {Vec3{0, 1, 0}, Vec3{1, 0, 0}, Vec3{0, -1, 0}}) {
        session = DocumentSession();
        MakePart(Open::LargestOnTop); // The others are only there when both have the same height.
        HoleInWall(wall);
        const Vec3 before = HoleIn(session, body_);
        for (const double height : {50.0, 40.0, 30.0, 40.0}) {
            const auto done = session.SetParameter(box_, param::kDistance, height);
            ASSERT_TRUE(done.ok) << done.error;
            const Vec3 after = HoleIn(session, body_);
            EXPECT_NEAR(after.x * wall.x + after.y * wall.y, before.x * wall.x + before.y * wall.y, 1e-6) << height;
            EXPECT_GT(after.z, 5) << "the hole is in the floor, height " << height;
        }
    }
}

TEST_F(WallNamesTest, ARoundedEdgeInsideStaysTheSame) {
    MakePart();
    FeatureNode round;
    round.type = FeatureType::Fillet;
    round.targetBodyId = body_;
    for (const auto& edge : session.ListEdges(body_)) {
        const auto& at = edge.info.midpoint;
        if (std::abs(at.x + 37) < 1e-6 && std::abs(at.y + 27) < 1e-6) {
            round.targetEdgeIds.push_back(edge.id);
        }
    }
    ASSERT_EQ(round.targetEdgeIds.size(), 1U);
    round.parameters = {{param::kRadius, 2}};
    Add(round);
    const auto corner = [&] {
        for (const auto& face : session.ListFaces(body_)) {
            if (face.info.surfaceType == kernel::FaceSurfaceType::Cylinder && face.info.bounds.SizeX() < 2.1) {
                return face.info.centroid;
            }
        }
        return Vec3{};
    };
    EXPECT_LT(corner().x, -35);
    EXPECT_LT(corner().y, -25);
    for (const double length : {84.0, 100.0, 72.0}) {
        Resize(session, sketch_, length, 60);
        EXPECT_LT(corner().x, 5 - length / 2) << length;
        EXPECT_LT(corner().y, -25) << length;
    }
}

TEST_F(WallNamesTest, WallsToBothSidesAreToldApart) {
    MakePart();
    ASSERT_TRUE(session.SetParameter(shell_, param::kThickness2, 2).ok);
    const std::string inside = InnerWall({0, 1, 0});
    const std::string outside = FaceWhere(body_, [](const auto& f) { return f.normal.y < -0.99 && f.centroid.y < -31; });
    for (const double length : {84.0, 100.0, 72.0}) {
        Resize(session, sketch_, length, 60);
        EXPECT_EQ(InnerWall({0, 1, 0}), inside) << length;
        EXPECT_EQ(FaceWhere(body_, [](const auto& f) { return f.normal.y < -0.99 && f.centroid.y < -31; }), outside) << length;
    }
}

TEST_F(WallNamesTest, AHoleStaysOnTopBesideTheRoundedEdgesOfWallsOutside) {
    box_ = Add([&] {
        FeatureNode box = From(FeatureType::ExtrudeSketch, Sketch(Outline(80, 50)));
        box.parameters = {{param::kDistance, 20}};
        return box;
    }());
    body_ = BodyOf(box_);
    FeatureNode round = From(FeatureType::Fillet, {}, body_);
    for (const auto& edge : session.ListEdges(body_)) {
        if (std::abs(edge.info.midpoint.z - 10) < 1e-6) {
            round.targetEdgeIds.push_back(edge.id);
        }
    }
    round.parameters = {{param::kRadius, 6}};
    Add(round);
    FeatureNode shell = From(FeatureType::Shell, {}, body_);
    shell.targetFaceIds = {FaceWhere(body_, [](const auto& f) { return f.normal.z < -0.9; })};
    shell.parameters = {{param::kThickness, 2}};
    shell_ = Add(shell);
    FeatureNode hole = From(FeatureType::Hole, {}, body_);
    hole.targetFaceId = FaceWhere(body_, [](const auto& f) { return f.normal.z > 0.99 && f.centroid.z > 21; });
    hole.parameters = {{param::kDiameter, 9}, {param::kThroughAll, 1}}; // 2 mm deep, so its area is what HoleIn looks for
    Add(hole);
    // Each rounded strip lies over the edge of two faces.
    const auto faces = session.ListFaces(body_);
    const auto feature = session.GetFeature(shell_);
    for (const auto& name : feature->madeNames) {
        const auto face = std::ranges::find(faces, name.id, [](const auto& f) { return f.id; });
        if (face != faces.end() && face->info.surfaceType != kernel::FaceSurfaceType::Plane && face->info.centroid.z > 20.5) {
            EXPECT_EQ(name.from.size(), 2U) << name.id;
        }
    }
    for (const double height : {30.0, 15.0, 20.0}) {
        const auto done = session.SetParameter(box_, param::kDistance, height);
        ASSERT_TRUE(done.ok) << done.error;
        EXPECT_NEAR(HoleIn(session, body_).z, height + 1, 1e-6);
    }
}

TEST_F(WallNamesTest, TheNamesStayWithTheFeatureWhenItChangesAndIsUndone) {
    MakePart();
    HoleInWall({0, 1, 0});
    const auto names = session.GetFeature(shell_)->madeNames;
    EXPECT_FALSE(names.empty());
    FeatureNode changed = *session.GetFeature(shell_);
    changed.madeNames.clear(); // A panel does not know them.
    changed.parameters[param::kThickness] = -4;
    ASSERT_TRUE(session.UpdateFeature(changed).ok);
    EXPECT_EQ(session.GetFeature(shell_)->madeNames, names);
    Resize(session, sketch_, 84, 60);
    ASSERT_TRUE(session.Undo().ok);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(session.GetFeature(shell_)->madeNames, names);
    EXPECT_NEAR(HoleIn(session, body_).y, -28.5, 1e-6);
}

TEST_F(WallNamesTest, FilesKeepTheNamesAndOlderOnesGetThem) {
    const auto path = std::filesystem::temp_directory_path() / "spark3d_wall_names_test.spark";
    MakePart(Open::LargestOnTop);
    HoleInWall({0, 1, 0});
    ASSERT_TRUE(SaveDocument(session.ExportState(), path));
    for (const bool isOlder : {false, true}) {
        if (isOlder) {
            MakeOlder(path, session.GetFeature(session.ListFeatures().back().id)->targetFaceId, InnerWall({1, 0, 0}));
        }
        const auto state = LoadDocument(path);
        ASSERT_TRUE(state) << state.error;
        DocumentSession opened;
        ASSERT_TRUE(opened.LoadState(state.value).ok);
        EXPECT_NEAR(HoleIn(opened, body_).y, -28.5, 1e-6);
        Resize(opened, sketch_, 84, 60);
        EXPECT_NEAR(HoleIn(opened, body_).y, -28.5, 1e-6) << (isOlder ? "older file" : "new file");
        const auto taller = opened.SetParameter(box_, param::kDistance, 50);
        ASSERT_TRUE(taller.ok) << taller.error;
        EXPECT_NEAR(HoleIn(opened, body_).y, -28.5, 1e-6) << (isOlder ? "older file" : "new file");
    }
    std::filesystem::remove(path);
}

/// The text of the document as an older version wrote it, without finished bodies.
json OlderText(const DocumentSession& session) {
    json document = json::parse(SerializeDocument(session.ExportState()).value);
    for (auto& feature : document.at("features")) {
        for (const char* name : {"madeFaces", "madeEdges", "steadyFaces"}) {
            feature.erase(name);
        }
    }
    return document;
}

TEST_F(WallNamesTest, AFileWithoutBodiesKeepsTheOrderOfOlderVersions) {
    body_ = Box(100, 60, 40);
    FeatureNode shell = From(FeatureType::Shell, {}, body_);
    shell.targetFaceIds = {FaceWhere(body_, [](const auto& f) { return f.normal.z > 0.9; })};
    shell.parameters = {{param::kThickness, -3}};
    shell_ = Add(shell);
    HoleInWall({0, -1, 0});
    json document = OlderText(session);
    // Older versions gave the inside of the wall at the back the number 2.
    document.at("features").back().at("targetFace") = body_ + "/face/" + shell_ + "/2";
    const auto state = ParseDocument(document.dump());
    ASSERT_TRUE(state) << state.error;
    DocumentSession opened;
    ASSERT_TRUE(opened.LoadState(state.value).ok);
    const auto wall = [&](const DocumentSession& of) { return HoleIn(of, body_).y; };
    EXPECT_NEAR(wall(opened), wall(session), 1e-6);
    // From now on it keeps the names.
    for (const double length : {120.0, 50.0, 100.0}) {
        const auto resized = opened.SetParameter(opened.ListFeatures().front().id, param::kDx, length);
        ASSERT_TRUE(resized.ok) << resized.error;
        EXPECT_NEAR(wall(opened), wall(session), 1e-6) << length;
    }
    const auto again = ParseDocument(SerializeDocument(opened.ExportState()).value);
    ASSERT_TRUE(again) << again.error;
    EXPECT_TRUE(again.value.features.at(1).inLibraryOrder);
    EXPECT_TRUE(std::ranges::is_permutation(again.value.features.at(1).madeNames, opened.GetFeature(shell_)->madeNames));
    EXPECT_TRUE(opened.GetFeature(shell_)->inLibraryOrder);
    EXPECT_FALSE(opened.GetFeature(shell_)->madeNames.empty());
    EXPECT_FALSE(session.GetFeature(shell_)->inLibraryOrder);
}

TEST_F(WallNamesTest, OlderThickFacesKeepTheirNames) {
    const auto pin = Box(40, 30, 20);
    FeatureNode thick = From(FeatureType::ThickenFace, {}, pin);
    thick.targetFaceIds = {FaceWhere(pin, [](const auto& f) { return f.normal.z > 0.9; }),
                           FaceWhere(pin, [](const auto& f) { return f.normal.x < -0.9; })};
    thick.parameters = {{param::kThickness, 2}};
    const auto made = Add(thick);
    const auto places = [&](const DocumentSession& of) {
        std::vector<std::pair<std::string, Vec3>> out;
        for (const auto& face : of.ListFaces(of.GetFeature(made)->outputBodyId)) {
            out.emplace_back(face.id, face.info.centroid);
        }
        return out;
    };
    const auto state = ParseDocument(OlderText(session).dump());
    ASSERT_TRUE(state) << state.error;
    DocumentSession opened;
    ASSERT_TRUE(opened.LoadState(state.value).ok);
    ASSERT_TRUE(opened.GetFeature(made)->inLibraryOrder);
    const auto body = session.GetBodyShape(pin);
    ASSERT_TRUE(body);
    std::vector<int> faces;
    const auto known = session.ListFaces(pin);
    for (const auto& id : thick.targetFaceIds) {
        faces.push_back(std::ranges::find(known, id, &FaceRef::id)->currentIndex);
    }
    const auto check = [&](const DocumentSession& of, bool isOlder) {
        const kernel::LibraryFaceOrder order(isOlder);
        const auto expected = kernel::ThickenFaces(body.value, faces, 2, false);
        ASSERT_TRUE(expected) << expected.error;
        const auto listed = kernel::KernelAdapter::EnumerateFaces(expected.value);
        const auto found = places(of);
        ASSERT_EQ(found.size(), listed.size());
        for (std::size_t i = 0; i < listed.size(); ++i) {
            EXPECT_NEAR(found[i].second.x, listed[i].centroid.x, 1e-6) << i;
            EXPECT_NEAR(found[i].second.y, listed[i].centroid.y, 1e-6) << i;
            EXPECT_NEAR(found[i].second.z, listed[i].centroid.z, 1e-6) << i;
        }
    };
    check(opened, true);
    check(session, false);
    // A panel does not know the mark.
    FeatureNode changed = *opened.GetFeature(made);
    changed.inLibraryOrder = false;
    changed.parameters[param::kThickness] = 2.5;
    ASSERT_TRUE(opened.UpdateFeature(changed).ok);
    EXPECT_TRUE(opened.GetFeature(made)->inLibraryOrder);
}

} // namespace
