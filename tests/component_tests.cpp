#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>

namespace {

namespace fs = std::filesystem;
namespace param = spark3d::document::param;
using spark3d::document::ComponentFileName;
using spark3d::document::ComponentLibrary;
using spark3d::document::DocumentSession;
using spark3d::document::FeatureNode;
using spark3d::document::FeatureType;
using spark3d::kernel::Vec3;

class ComponentTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
        folder = fs::temp_directory_path() / (std::string("spark3d_component_") + test->name());
        fs::remove_all(folder);
        fs::create_directories(folder / "parts");
    }
    void TearDown() override { fs::remove_all(folder); }

    static std::string AddBox(DocumentSession& session, double dx, double dy, double dz, Vec3 origin = {}) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.origin = origin;
        f.parameters = {{param::kDx, dx}, {param::kDy, dy}, {param::kDz, dz}};
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        return result.ok ? result.affectedBodyIds.at(0) : std::string();
    }

    static void Save(const DocumentSession& session, const fs::path& path) {
        const auto saved = spark3d::document::SaveDocument(session.ExportState(), path);
        ASSERT_TRUE(saved.ok) << saved.error;
        // Two saves can fall into one tick of the clock of the file system.
        static int tick = 0;
        fs::last_write_time(path, fs::last_write_time(path) + std::chrono::seconds(++tick));
    }

    /// A 30 x 20 x 10 mm plate.
    [[nodiscard]] fs::path SavePlate(double length = 30.0) const {
        DocumentSession part;
        AddBox(part, length, 20, 10);
        const auto path = folder / "parts" / "plate.spark3d";
        Save(part, path);
        return path;
    }

    FeatureNode Component(const fs::path& path, Vec3 at = {}, Vec3 turned = {}) {
        FeatureNode f;
        f.type = FeatureType::Component;
        f.componentFile = ComponentFileName(path);
        f.component = library.Load(f.componentFile);
        f.plane = spark3d::document::PlaceFromAngles(at, turned);
        return f;
    }

    static void Open(DocumentSession& session, const fs::path& path) {
        const auto state = spark3d::document::LoadDocument(path);
        ASSERT_TRUE(state.ok) << state.error;
        const auto loaded = session.LoadState(state.value);
        ASSERT_TRUE(loaded.ok) << loaded.error;
    }

    fs::path folder;
    ComponentLibrary library;
};

TEST_F(ComponentTest, OnePartIsPlacedManyTimes) {
    const auto plate = SavePlate();
    DocumentSession session;
    const auto a = session.AddFeature(Component(plate));
    const auto b = session.AddFeature(Component(plate, {100, 0, 0}, {0, 0, 90}));
    ASSERT_TRUE(a.ok) << a.error;
    ASSERT_TRUE(b.ok) << b.error;
    const auto features = session.ListFeatures();
    EXPECT_EQ(features[0].component, features[1].component);

    const auto box = session.GetBodyBoundingBox(b.affectedBodyIds.at(0)).value;
    EXPECT_NEAR(box.min.x, 80, 1e-3);
    EXPECT_NEAR(box.max.x, 100, 1e-3);
    EXPECT_NEAR(box.max.y, 30, 1e-3);
    EXPECT_NEAR(box.max.z, 10, 1e-3);
    EXPECT_NEAR(session.GetBodyVolume(b.affectedBodyIds.at(0)).value, 6000, 1e-6);
}

TEST_F(ComponentTest, AnglesDescribeThePlace) {
    for (const Vec3 angles : {Vec3{10, 20, 30}, Vec3{-170, 80, 120}, Vec3{0, 90, 40}, Vec3{0, -90, -35}, Vec3{180, 0, 0}}) {
        const auto place = spark3d::document::PlaceFromAngles({1, 2, 3}, angles);
        const auto back = spark3d::document::PlaceFromAngles({1, 2, 3}, spark3d::document::AnglesOf(place));
        EXPECT_NEAR(place.normal.x, back.normal.x, 1e-9);
        EXPECT_NEAR(place.normal.y, back.normal.y, 1e-9);
        EXPECT_NEAR(place.normal.z, back.normal.z, 1e-9);
        EXPECT_NEAR(place.xDir.x, back.xDir.x, 1e-9);
        EXPECT_NEAR(place.xDir.y, back.xDir.y, 1e-9);
        EXPECT_NEAR(place.xDir.z, back.xDir.z, 1e-9);
    }
}

TEST_F(ComponentTest, AnAssemblyMovesToAnotherFolderWithItsParts) {
    const auto plate = SavePlate();
    DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Component(plate, {5, 0, 0})).ok);
    Save(session, folder / "assembly.spark3d");

    std::ifstream file(folder / "assembly.spark3d");
    const std::string text{std::istreambuf_iterator<char>(file), {}};
    file.close();
    EXPECT_NE(text.find("\"component\": \"parts/plate.spark3d\""), std::string::npos);
    EXPECT_EQ(text.find(ComponentFileName(folder)), std::string::npos) << "the path of the folder is in the file";

    const auto moved = folder / "moved";
    fs::create_directories(moved);
    fs::rename(folder / "parts", moved / "parts");
    fs::rename(folder / "assembly.spark3d", moved / "assembly.spark3d");
    DocumentSession reopened;
    Open(reopened, moved / "assembly.spark3d");
    ASSERT_EQ(reopened.ListBodies().size(), 1u);
    EXPECT_NEAR(reopened.ListBodies()[0].bounds.min.x, 5, 1e-3);
    EXPECT_EQ(reopened.ListFeatures()[0].componentFile, ComponentFileName(moved / "parts" / "plate.spark3d"));
}

TEST_F(ComponentTest, FacesKeepTheirIdsWhenThePartChanges) {
    const auto path = folder / "parts" / "two.spark3d";
    DocumentSession part;
    AddBox(part, 10, 10, 10);
    const auto second = AddBox(part, 10, 10, 10, {50, 0, 0});
    std::string top;
    for (const auto& face : part.ListFaces(second)) {
        if (face.info.normal.z > 0.99) {
            top = face.id;
        }
    }
    Save(part, path);

    DocumentSession session;
    const auto placed = session.AddFeature(Component(path));
    ASSERT_TRUE(placed.ok) << placed.error;
    const auto body = placed.affectedBodyIds.at(0);
    const std::string id = body + "/face/" + top;
    ASSERT_TRUE(session.GetFacePlane(body, id).ok);
    std::set<std::string> ids;
    for (const auto& face : session.ListFaces(body)) {
        ids.insert(face.id);
    }
    EXPECT_EQ(ids.size(), 12u);

    // The first body gains faces, so the top of the second one gets another index.
    ASSERT_TRUE(part.ChamferEdges("body_1", {part.ListEdges("body_1").at(0).id}, 2.0).ok);
    ASSERT_TRUE(part.SetParameter(part.ListFeatures()[1].id, param::kDz, 25.0).ok);
    Save(part, path);
    const auto updated = session.ReloadComponents(library);
    ASSERT_TRUE(updated.ok) << updated.error;
    const auto plane = session.GetFacePlane(body, id);
    ASSERT_TRUE(plane.ok) << plane.error;
    EXPECT_NEAR(plane.value.origin.z, 25.0, 1e-6);
    EXPECT_NEAR(plane.value.normal.z, 1.0, 1e-9);
}

TEST_F(ComponentTest, UpdatingIsOneUndoStepAndNoneWithoutChanges) {
    const auto plate = SavePlate(30);
    DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Component(plate)).ok);
    ASSERT_TRUE(session.AddFeature(Component(plate, {0, 100, 0})).ok);
    const auto before = session.ContentId();
    ASSERT_TRUE(session.ReloadComponents(library).ok);
    EXPECT_EQ(session.ContentId(), before);

    static_cast<void>(SavePlate(60));
    ASSERT_TRUE(session.ReloadComponents(library).ok);
    for (const auto& body : session.ListBodies()) {
        EXPECT_NEAR(body.volume, 12000, 1e-6);
    }
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(session.ListBodies()[0].volume, 6000, 1e-6);
}

TEST_F(ComponentTest, AMissingPartDoesNotKeepTheAssemblyFromOpening) {
    const auto plate = SavePlate();
    DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Component(plate)).ok);
    AddBox(session, 5, 5, 5, {0, 0, 50});
    Save(session, folder / "assembly.spark3d");
    fs::rename(plate, folder / "elsewhere.spark3d");

    DocumentSession reopened;
    Open(reopened, folder / "assembly.spark3d");
    EXPECT_EQ(reopened.ListBodies().size(), 1u);
    EXPECT_NE(reopened.ListFeatures()[0].error.find("plate.spark3d was not found"), std::string::npos)
        << reopened.ListFeatures()[0].error;
    Save(reopened, folder / "assembly.spark3d"); // Keeps the reference

    fs::rename(folder / "elsewhere.spark3d", plate);
    ASSERT_TRUE(reopened.ReloadComponents(library).ok);
    EXPECT_EQ(reopened.ListBodies().size(), 2u);
    EXPECT_TRUE(reopened.ListFeatures()[0].error.empty());
    DocumentSession again;
    Open(again, folder / "assembly.spark3d");
    EXPECT_EQ(again.ListBodies().size(), 2u);
}

TEST_F(ComponentTest, AssembliesGoIntoAssemblies) {
    const auto plate = SavePlate();
    DocumentSession inner;
    ASSERT_TRUE(inner.AddFeature(Component(plate)).ok);
    ASSERT_TRUE(inner.AddFeature(Component(plate, {0, 0, 10})).ok);
    AddBox(inner, 1, 1, 1, {0, 0, 40});
    const auto innerPath = folder / "stack.spark3d";
    Save(inner, innerPath);

    DocumentSession outer;
    const auto placed = outer.AddFeature(Component(innerPath, {200, 0, 0}));
    ASSERT_TRUE(placed.ok) << placed.error;
    EXPECT_NEAR(outer.GetBodyVolume(placed.affectedBodyIds.at(0)).value, 12001, 1e-6);
    const auto part = outer.ListFeatures()[0].component;
    ASSERT_EQ(part->children.size(), 2u);
    EXPECT_NEAR(part->ownVolume, 1.0, 1e-9);
    EXPECT_EQ(part->children[0].part, part->children[1].part);
    EXPECT_NEAR(part->children[1].place.origin.z, 10, 1e-9);
    EXPECT_TRUE(spark3d::document::UsesFile(*part, plate));
    EXPECT_FALSE(spark3d::document::UsesFile(*part, folder / "other.spark3d"));

    // A change deep inside reaches the outer assembly.
    static_cast<void>(SavePlate(60));
    ASSERT_TRUE(outer.ReloadComponents(library).ok);
    EXPECT_NEAR(outer.GetBodyVolume(placed.affectedBodyIds.at(0)).value, 24001, 1e-6);
}

TEST_F(ComponentTest, AFileThatContainsItselfIsRefused) {
    const auto a = folder / "a.spark3d";
    const auto b = folder / "b.spark3d";
    DocumentSession first;
    AddBox(first, 1, 1, 1);
    Save(first, a);
    DocumentSession second;
    ASSERT_TRUE(second.AddFeature(Component(a)).ok);
    AddBox(second, 2, 2, 2);
    Save(second, b);
    ASSERT_TRUE(first.AddFeature(Component(b)).ok);
    Save(first, a); // Now a holds b, and b holds a.

    const auto part = library.Load(ComponentFileName(a));
    ASSERT_FALSE(part->shape.IsNull()) << part->error;
    EXPECT_EQ(library.Load(ComponentFileName(a))->children.size(), 1u);
    ASSERT_EQ(part->children[0].part->children.size(), 0u) << "the inner a must be left out";
}

TEST_F(ComponentTest, StandardPartsNeedNoFile) {
    ComponentLibrary library;
    DocumentSession assembly;
    FeatureNode f;
    f.type = FeatureType::Component;
    f.componentFile = "library:iso-4017?size=M8&length=30";
    f.component = library.Load(f.componentFile);
    ASSERT_FALSE(f.component->shape.IsNull()) << f.component->error;
    EXPECT_EQ(f.component->name, "Hex head screw ISO 4017 M8 x 30");
    EXPECT_GT(f.component->ownVolume, 1500.0);
    EXPECT_EQ(library.Load(f.componentFile), f.component); // Built once
    f.plane.origin = {5, 6, 7};
    ASSERT_TRUE(assembly.AddFeature(f).ok);
    ASSERT_TRUE(spark3d::document::SaveDocument(assembly.ExportState(), folder / "assembly.spark3d").ok);

    // The file names the part, so it opens in any folder.
    fs::create_directories(folder / "elsewhere");
    fs::rename(folder / "assembly.spark3d", folder / "elsewhere" / "assembly.spark3d");
    const auto state = spark3d::document::LoadDocument(folder / "elsewhere" / "assembly.spark3d");
    ASSERT_TRUE(state) << state.error;
    EXPECT_EQ(state.value.features.at(0).componentFile, f.componentFile);
    DocumentSession opened;
    ASSERT_TRUE(opened.LoadState(state.value).ok);
    ASSERT_EQ(opened.ListBodies().size(), 1u);
    EXPECT_NEAR(opened.ListBodies()[0].bounds.min.z, 7.0 - 30.0, 1.0e-3);
    EXPECT_TRUE(opened.ReloadComponents(library).ok);
    EXPECT_EQ(opened.ListBodies().size(), 1u);
}

TEST_F(ComponentTest, AnotherLengthKeepsTheFacesOfAStandardPart) {
    ComponentLibrary library;
    const auto shorter = library.Load("library:iso-4017?size=M8&length=30");
    const auto longer = library.Load("library:iso-4017?size=M10&length=60");
    ASSERT_EQ(shorter->faceIds, longer->faceIds);
    ASSERT_EQ(shorter->edgeIds, longer->edgeIds);
    using spark3d::kernel::KernelAdapter;
    const auto a = KernelAdapter::EnumerateFaces(shorter->shape);
    const auto b = KernelAdapter::EnumerateFaces(longer->shape);
    ASSERT_EQ(a.size(), b.size());
    for (std::size_t i = 0; i < a.size(); ++i) {
        EXPECT_EQ(a[i].surfaceType, b[i].surfaceType) << i;
        EXPECT_NEAR(a[i].normal.z, b[i].normal.z, 0.05) << i;
    }
}

TEST_F(ComponentTest, UnknownStandardPartsSaySo) {
    ComponentLibrary library;
    EXPECT_NE(library.Load("library:iso-4017?size=M7&length=30")->error.find("no size M7"), std::string::npos);
    EXPECT_NE(library.Load("library:nonsense")->error.find("not a part of the library"), std::string::npos);
}

TEST_F(ComponentTest, StandardPartsSitOnHolesShaftsAndFaces) {
    using spark3d::kernel::KernelAdapter;
    const auto box = KernelAdapter::MakeBox(40, 40, 10);
    const auto drill = KernelAdapter::MakeCylinder(4.5, 20, {{10, 12, -5}, {0, 0, 1}});
    const auto plate = KernelAdapter::Boolean(box.value, drill.value, spark3d::kernel::BooleanOp::Cut);
    ASSERT_TRUE(plate);
    int rims = 0;
    for (const auto& edge : KernelAdapter::EnumerateEdges(plate.value)) {
        const auto seat = spark3d::document::SeatOnEdge(plate.value, edge.index);
        if (edge.curveType != spark3d::kernel::EdgeCurveType::Circle) {
            EXPECT_FALSE(seat);
            continue;
        }
        ++rims;
        ASSERT_TRUE(seat);
        EXPECT_NEAR(seat->diameter, 9.0, 1.0e-6);
        EXPECT_NEAR(seat->place.origin.x, 10.0, 1.0e-6);
        EXPECT_NEAR(seat->place.origin.y, 12.0, 1.0e-6);
        EXPECT_NEAR(seat->place.normal.z, seat->place.origin.z > 5.0 ? 1.0 : -1.0, 1.0e-6); // Away from the plate
    }
    EXPECT_EQ(rims, 2);
    for (const auto& face : KernelAdapter::EnumerateFaces(plate.value)) {
        const auto seat = spark3d::document::SeatOnFace(plate.value, face.index);
        ASSERT_TRUE(seat);
        if (face.surfaceType == spark3d::kernel::FaceSurfaceType::Cylinder) {
            EXPECT_NEAR(seat->place.origin.z, 10.0, 1.0e-6); // The upper end
            EXPECT_NEAR(seat->diameter, 9.0, 1.0e-6);
        } else {
            EXPECT_EQ(seat->diameter, 0.0);
            EXPECT_NEAR(seat->place.normal.x, face.normal.x, 1.0e-9);
        }
    }
    EXPECT_FALSE(spark3d::document::SeatOnFace(plate.value, 99));
}

TEST_F(ComponentTest, FeaturesOfTheAssemblyChangeOneCopyOnly) {
    const auto plate = SavePlate();
    DocumentSession session;
    const auto a = session.AddFeature(Component(plate)).affectedBodyIds.at(0);
    const auto b = session.AddFeature(Component(plate, {0, 0, 50})).affectedBodyIds.at(0);
    FeatureNode hole;
    hole.type = FeatureType::Hole;
    hole.targetBodyId = b;
    for (const auto& face : session.ListFaces(b)) {
        if (face.info.normal.z > 0.99) {
            hole.targetFaceId = face.id;
        }
    }
    hole.parameters = {{param::kDiameter, 4.0}, {param::kThroughAll, 1.0}};
    const auto drilled = session.AddFeature(hole);
    ASSERT_TRUE(drilled.ok) << drilled.error;
    EXPECT_NEAR(session.GetBodyVolume(a).value, 6000, 1e-6);
    EXPECT_LT(session.GetBodyVolume(b).value, 5900);
}

} // namespace
