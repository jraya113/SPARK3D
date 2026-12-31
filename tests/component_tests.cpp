#include "spark3d/assembly/contact.hpp"
#include "spark3d/document/project_properties.hpp"
#include "spark3d/document/bill_of_materials.hpp"
#include "spark3d/document/bom_settings.hpp"
#include "spark3d/document/representations.hpp"
#include "spark3d/document/simplify.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/component_copy.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/document/related_parts.hpp"
#include "spark3d/document/route_lines.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/package/linked_file.hpp"
#include "spark3d/package/package.hpp"

#include <cmath>
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace param = spark3d::document::param;
using spark3d::document::ComponentFileName;
using spark3d::document::ComponentLibrary;
using spark3d::document::DocumentSession;
using spark3d::document::FeatureNode;
using spark3d::document::FeatureType;
using spark3d::kernel::Vec3;

// The parts that a list names end with the list, so a list that nobody keeps must not compile.
template <typename Features>
concept FindsComponents = requires(Features&& features) { spark3d::document::ComponentOfBody(std::forward<Features>(features), "body"); };
static_assert(FindsComponents<const std::vector<FeatureNode>&>);
static_assert(!FindsComponents<std::vector<FeatureNode>>);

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

    const std::string text = spark3d::document::ReadDocumentText(folder / "assembly.spark3d").value;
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

TEST_F(ComponentTest, PatternsRepeatAPlacedPartAsBodiesOfTheirOwn) {
    const auto plate = SavePlate(); // 30 x 20 x 10
    DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Component(plate, {10, 0, 0})).ok);
    FeatureNode row;
    row.type = FeatureType::PatternRectangular;
    row.targetBodyId = session.ListBodies()[0].id;
    row.parameters = {{param::kCountX, 3}, {param::kCountY, 1}, {param::kSpacingX, 50}};
    const auto added = session.AddFeature(row);
    ASSERT_TRUE(added.ok) << added.error;
    EXPECT_EQ(added.affectedBodyIds.size(), 2u);

    FeatureNode mirror;
    mirror.type = FeatureType::Mirror;
    mirror.targetBodyId = added.affectedBodyIds.at(1); // A copy of a copy
    mirror.parameters = {{param::kPlane, 0}};
    const auto mirrored = session.AddFeature(mirror);
    ASSERT_TRUE(mirrored.ok) << mirrored.error;
    ASSERT_EQ(session.ListBodies().size(), 4u);
    EXPECT_NEAR(session.GetBodyBoundingBox(mirrored.affectedBodyIds.at(0)).value.min.x, -140, 1e-3);

    const auto features = session.ListFeatures();
    const auto what = spark3d::document::ComponentOfBody(features, mirrored.affectedBodyIds.at(0));
    EXPECT_EQ(what.component, &features[0]);
    EXPECT_EQ(what.pattern, &features[2]);
    EXPECT_TRUE(what.mirrored);

    // The copies follow the original and the pattern, and their faces keep their IDs.
    const auto faces = session.ListFaces(added.affectedBodyIds.at(0));
    ASSERT_TRUE(session.SetComponentPlaces({{features[0].id, row.targetBodyId, {{10, 100, 0}, {0, 0, 1}, {1, 0, 0}}}}).ok);
    EXPECT_NEAR(session.GetBodyBoundingBox(added.affectedBodyIds.at(1)).value.min.y, 100, 1e-3);
    const auto after = session.ListFaces(added.affectedBodyIds.at(0));
    ASSERT_EQ(after.size(), faces.size());
    for (std::size_t i = 0; i < faces.size(); ++i) {
        EXPECT_EQ(after[i].id, faces[i].id);
        EXPECT_TRUE(after[i].id.starts_with(added.affectedBodyIds.at(0) + "/face/")) << after[i].id;
    }

    Save(session, folder / "row.spark3d");
    DocumentSession reopened;
    Open(reopened, folder / "row.spark3d");
    EXPECT_EQ(reopened.ListBodies().size(), 4u);

    // The size of the part is up to its file, also in the copies.
    static_cast<void>(SavePlate(60));
    DocumentSession changed;
    ComponentLibrary fresh;
    const auto state = spark3d::document::LoadDocument(folder / "row.spark3d", &fresh);
    ASSERT_TRUE(state) << state.error;
    ASSERT_TRUE(changed.LoadState(state.value).ok);
    for (const auto& body : changed.ListBodies()) {
        EXPECT_NEAR(body.volume, 12000, 1e-6);
    }
    const auto row2 = library.Load(ComponentFileName(folder / "row.spark3d"));
    ASSERT_EQ(row2->children.size(), 4u);
    EXPECT_NEAR(row2->ownVolume, 0.0, 1e-9);
    EXPECT_TRUE(row2->children[3].mirrored);
}

TEST_F(ComponentTest, CopiesAreNotMovedOrHeldThemselves) {
    const auto plate = SavePlate();
    DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Component(plate)).ok);
    ASSERT_TRUE(session.AddFeature(Component(plate, {0, 200, 0})).ok);
    FeatureNode row;
    row.type = FeatureType::PatternRectangular;
    row.targetBodyId = session.ListBodies()[0].id;
    row.parameters = {{param::kCountX, 2}, {param::kCountY, 1}, {param::kSpacingX, 50}};
    const auto copy = session.AddFeature(row).affectedBodyIds.at(0);

    FeatureNode move;
    move.type = FeatureType::MoveBody;
    move.targetBodyId = copy;
    move.parameters = {{param::kDx, 5}};
    EXPECT_NE(session.AddFeature(move).error.find("copy in a pattern"), std::string::npos);

    FeatureNode hold;
    hold.type = FeatureType::Constraint;
    hold.toolBodyId = copy;
    hold.toolFaceId = session.ListFaces(copy)[0].id;
    hold.targetBodyId = session.ListBodies()[1].id;
    hold.targetFaceId = session.ListFaces(hold.targetBodyId)[0].id;
    EXPECT_NE(session.AddFeature(hold).error.find("copy in a pattern"), std::string::npos);
    EXPECT_FALSE(session.DragComponent(copy, {}));
    EXPECT_EQ(session.ListFeatures().size(), 3u);
}

TEST_F(ComponentTest, PartsAreFoundBySizePositionAndRelationship) {
    using Ids = std::vector<std::string>;
    const auto plate = SavePlate();
    DocumentSession same;
    AddBox(same, 20, 10, 30);
    Save(same, folder / "parts" / "copy.spark3d");
    DocumentSession session;
    const auto add = [&](const fs::path& path, Vec3 at) { return session.AddFeature(Component(path, at)).affectedBodyIds.at(0); };
    const auto first = add(plate, {});
    const auto touching = add(plate, {30, 0, 0});
    const auto far = add(folder / "parts" / "copy.spark3d", {100, 0, 0}); // 40 mm away from the second one
    const auto cube = AddBox(session, 12, 12, 12, {0, 0, 200});

    EXPECT_EQ(spark3d::document::SamePartBodies(session, first), (Ids{first, touching}));
    EXPECT_EQ(spark3d::document::SamePartBodies(session, cube), Ids{cube});
    EXPECT_EQ(spark3d::document::SameShapeBodies(session, first), (Ids{first, touching, far}));
    EXPECT_EQ(spark3d::document::SameVolumeBodies(session, far), (Ids{first, touching, far}));

    EXPECT_EQ(spark3d::document::BodiesBySize(session, 0, 12), Ids{cube});
    EXPECT_EQ(spark3d::document::BodiesBySize(session, 20, 30), (Ids{first, touching, far}));
    EXPECT_EQ(spark3d::document::BodiesNear(session, first, 0), Ids{touching});
    EXPECT_EQ(spark3d::document::BodiesNear(session, first, 70), (Ids{touching, far}));
    EXPECT_TRUE(spark3d::document::BodiesNear(session, first, -1).empty());

    EXPECT_TRUE(spark3d::document::JoinedBodies(session, far).empty());
    FeatureNode hold;
    hold.type = FeatureType::Constraint;
    hold.parameters = {{param::kKind, 0}};
    hold.targetBodyId = first;
    hold.targetFaceId = session.ListFaces(first)[0].id;
    hold.toolBodyId = far;
    hold.toolFaceId = session.ListFaces(far)[0].id;
    const auto held = session.AddFeature(hold);
    ASSERT_TRUE(held.ok) << held.error;
    EXPECT_EQ(spark3d::document::JoinedBodies(session, far), Ids{first});
    EXPECT_EQ(spark3d::document::JoinedBodies(session, first), Ids{far});
}

TEST_F(ComponentTest, AnotherPartTakesTheSamePlace) {
    const auto plate = SavePlate();
    DocumentSession block;
    AddBox(block, 5, 5, 5);
    Save(block, folder / "parts" / "block.spark3d");
    DocumentSession session;
    auto first = Component(plate, {10, 20, 30});
    first.name = "plate:1";
    ASSERT_TRUE(session.AddFeature(first).ok);
    auto second = Component(plate, {100, 0, 0});
    second.name = "Cover";
    ASSERT_TRUE(session.AddFeature(second).ok);

    const auto part = library.Load(ComponentFileName(folder / "parts" / "block.spark3d"));
    const auto features = session.ListFeatures();
    ASSERT_TRUE(session.ReplaceComponents({features[0].id, features[1].id}, part).ok);
    EXPECT_EQ(session.ListFeatures()[0].name, "block:1");
    EXPECT_EQ(session.ListFeatures()[1].name, "Cover");
    EXPECT_NEAR(session.ListBodies()[0].volume, 125, 1e-6);
    EXPECT_NEAR(session.GetBodyBoundingBox(session.ListBodies()[0].id).value.min.z, 30, 1e-3);
    ASSERT_TRUE(session.Undo().ok); // One step
    EXPECT_NEAR(session.ListBodies()[1].volume, 6000, 1e-6);
    EXPECT_FALSE(session.ReplaceComponents({features[0].id}, library.Load(ComponentFileName(folder / "none.spark3d"))).ok);
}

TEST_F(ComponentTest, TheBillOfMaterialsCountsRepeats) {
    using spark3d::document::BillOfMaterials;
    const auto plate = SavePlate(); // 30 x 20 x 10
    DocumentSession stack;
    ASSERT_TRUE(stack.AddFeature(Component(plate)).ok);
    ASSERT_TRUE(stack.AddFeature(Component(plate, {0, 0, 10})).ok);
    AddBox(stack, 10, 10, 10, {0, 0, 40});
    const auto stackPath = folder / "stack.spark3d";
    auto state = stack.ExportState();
    state.properties["material"] = "Heavy";
    ASSERT_TRUE(spark3d::document::SaveDocument(state, stackPath).ok);

    DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Component(stackPath)).ok);
    ASSERT_TRUE(session.AddFeature(Component(stackPath, {100, 0, 0})).ok);
    ASSERT_TRUE(session.AddFeature(Component(plate, {200, 0, 0})).ok);
    FeatureNode mirror;
    mirror.type = FeatureType::Mirror;
    mirror.targetBodyId = session.ListBodies()[2].id;
    ASSERT_TRUE(session.AddFeature(mirror).ok); // A plate has no hands, so this is one plate more.
    AddBox(session, 1, 1, 1, {0, 500, 0});

    const auto density = [](const std::string& material, const auto*) { return material == "Heavy" ? 10000.0 : 1000.0; };
    const auto lines = BillOfMaterials(session, "Heavy", "Plain", density);
    ASSERT_EQ(lines.size(), 3u);
    EXPECT_EQ(lines[0].name, "stack");
    EXPECT_EQ(lines[0].count, 2);
    EXPECT_EQ(lines[0].bodies.size(), 2u);
    ASSERT_EQ(lines[0].children.size(), 1u);
    EXPECT_EQ(lines[0].children[0].count, 2);
    EXPECT_NEAR(lines[0].volume, 13000, 1e-6);
    EXPECT_NEAR(lines[0].massKg, 0.012 + 0.01, 1e-9); // Two plain plates and a heavy block
    EXPECT_EQ(lines[1].material, "Plain");
    EXPECT_EQ(lines[1].count, 2);
    EXPECT_FALSE(lines[1].mirrored);
    EXPECT_EQ(lines[2].material, "Heavy");

    const auto parts = spark3d::document::PartsOnly(lines);
    ASSERT_EQ(parts.size(), 3u); // Block of the stack, plate, small box
    EXPECT_NEAR(parts[0].volume, 1000, 1e-6);
    EXPECT_EQ(parts[1].name, "plate");
    EXPECT_EQ(parts[1].count, 6);
    EXPECT_NEAR(spark3d::document::TotalMassKg(parts), spark3d::document::TotalMassKg(lines), 1e-12);
}

TEST_F(ComponentTest, AnOppositeHandHasItsOwnPartNumber) {
    DocumentSession bracket;
    AddBox(bracket, 30, 20, 10);
    AddBox(bracket, 5, 5, 5, {0, 0, 10}); // In a corner, so the mirror image is another part.
    const auto path = folder / "bracket.spark3d";
    spark3d::document::ProjectProperties properties;
    properties.partNumber = "B-7";
    ASSERT_TRUE(StoreProjectProperties(bracket, properties).ok);
    ASSERT_TRUE(spark3d::document::SaveDocument(bracket.ExportState(), path).ok);
    DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Component(path)).ok);
    FeatureNode mirror;
    mirror.type = FeatureType::Mirror;
    mirror.targetBodyId = session.ListBodies()[0].id;
    ASSERT_TRUE(session.AddFeature(mirror).ok);
    const auto lines = spark3d::document::BillOfMaterials(session, "", "Plain", [](const std::string&, const auto*) { return 1000.0; });
    ASSERT_EQ(lines.size(), 2U);
    EXPECT_EQ(lines[0].partNumber, "B-7");
    EXPECT_TRUE(lines[1].mirrored);
    EXPECT_EQ(lines[1].partNumber, "B-7-MIR");
}

TEST_F(ComponentTest, TheBillOfMaterialsFollowsItsSettings) {
    using namespace spark3d::document;
    const auto plate = SavePlate(); // 30 x 20 x 10
    DocumentSession stack;
    ASSERT_TRUE(stack.AddFeature(Component(plate)).ok);
    ASSERT_TRUE(stack.AddFeature(Component(plate, {0, 0, 10})).ok);
    const auto stackPath = folder / "stack.spark3d";
    Save(stack, stackPath);
    DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Component(stackPath)).ok);
    ASSERT_TRUE(session.AddFeature(Component(stackPath, {100, 0, 0})).ok);
    ASSERT_TRUE(session.AddFeature(Component(plate, {200, 0, 0})).ok);
    AddBox(session, 1, 1, 1, {0, 500, 0});
    const auto lines = BillOfMaterials(session, "", "Plain", [](const std::string&, const auto*) { return 1000.0; });
    ASSERT_EQ(lines.size(), 3U);

    BomSettings settings;
    auto rows = BomRows(lines, settings, BomView::Structured);
    ASSERT_EQ(rows.size(), 3U);
    EXPECT_EQ(rows[0].children.at(0).item, "1.1");
    EXPECT_EQ(rows[2].item, "3");
    EXPECT_NEAR(TotalMassKg(rows), TotalMassKg(lines), 1e-12);

    // The user gives the small box number 1. The others take what is free, and the rows follow.
    settings.items[rows[2].path] = "1";
    rows = BomRows(lines, settings, BomView::Structured);
    EXPECT_EQ(rows[0].line.file, "");
    EXPECT_EQ(rows[1].item, "2");
    EXPECT_EQ(rows[1].line.name, "stack");

    settings.SetStructure(lines[2], BomStructure::Reference);
    settings.SetStructure(lines[0], BomStructure::Phantom);
    rows = BomRows(lines, settings, BomView::Structured); // Two plates from each stack, and the single one
    ASSERT_EQ(rows.size(), 1U);
    EXPECT_EQ(rows[0].line.name, "plate");
    EXPECT_EQ(rows[0].line.count, 5);

    settings.SetStructure(lines[0], BomStructure::Purchased);
    rows = BomRows(lines, settings, BomView::PartsOnly);
    ASSERT_EQ(rows.size(), 2U);
    EXPECT_EQ(rows[0].line.name, "stack");
    EXPECT_EQ(rows[0].line.count, 2);
    EXPECT_NEAR(rows[0].line.massKg, 0.012, 1e-9);
    EXPECT_EQ(rows[1].line.count, 1);

    settings.columns = {"Supplier"};
    settings.SetCell(lines[1], "Supplier", "Any");
    settings.SetCell(lines[1], kDescriptionCell, "Base plate");
    ASSERT_TRUE(StoreBomSettings(session, settings).ok);
    EXPECT_EQ(ReadBomSettings(session), settings);
    EXPECT_EQ(ReadBomSettings(session).Cell(lines[1], "Supplier"), "Any");
    settings.SetCell(lines[1], "Supplier", "");
    settings.SetCell(lines[1], kDescriptionCell, "");
    EXPECT_FALSE(settings.parts.contains(BomKey(lines[1])));

    auto known = lines[1]; // A column with the name of a property shows it, until the user types something else.
    known.properties.emplace_back("Vendor", "Acme");
    EXPECT_EQ(settings.Cell(known, "Vendor"), "Acme");
    settings.SetCell(known, "Vendor", "Other");
    EXPECT_EQ(settings.Cell(known, "Vendor"), "Other");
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

TEST(LinkedFileTest, KnowsNamesOfOtherComputers) {
    using spark3d::package::ServerOf;
    for (const char* name : {R"(\\Server\parts\plate.spark3d)", "//server/parts/plate.spark3d", R"(/\server\plate.spark3d)", R"(\\?\UNC\server\parts\plate.spark3d)",
                             "//./unc/SERVER/plate.spark3d", R"(\??\UNC\server\plate.spark3d)"}) {
        EXPECT_EQ(ServerOf(name), "server") << name;
    }
    for (const char* name : {"//", R"(\\.\pipe\name)", R"(\\?\GLOBALROOT\Device\Mup\server\plate.spark3d)", "///server/plate.spark3d"}) {
        EXPECT_EQ(ServerOf(name), "?") << name;
    }
    for (const char* name : {"", "plate.spark3d", "../parts/plate.spark3d", "C:/parts/plate.spark3d", R"(C:\parts\plate.spark3d)", "/parts/plate.spark3d",
                             R"(\\?\C:\parts\plate.spark3d)", "parts//plate.spark3d"}) {
        EXPECT_EQ(ServerOf(name), "") << name;
    }
}

TEST_F(ComponentTest, FilesOnAnotherComputerNeedAYes) {
    using spark3d::document::LinkedFile;
    const auto assembly = folder / "assembly.spark3d";
    const std::string far = "//server/parts/plate.spark3d";
    std::vector<std::string> asked;
    const auto answer = [&asked](bool isAllowed) {
        spark3d::document::SetServerQuestion([&asked, isAllowed](const std::string& server) {
            asked.push_back(server);
            return isAllowed;
        });
    };
    EXPECT_EQ(LinkedFile(assembly, far), ComponentFileName(folder / "plate.spark3d")) << "nobody can be asked";
    answer(false);
    EXPECT_EQ(LinkedFile(assembly, far), ComponentFileName(folder / "plate.spark3d"));
    EXPECT_EQ(asked, std::vector<std::string>{"server"});
    answer(true);
    EXPECT_EQ(LinkedFile(assembly, far), ComponentFileName(fs::path(far)));
    EXPECT_EQ(asked.size(), 2u);
    EXPECT_EQ(LinkedFile(assembly, R"(\\.\pipe\plate.spark3d)"), ComponentFileName(folder / "plate.spark3d"));
    EXPECT_EQ(LinkedFile(assembly, "parts/plate.spark3d"), ComponentFileName(folder / "parts" / "plate.spark3d"));
    EXPECT_EQ(asked.size(), 2u) << "only another computer is asked about";
#ifdef _WIN32
    EXPECT_EQ(LinkedFile("//server/assemblies/a.spark3d", far), far);
    EXPECT_EQ(asked.size(), 2u) << "the document is on the same computer";
#endif
    spark3d::document::SetServerQuestion({});

    // The same for a document that is opened.
    DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Component(SavePlate())).ok);
    auto state = session.ExportState();
    const auto text = spark3d::document::SerializeDocument(state);
    ASSERT_TRUE(text.ok) << text.error;
    auto changed = text.value;
    const auto file = state.features.at(0).componentFile;
    const auto at = changed.find(file);
    ASSERT_NE(at, std::string::npos);
    changed.replace(at, file.size(), far);
    const spark3d::package::Entry entry{std::string(spark3d::package::kDocumentEntry), changed};
    std::ofstream(assembly, std::ios::binary) << spark3d::package::Write({&entry, 1}).value();
    const auto opened = spark3d::document::LoadDocument(assembly);
    ASSERT_TRUE(opened.ok) << opened.error;
    EXPECT_EQ(opened.value.features.at(0).componentFile, ComponentFileName(folder / "plate.spark3d"));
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

TEST_F(ComponentTest, AThreadCutIntoTheSolidMakesNoOtherPart) {
    DocumentSession session;
    for (const char* key : {"library:iso-4017?size=M8&length=30", "library:iso-4017?size=M8&length=30&thread=modeled"}) {
        FeatureNode bolt;
        bolt.type = FeatureType::Component;
        bolt.componentFile = key;
        bolt.component = library.Load(key);
        const auto added = session.AddFeature(bolt);
        ASSERT_TRUE(added.ok) << added.error;
    }
    const auto lines = BillOfMaterials(session, "", "Plain", [](const std::string&, const auto*) { return 7850.0; });
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_EQ(lines[0].count, 2);
}

TEST_F(ComponentTest, AMirroredStandardPartIsTheSamePart) {
    DocumentSession session;
    FeatureNode bolt;
    bolt.type = FeatureType::Component;
    bolt.componentFile = "library:iso-4017?size=M8&length=30";
    bolt.component = library.Load(bolt.componentFile);
    bolt.plane.origin = {50, 0, 0};
    const auto added = session.AddFeature(bolt);
    ASSERT_TRUE(added.ok) << added.error;
    FeatureNode mirror;
    mirror.type = FeatureType::Mirror;
    mirror.targetBodyId = added.affectedBodyIds.at(0);
    ASSERT_TRUE(session.AddFeature(mirror).ok);
    const auto lines = BillOfMaterials(session, "", "Plain", [](const std::string&, const auto*) { return 7850.0; });
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_EQ(lines[0].count, 2);
    EXPECT_FALSE(lines[0].mirrored);
}

TEST_F(ComponentTest, AnotherLengthKeepsTheFacesOfAStandardPart) {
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

TEST_F(ComponentTest, TheOuterEdgeOfAWasherLeadsToItsHole) {
    using spark3d::kernel::KernelAdapter;
    const auto washer = library.Load("library:iso-7089?size=M10");
    ASSERT_TRUE(washer->error.empty()) << washer->error;
    std::set<int> picked;
    for (const auto& edge : KernelAdapter::EnumerateEdges(washer->shape)) {
        if (edge.curveType != spark3d::kernel::EdgeCurveType::Circle) {
            continue;
        }
        const auto seat = spark3d::document::SeatOnEdge(washer->shape, edge.index);
        ASSERT_TRUE(seat);
        picked.insert(static_cast<int>(std::lround(seat->diameter)));
        EXPECT_NEAR(seat->innerDiameter, 10.5, 1.0e-6) << "edge of " << seat->diameter;
    }
    EXPECT_TRUE(picked.contains(20)) << "the outer edge was tried";

    // A shaft without a hole stays what it is.
    const auto shaft = KernelAdapter::MakeCylinder(12.0, 40, {{}, {0, 0, 1}});
    for (const auto& edge : KernelAdapter::EnumerateEdges(shaft.value)) {
        if (const auto seat = spark3d::document::SeatOnEdge(shaft.value, edge.index)) {
            EXPECT_NEAR(seat->innerDiameter, 24.0, 1.0e-6);
        }
    }
}

TEST_F(ComponentTest, AChangedFileIsNoticed) {
    const auto plate = SavePlate();
    const auto part = library.Load(Component(plate).componentFile);
    ASSERT_TRUE(part->error.empty()) << part->error;
    EXPECT_FALSE(library.HasChanged(*part));
    EXPECT_FALSE(library.HasChanged(*library.Load("library:iso-7089?size=M10")));

    // An assembly that uses it has changed as well.
    const auto path = folder / "frame.spark3d";
    {
        DocumentSession frame;
        ASSERT_TRUE(frame.AddFeature(Component(plate)).ok);
        Save(frame, path);
    }
    const auto frame = library.Load(Component(path).componentFile);
    EXPECT_FALSE(library.HasChanged(*frame));

    DocumentSession larger;
    AddBox(larger, 77, 20, 10);
    Save(larger, plate);
    std::filesystem::last_write_time(plate, std::filesystem::last_write_time(plate) + std::chrono::seconds(5));
    EXPECT_TRUE(library.HasChanged(*part));
    EXPECT_TRUE(library.HasChanged(*frame));
    EXPECT_FALSE(library.HasChanged(*library.Load(Component(plate).componentFile))) << "read again";

    std::filesystem::remove(plate);
    EXPECT_FALSE(library.HasChanged(*part)) << "another message tells about a missing file";
}

TEST_F(ComponentTest, TheConstraintInTheWayIsNamed) {
    const auto plate = SavePlate();
    DocumentSession session;
    auto fixed = Component(plate);
    fixed.parameters[param::kGrounded] = 1.0;
    const auto a = session.AddFeature(fixed).affectedBodyIds.at(0);
    const auto b = session.AddFeature(Component(plate, {0, 0, 50})).affectedBodyIds.at(0);
    const auto face = [&](const std::string& body, double z) {
        for (const auto& each : session.ListFaces(body)) {
            if (each.info.normal.z * z > 0.99) {
                return each.id;
            }
        }
        return std::string();
    };
    FeatureNode mate;
    mate.type = FeatureType::Constraint;
    mate.name = "First Mate";
    mate.toolBodyId = a;
    mate.toolFaceId = face(a, 1.0);
    mate.targetBodyId = b;
    mate.targetFaceId = face(b, -1.0);
    mate.parameters = {{param::kKind, static_cast<double>(spark3d::document::ConstraintKind::Mate)}};
    ASSERT_TRUE(session.AddFeature(mate).ok);
    mate.name = "Second Mate";
    mate.parameters[param::kOffset] = 5.0;
    const auto refused = session.PreviewFeature(mate);
    ASSERT_FALSE(refused);
    EXPECT_NE(refused.error.find("First Mate"), std::string::npos) << refused.error;
}

TEST_F(ComponentTest, CopiesFollowAMirroredHole) {
    // A block with one hole from above and one from the side. Both are mirrored.
    const auto path = folder / "parts" / "block.spark3d";
    {
        DocumentSession part;
        const auto body = AddBox(part, 100, 100, 30, {-50, -50, -15});
        const auto drill = [&](const Vec3& side, double u, double v) {
            FeatureNode hole;
            hole.type = FeatureType::Hole;
            hole.name = side.z > 0.5 ? "Top Hole" : "Side Hole";
            hole.targetBodyId = body;
            for (const auto& face : part.ListFaces(body)) {
                const auto& n = face.info.normal;
                if (n.x * side.x + n.y * side.y + n.z * side.z > 0.99) {
                    hole.targetFaceId = face.id;
                }
            }
            hole.parameters = {{param::kDiameter, 6.0}, {param::kDepth, 12.0}, {param::kOffsetU, u}, {param::kOffsetV, v}};
            const auto drilled = part.AddFeature(hole);
            EXPECT_TRUE(drilled.ok) << drilled.error;
            return drilled.affectedFeatureIds.at(0);
        };
        FeatureNode mirror;
        mirror.type = FeatureType::Mirror;
        mirror.name = "Mirror1";
        mirror.targetBodyId = body;
        mirror.referenceFeatureIds = {drill({0, 0, 1}, 30.0, 12.0), drill({1, 0, 0}, 5.0, 3.0)};
        mirror.parameters = {{param::kPlane, 0.0}}; // YZ
        const auto mirrored = part.AddFeature(mirror);
        ASSERT_TRUE(mirrored.ok) << mirrored.error;
        Save(part, path);
    }
    DocumentSession session;
    const auto block = session.AddFeature(Component(path, {200, 0, 0}, {0, 0, 90})).affectedBodyIds.at(0);
    const auto patterns = session.ListFeatures()[0].component->patterns;
    ASSERT_EQ(patterns.size(), 2U);
    EXPECT_EQ(patterns[0].name, "Mirror1 (Top Hole)");
    EXPECT_EQ(patterns[1].name, "Mirror1 (Side Hole)");

    std::vector<std::pair<Vec3, Vec3>> holes; // The middle of the open end of each hole, and the way out
    for (const auto& edge : session.ListEdges(block)) {
        if (std::abs(edge.info.radius - 3.0) < 1.0e-6) {
            const auto seat = spark3d::document::SeatOnEdge(session.GetBodyShape(block).value, edge.currentIndex);
            const auto& c = edge.info.center;
            if (seat && (c.z > 14.9 || std::abs(std::abs(c.y) - 50.0) < 1.0e-6)) {
                holes.emplace_back(c, seat->place.normal);
            }
        }
    }
    ASSERT_EQ(holes.size(), 4U);
    for (const auto& pattern : patterns) {
        SCOPED_TRACE(pattern.name);
        const bool fromAbove = pattern.name.find("Top") != std::string::npos;
        std::vector<std::pair<Vec3, Vec3>> own;
        std::copy_if(holes.begin(), holes.end(), std::back_inserter(own), [&](const auto& hole) { return (hole.second.z > 0.5) == fromAbove; });
        ASSERT_EQ(own.size(), 2U);
        if (own[0].first.y < own[1].first.y) { // The drilled one is on the +X side of the part, which points to +Y here.
            std::swap(own[0], own[1]);
        }
        FeatureNode screw;
        screw.type = FeatureType::Component;
        screw.componentFile = "library:iso-4762?size=M5&length=10";
        screw.component = library.Load(screw.componentFile);
        const auto& out = own[0].second;
        screw.plane = {own[0].first, out, std::abs(out.z) > 0.5 ? Vec3{1, 0, 0} : Vec3{0, 0, 1}};
        const auto placed = session.AddFeature(screw);
        ASSERT_TRUE(placed.ok) << placed.error;
        FeatureNode follow;
        follow.type = FeatureType::PatternFollow;
        follow.targetBodyId = placed.affectedBodyIds.at(0);
        follow.toolBodyId = block;
        follow.sourceId = pattern.id;
        const auto added = session.AddFeature(follow);
        ASSERT_TRUE(added.ok) << added.error;
        const auto copy = session.ListBodies().back();
        const auto original = session.GetBodyBoundingBox(placed.affectedBodyIds.at(0)).value;
        const auto along = [](const spark3d::kernel::BoundingBox& box, const Vec3& hole, const Vec3& way) {
            const Vec3 middle{0.5 * (box.min.x + box.max.x), 0.5 * (box.min.y + box.max.y), 0.5 * (box.min.z + box.max.z)};
            const Vec3 d{middle.x - hole.x, middle.y - hole.y, middle.z - hole.z};
            const double height = d.x * way.x + d.y * way.y + d.z * way.z;
            return std::pair{height, std::hypot(d.x - way.x * height, d.y - way.y * height, d.z - way.z * height)};
        };
        const auto before = along(original, own[0].first, own[0].second);
        const auto after = along(copy.bounds, own[1].first, own[1].second);
        EXPECT_NEAR(after.first, before.first, 1.0e-3) << "as deep in the other hole";
        EXPECT_NEAR(after.second, 0.0, 1.0e-2) << "in its middle";
        const auto features = session.ListFeatures();
        EXPECT_FALSE(spark3d::document::ComponentOfBody(features, copy.id).mirrored) << "it is the same screw";
    }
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

// --- Constraints and joints ---

using spark3d::document::ConstraintKind;

class ConstraintTest : public ComponentTest {
protected:
    /// Two plates: the first one grounded at the origin, the second one somewhere above it.
    void SetUp() override {
        ComponentTest::SetUp();
        plate = SavePlate();
        auto first = Component(plate);
        first.parameters[param::kGrounded] = 1.0;
        ASSERT_TRUE(session.AddFeature(first).ok);
        ASSERT_TRUE(session.AddFeature(Component(plate, {100, 40, 70}, {10, 20, 30})).ok);
    }

    /// The ID of the flat face of a body that looks this way.
    std::string Face(const std::string& body, Vec3 normal) const {
        const auto features = session.ListFeatures();
        const auto component = std::find_if(features.begin(), features.end(),
                                            [&](const auto& f) { return f.outputBodyId == body; });
        for (const auto& face : session.ListFaces(body)) {
            const auto& x = component->plane.xDir;
            const auto& z = component->plane.normal;
            const Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
            const auto& n = face.info.normal;
            const auto dot = [&](const Vec3& axis) { return axis.x * n.x + axis.y * n.y + axis.z * n.z; };
            if (dot(x) * normal.x + dot(y) * normal.y + dot(z) * normal.z > 0.99) {
                return face.id;
            }
        }
        ADD_FAILURE() << "no such face";
        return {};
    }

    FeatureNode Constrain(ConstraintKind kind, Vec3 onFirst, Vec3 onSecond) const {
        FeatureNode f;
        f.type = FeatureType::Constraint;
        f.toolBodyId = "body_1";
        f.toolFaceId = Face("body_1", onFirst);
        f.targetBodyId = "body_2";
        f.targetFaceId = Face("body_2", onSecond);
        f.parameters[param::kKind] = static_cast<double>(kind);
        return f;
    }

    std::string Add(const FeatureNode& f) {
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        return session.ListFeatures().back().id;
    }

    [[nodiscard]] spark3d::kernel::BoundingBox Second() const { return session.ListBodies().at(1).bounds; }

    DocumentSession session;
    fs::path plate;
};

TEST_F(ConstraintTest, PipesFollowThePartsTheyConnect) {
    FeatureNode pipe;
    pipe.type = FeatureType::Pipe;
    pipe.targetFaceIds = {Face("body_1", {1, 0, 0}), Face("body_2", {1, 0, 0})};
    pipe.parameters = {{param::kKind, 0.0}, {param::kOuterDiameter, 6.0}, {param::kThickness, 1.0}, {param::kRadius, 12.0}};
    Add(pipe);
    ASSERT_EQ(session.ListBodies().size(), 3U);
    const auto component = session.ListFeatures().at(1).id;

    // The middle of the face at the end of the second plate has to be on the end of the pipe.
    const auto reaches = [&](const DocumentSession& in) {
        const auto route = spark3d::document::RouteLines(in.ListFeatures().back(), in);
        ASSERT_TRUE(route) << route.error;
        for (const auto& face : in.ListFaces("body_2")) {
            if (face.id == pipe.targetFaceIds[1]) {
                const auto& end = route.value.back().to;
                EXPECT_NEAR(end.x, face.info.centroid.x, 1.0e-6);
                EXPECT_NEAR(end.y, face.info.centroid.y, 1.0e-6);
                EXPECT_NEAR(end.z, face.info.centroid.z, 1.0e-6);
            }
        }
        const auto bounds = in.ListBodies().at(2).bounds;
        const auto& end = route.value.back().to;
        EXPECT_LE(bounds.min.z, end.z + 3.01);
        EXPECT_GE(bounds.max.z, end.z - 3.01);
        EXPECT_GE(bounds.max.x, end.x - 0.01);
    };
    reaches(session);
    const double before = session.ListBodies().at(2).bounds.max.z;

    // Moved by hand
    const auto moved = session.SetComponentPlaces({{component, "body_2", spark3d::document::PlaceFromAngles({60, 90, 150}, {0, 0, 0})}});
    ASSERT_TRUE(moved.ok) << moved.error;
    reaches(session);
    EXPECT_GT(session.ListBodies().at(2).bounds.max.z, before + 20.0);

    // Moved by a constraint that comes after the pipe
    auto distance = Constrain(ConstraintKind::Mate, {0, 0, 1}, {0, 0, 1});
    distance.parameters[param::kOffset] = 200.0;
    Add(distance);
    {
        const auto route = spark3d::document::RouteLines(session.ListFeatures().at(2), session);
        ASSERT_TRUE(route) << route.error;
        EXPECT_NEAR(route.value.back().to.z, Second().min.z + 5.0, 1.0e-4);
        EXPECT_GT(session.ListBodies().at(2).bounds.max.z, 195.0);
    }

    // Saved and opened again
    const auto file = folder / "assembly.spark3d";
    Save(session, file);
    DocumentSession opened;
    Open(opened, file);
    ASSERT_EQ(opened.ListBodies().size(), 3U);
    EXPECT_NEAR(opened.ListBodies().at(2).bounds.max.z, session.ListBodies().at(2).bounds.max.z, 1.0e-6);
    EXPECT_NEAR(opened.ListBodies().at(2).volume, session.ListBodies().at(2).volume, 1.0e-3);
}

TEST_F(ConstraintTest, HoldTogetherAndFollowTheirValues) {
    const auto stacked = Add(Constrain(ConstraintKind::Mate, {0, 0, 1}, {0, 0, -1}));
    EXPECT_NEAR(Second().min.z, 10.0, 1e-5);
    Add(Constrain(ConstraintKind::Flush, {1, 0, 0}, {1, 0, 0}));
    Add(Constrain(ConstraintKind::Flush, {0, 1, 0}, {0, 1, 0}));
    EXPECT_NEAR(Second().min.x, 0.0, 1e-5);
    EXPECT_NEAR(Second().max.y, 20.0, 1e-5);
    EXPECT_EQ(session.GetAssemblyState().freedom, (std::map<std::string, int>{{"feat_1", 0}, {"feat_2", 0}}));

    ASSERT_TRUE(session.SetParameter(stacked, param::kOffset, 15.0).ok);
    EXPECT_NEAR(Second().min.z, 25.0, 1e-5);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(Second().min.z, 10.0, 1e-5);

    // What does not fit is refused, and nothing moves.
    const auto refused = session.AddFeature(Constrain(ConstraintKind::Mate, {0, 0, -1}, {0, 0, 1}));
    EXPECT_FALSE(refused.ok);
    EXPECT_NE(refused.error.find("does not fit"), std::string::npos) << refused.error;
    EXPECT_NEAR(Second().min.z, 10.0, 1e-5);
}

TEST_F(ConstraintTest, StayAfterSavingAndWhenThePartGrows) {
    Add(Constrain(ConstraintKind::Mate, {1, 0, 0}, {-1, 0, 0}));
    Add(Constrain(ConstraintKind::Flush, {0, 0, 1}, {0, 0, 1}));
    EXPECT_NEAR(Second().min.x, 30.0, 1e-5);
    Save(session, folder / "assembly.spark3d");
    DocumentSession opened;
    Open(opened, folder / "assembly.spark3d");
    EXPECT_EQ(opened.ListFeatures().at(1).plane.origin.x, session.ListFeatures().at(1).plane.origin.x);
    EXPECT_EQ(opened.ListFeatures().size(), 4u);

    plate = SavePlate(50.0);
    ASSERT_TRUE(session.ReloadComponents(library).ok);
    EXPECT_NEAR(Second().min.x, 50.0, 1e-5); // The face went there, and so did the second plate.
    DocumentSession openedLater;
    Open(openedLater, folder / "assembly.spark3d");
    EXPECT_NEAR(openedLater.ListBodies().at(1).bounds.min.x, 50.0, 1e-5);
}

TEST_F(ConstraintTest, HoldOnToBodiesOfTheAssembly) {
    const auto table = AddBox(session, 200, 200, 5, {0, 0, -100});
    auto stand = Constrain(ConstraintKind::Mate, {0, 0, 1}, {0, 0, -1});
    stand.toolBodyId = table;
    for (const auto& face : session.ListFaces(table)) {
        if (face.info.normal.z > 0.99) {
            stand.toolFaceId = face.id;
        }
    }
    Add(stand);
    EXPECT_NEAR(Second().min.z, -95.0, 1e-5);
    // The table grows, and the plate goes up with it.
    ASSERT_TRUE(session.SetParameter("feat_3", param::kDz, 25.0).ok);
    EXPECT_NEAR(Second().min.z, -75.0, 1e-5);
}

TEST_F(ComponentTest, HoldOnToPlanesOfTheAssemblyAndOfParts) {
    using spark3d::document::ConstraintKind;
    DocumentSession part;
    AddBox(part, 30, 20, 10);
    FeatureNode plane;
    plane.type = FeatureType::WorkPlane;
    plane.name = "Middle";
    plane.parameters = {{param::kPlane, 0}, {param::kOffset, 15}};
    const auto added = part.AddFeature(plane);
    ASSERT_TRUE(added.ok) << added.error;
    const std::string middle = part.ListFeatures().back().id;
    const auto path = folder / "parts" / "plate.spark3d";
    Save(part, path);

    DocumentSession session;
    ASSERT_TRUE(session.AddFeature(Component(path, {40, 50, 60})).ok);
    FeatureNode flush;
    flush.type = FeatureType::Constraint;
    flush.parameters = {{param::kKind, static_cast<double>(ConstraintKind::Flush)}, {param::kOffset, 0}};
    flush.toolFaceId = "origin/yz";
    flush.targetBodyId = "body_1";
    flush.targetFaceId = spark3d::document::PartDatumId("body_1", middle);
    ASSERT_TRUE(session.AddFeature(flush).ok);
    EXPECT_NEAR(session.GetBodyBoundingBox("body_1").value.min.x, -15.0, 1e-3);

    // A work plane of the assembly takes the part along when it moves.
    plane.parameters = {{param::kPlane, 2}, {param::kOffset, 25}};
    ASSERT_TRUE(session.AddFeature(plane).ok);
    auto own = session.ListFeatures().back();
    flush.toolFaceId = own.id;
    flush.targetFaceId = spark3d::document::PartDatumId("body_1", "origin/xy");
    ASSERT_TRUE(session.AddFeature(flush).ok);
    EXPECT_NEAR(session.GetBodyBoundingBox("body_1").value.min.z, 25.0, 1e-3);
    own.parameters[param::kOffset] = 5;
    const auto moved = session.UpdateFeature(own);
    ASSERT_TRUE(moved.ok) << moved.error;
    EXPECT_NEAR(session.GetBodyBoundingBox("body_1").value.min.z, 5.0, 1e-3);
    EXPECT_FALSE(session.RemoveFeature(own.id).ok); // The constraint needs it.

    Save(session, folder / "assembly.spark3d");
    DocumentSession again;
    Open(again, folder / "assembly.spark3d");
    EXPECT_NEAR(again.GetBodyBoundingBox("body_1").value.min.x, -15.0, 1e-3);
    EXPECT_TRUE(again.ListFeatures().back().error.empty());
}

TEST_F(ComponentTest, CornersAndMiddlesOfEdgesAreHeld) {
    using namespace spark3d::document;
    const auto plate = SavePlate();
    DocumentSession session;
    auto fixed = Component(plate);
    fixed.parameters[param::kGrounded] = 1.0;
    ASSERT_TRUE(session.AddFeature(fixed).ok);
    ASSERT_TRUE(session.AddFeature(Component(plate, {100, 0, 0})).ok);
    // The edge along X at the front of the top face, and the same one of the other part.
    const auto edgeOf = [&](const std::string& body, double x) {
        for (const auto& e : session.ListEdges(body)) {
            if (std::abs(e.info.midpoint.x - x) < 1e-6 && std::abs(e.info.midpoint.y) < 1e-6 && std::abs(e.info.midpoint.z - 10) < 1e-6) {
                return e;
            }
        }
        return EdgeRef{};
    };
    const auto first = edgeOf("body_1", 15);
    const auto second = edgeOf("body_2", 115);
    ASSERT_FALSE(first.id.empty() || second.id.empty());
    FeatureNode mate;
    mate.type = FeatureType::Constraint;
    mate.parameters = {{param::kKind, static_cast<double>(ConstraintKind::Mate)}};
    mate.toolBodyId = "body_1";
    mate.toolFaceId = PointOnItem(first.id, first.id, EdgePoint::Middle);
    mate.targetBodyId = "body_2";
    mate.targetFaceId = PointOnItem(second.id, second.id, second.info.start.x < 110 ? EdgePoint::Start : EdgePoint::End);
    ASSERT_TRUE(session.AddFeature(mate).ok);
    const auto held = FindHeldItem(session, mate.targetBodyId, mate.targetFaceId, false);
    ASSERT_TRUE(held) << held.error;
    EXPECT_NEAR(std::abs(held.value.point.x - session.GetBodyBoundingBox("body_1").value.min.x), 15.0, 1e-3);

    // A joint there looks the way of the face.
    std::string top;
    for (const auto& face : session.ListFaces("body_1")) {
        top = face.info.normal.z > 0.99 ? face.id : top;
    }
    const auto joint = FindHeldItem(session, "body_1", PointOnItem(top, first.id, EdgePoint::Middle), true);
    ASSERT_TRUE(joint) << joint.error;
    EXPECT_NEAR(joint.value.direction.z, 1.0, 1e-9);
    EXPECT_NEAR(std::abs(joint.value.xDir.x), 1.0, 1e-9);
    EXPECT_FALSE(FindHeldItem(session, "body_1", PointOnItem(top, first.id, EdgePoint::Center), true));
}

TEST_F(ComponentTest, SymmetryNeedsAPlaneInTheMiddle) {
    using spark3d::document::ConstraintKind;
    const auto plate = SavePlate();
    DocumentSession session;
    auto fixed = Component(plate, {10, 0, 0});
    fixed.parameters[param::kGrounded] = 1.0;
    ASSERT_TRUE(session.AddFeature(fixed).ok);
    ASSERT_TRUE(session.AddFeature(Component(plate, {-100, 0, 0})).ok);
    const auto face = [&](const std::string& body, double x) {
        for (const auto& f : session.ListFaces(body)) {
            if (f.info.normal.x * x > 0.99) {
                return f.id;
            }
        }
        return std::string();
    };
    FeatureNode symmetry;
    symmetry.type = FeatureType::Constraint;
    symmetry.parameters = {{param::kKind, static_cast<double>(ConstraintKind::Symmetry)}};
    symmetry.toolBodyId = "body_1";
    symmetry.toolFaceId = face("body_1", -1);
    symmetry.targetBodyId = "body_2";
    symmetry.targetFaceId = face("body_2", 1);
    EXPECT_FALSE(session.AddFeature(symmetry).ok);
    symmetry.targetFaceIds = {"origin/yz"};
    const auto added = session.AddFeature(symmetry);
    ASSERT_TRUE(added.ok) << added.error;
    EXPECT_NEAR(session.GetBodyBoundingBox("body_2").value.max.x, -10.0, 1e-3);
}

TEST_F(ComponentTest, TheLikelyConstraintIsSuggested) {
    using spark3d::document::ConstraintKind;
    using spark3d::document::SuggestConstraint;
    using Held = spark3d::assembly::Datum;
    const Held up{Held::Form::Plane, {}, {0, 0, 1}, {1, 0, 0}, 0};
    const Held down{Held::Form::Plane, {}, {0, 0, -1}, {1, 0, 0}, 0};
    const Held pin{Held::Form::Axis, {}, {0, 0, 1}, {1, 0, 0}, 4};
    const Held rim{Held::Form::Circle, {}, {0, 0, 1}, {1, 0, 0}, 0};
    EXPECT_EQ(SuggestConstraint(up, down), ConstraintKind::Mate);
    EXPECT_EQ(SuggestConstraint(up, up), ConstraintKind::Flush);
    EXPECT_EQ(SuggestConstraint(pin, pin), ConstraintKind::Mate);
    EXPECT_EQ(SuggestConstraint(pin, up), ConstraintKind::Tangent);
    EXPECT_EQ(SuggestConstraint(rim, rim), ConstraintKind::Insert);
}

TEST_F(ConstraintTest, JointsAreDraggedDrivenAndLimited) {
    auto slider = Constrain(ConstraintKind::Slider, {1, 0, 0}, {-1, 0, 0});
    const auto id = Add(slider);
    EXPECT_EQ(session.GetAssemblyState().freedom.at("feat_2"), 1);
    const double before = Second().min.x;
    const auto undoSteps = session.ContentId();

    const auto grounded = session.DragComponent("body_1", {0, 0, 0});
    EXPECT_FALSE(grounded.ok);
    const auto drag = session.DragComponent("body_2", {before, 10, 5});
    ASSERT_TRUE(drag.ok) << drag.error;
    const auto places = drag.value->To({before + 25.0, 300, 5});
    ASSERT_EQ(places.size(), 1u);
    EXPECT_EQ(session.ContentId(), undoSteps); // Only shown so far
    ASSERT_TRUE(session.SetComponentPlaces(places).ok);
    EXPECT_NEAR(Second().min.x, before + 25.0, 1e-2);
    EXPECT_NEAR(Second().min.y, 0.0, 1e-5);
    EXPECT_NEAR(session.GetAssemblyState().joints.at(id).slide, Second().min.x - 30.0, 1e-5);

    ASSERT_TRUE(session.SetParameter(id, param::kDriven, 1.0).ok);
    ASSERT_TRUE(session.SetParameter(id, param::kOffset, 12.0).ok);
    EXPECT_NEAR(Second().min.x, 42.0, 1e-5);
    slider = *session.GetFeature(id);
    slider.parameters = {{param::kKind, static_cast<double>(ConstraintKind::Slider)},
                         {param::kSlideLimited, 1.0}, {param::kSlideMin, 0.0}, {param::kSlideMax, 5.0}};
    ASSERT_TRUE(session.UpdateFeature(slider).ok);
    EXPECT_NEAR(Second().min.x, 35.0, 1e-5);
}

TEST_F(ConstraintTest, AnAnimationMovesAJoint) {
    using spark3d::document::AnimationAction;
    const auto id = Add(Constrain(ConstraintKind::Slider, {1, 0, 0}, {-1, 0, 0}));
    const spark3d::document::Animation animation{{{AnimationAction::Kind::SlideJoint, id, 0.0, 20.0, 1.0, 3.0, false}}};
    const auto before = session.ContentId();
    const auto copy = session.Copy();
    for (const auto& [seconds, slide] : std::map<double, double>{{0.0, 0.0}, {2.0, 10.0}, {3.0, 20.0}, {9.0, 20.0}}) {
        const auto shown = ShowAt(*copy, animation, seconds);
        ASSERT_TRUE(shown.ok) << shown.error;
        EXPECT_NEAR(copy->ListBodies().at(1).bounds.min.x, 30.0 + slide, 1e-5) << seconds;
    }
    EXPECT_EQ(session.ContentId(), before);
    ASSERT_TRUE(copy->RemoveFeature(id).ok);
    EXPECT_FALSE(ShowAt(*copy, animation, 1.0).ok);
}

TEST_F(ConstraintTest, GearsLinkTheJointsOfTheAssembly) {
    ASSERT_TRUE(session.AddFeature(Component(plate, {0, 0, 200})).ok);
    // Both plates turn on top of the grounded one.
    const auto first = Add(Constrain(ConstraintKind::Rotational, {0, 0, 1}, {0, 0, -1}));
    auto other = Constrain(ConstraintKind::Rotational, {0, 0, 1}, {0, 0, -1});
    other.targetBodyId = "body_3";
    other.targetFaceId = Face("body_3", {0, 0, -1});
    other.parameters[param::kOffset] = 50.0;
    const auto second = Add(other);
    const auto before = session.ListFeatures()[2].plane;

    FeatureNode gears;
    gears.type = FeatureType::Constraint;
    gears.referenceFeatureIds = {first, second};
    gears.parameters = {{param::kKind, static_cast<double>(ConstraintKind::Gear)}, {param::kFirstCount, 10.0}, {param::kSecondCount, 30.0}};
    const auto link = Add(gears);
    EXPECT_TRUE(session.GetFeature(link)->parameters.contains(param::kAngleDeg)) << "it keeps how they stand now";
    EXPECT_NEAR(session.ListFeatures()[2].plane.xDir.x, before.xDir.x, 1e-9);
    EXPECT_EQ(session.GetAssemblyState().freedom.at(session.ListFeatures()[2].id), 1);

    const auto turns = [&]() { return session.GetAssemblyState().joints; };
    const double from = turns().at(second).turnDeg;
    auto held = *session.GetFeature(first);
    held.parameters[param::kDriven] = 1.0;
    held.parameters[param::kAngleDeg] = turns().at(first).turnDeg + 720.0;
    ASSERT_TRUE(session.UpdateFeature(held).ok);
    EXPECT_NEAR(std::remainder(turns().at(second).turnDeg - (from - 240.0), 360.0), 0.0, 1e-3);

    // It is saved, and goes together with its joint.
    const auto text = spark3d::document::SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto saved = spark3d::document::ParseDocument(text.value);
    ASSERT_TRUE(saved) << saved.error;
    EXPECT_EQ(saved.value.features.back().referenceFeatureIds, gears.referenceFeatureIds);
    EXPECT_FALSE(session.RemoveFeature(second).ok);
    ASSERT_TRUE(session.RemoveFeature(second, true).ok);
    EXPECT_FALSE(session.GetFeature(link));
}

TEST_F(ConstraintTest, PreviewShowsWhereThePartsGo) {
    const auto mate = Constrain(ConstraintKind::Mate, {0, 0, 1}, {0, 0, -1});
    const auto preview = session.PreviewFeature(mate);
    ASSERT_TRUE(preview.ok) << preview.error;
    ASSERT_EQ(preview.value.bodies.size(), 1u);
    const auto bounds = spark3d::kernel::KernelAdapter::ComputeBoundingBox(preview.value.bodies[0].shape);
    EXPECT_NEAR(bounds.value.min.z, 10.0, 1e-5);
    EXPECT_GT(Second().min.z, 20.0);
}

TEST_F(ConstraintTest, GoTogetherWithTheirPart) {
    const auto id = Add(Constrain(ConstraintKind::Mate, {0, 0, 1}, {0, 0, -1}));
    const auto kept = session.RemoveFeature("feat_2");
    EXPECT_FALSE(kept.ok);
    EXPECT_EQ(kept.failedFeatureIds, std::vector<std::string>{id});
    ASSERT_TRUE(session.SetSuppressed("feat_2", true).ok);
    EXPECT_TRUE(session.GetFeature(id)->suppressed);
    ASSERT_TRUE(session.SetSuppressed("feat_2", false).ok);
    EXPECT_FALSE(session.GetFeature(id)->suppressed);

    FeatureNode move;
    move.type = FeatureType::MoveBody;
    move.targetBodyId = "body_2";
    move.parameters[param::kDx] = 5.0;
    EXPECT_NE(session.AddFeature(move).error.find("placed part"), std::string::npos);
}

// --- Joints where the parts are, rigid groups, joint origins and contact ---

TEST_F(ConstraintTest, AnAsBuiltJointLeavesThePartsWhereTheyAre) {
    const auto before = session.ListFeatures().at(1).plane;
    FeatureNode f;
    f.type = FeatureType::Constraint;
    f.toolBodyId = "body_1";
    f.toolFaceId = Face("body_1", {0, 0, 1});
    f.targetBodyId = "body_2";
    f.parameters = {{param::kKind, static_cast<double>(ConstraintKind::Rotational)}, {param::kAsBuilt, 1.0}};
    const auto id = Add(f);
    const auto now = session.ListFeatures().at(1).plane;
    EXPECT_NEAR(now.origin.x, before.origin.x, 1e-6);
    EXPECT_NEAR(now.origin.z, before.origin.z, 1e-6);
    EXPECT_EQ(session.GetAssemblyState().freedom.at("feat_2"), 1);
    EXPECT_NEAR(session.GetAssemblyState().joints.at(id).turnDeg, 0.0, 1e-6);

    // It turns around the axis of the face, and 0 stays where the joint was made.
    ASSERT_TRUE(session.SetParameter(id, param::kDriven, 1.0).ok);
    ASSERT_TRUE(session.SetParameter(id, param::kAngleDeg, 90.0).ok);
    const auto turned = session.ListFeatures().at(1).plane.origin;
    EXPECT_GT(std::hypot(turned.x - before.origin.x, turned.y - before.origin.y), 20.0);
    EXPECT_NEAR(turned.z, before.origin.z, 1e-6);
    Save(session, folder / "joint.spark3d");
    DocumentSession again;
    Open(again, folder / "joint.spark3d");
    ASSERT_TRUE(again.SetParameter(id, param::kAngleDeg, 0.0).ok);
    EXPECT_NEAR(again.ListFeatures().at(1).plane.origin.x, before.origin.x, 1e-6);
    EXPECT_NEAR(again.ListFeatures().at(1).plane.origin.y, before.origin.y, 1e-6);

    // On another face it starts from where the parts are now.
    auto changed = *session.GetFeature(id);
    changed.toolFaceId = Face("body_1", {1, 0, 0});
    changed.parameters[param::kAngleDeg] = 0.0;
    ASSERT_TRUE(session.UpdateFeature(changed).ok);
    EXPECT_NEAR(session.ListFeatures().at(1).plane.origin.x, turned.x, 1e-6);

    f.targetBodyId = "body_1";
    EXPECT_NE(session.AddFeature(f).error.find("two different parts"), std::string::npos);
}

TEST_F(ConstraintTest, ARigidGroupMovesAsOne) {
    ASSERT_TRUE(session.AddFeature(Component(plate, {200, 0, 0}, {0, 45, 0})).ok);
    ASSERT_TRUE(session.AddFeature(Component(plate, {0, 200, 0})).ok);
    FeatureNode group;
    group.type = FeatureType::Constraint;
    group.toolBodyIds = {"body_2", "body_3", "body_4"};
    group.parameters = {{param::kKind, static_cast<double>(ConstraintKind::RigidGroup)}};
    const auto id = Add(group);
    const auto place = [&](std::size_t i) { return session.ListFeatures().at(i).plane.origin; };
    EXPECT_NEAR(place(2).x, 200.0, 1e-9);
    EXPECT_EQ(session.GetFeature(id)->frames.size(), 2u);

    const auto drag = session.DragComponent("body_3", {200, 0, 0});
    ASSERT_TRUE(drag.ok) << drag.error;
    ASSERT_TRUE(session.SetComponentPlaces(drag.value->To({250, 10, 5})).ok);
    const auto distance = [](Vec3 a, Vec3 b) { return std::hypot(a.x - b.x, a.y - b.y, a.z - b.z); };
    EXPECT_GT(distance(place(2), {200, 0, 0}), 10.0);
    EXPECT_NEAR(distance(place(2), place(3)), distance({200, 0, 0}, {0, 200, 0}), 1e-4);
    EXPECT_NEAR(distance(place(1), place(3)), distance({100, 40, 70}, {0, 200, 0}), 1e-4);

    // With a grounded part, the whole group stands still.
    auto fixed = *session.GetFeature(id);
    fixed.toolBodyIds.push_back("body_1");
    ASSERT_TRUE(session.UpdateFeature(fixed).ok);
    EXPECT_EQ(session.GetAssemblyState().freedom.at("feat_3"), 0);
    group.toolBodyIds = {"body_2"};
    EXPECT_NE(session.AddFeature(group).error.find("at least 2"), std::string::npos);
    group.toolBodyIds = {"body_2", "gone"};
    EXPECT_FALSE(session.AddFeature(group).ok);
}

TEST_F(ConstraintTest, JointOriginsCarryJoints) {
    // Halfway between the two ends of the first plate, 5 mm up
    FeatureNode origin;
    origin.type = FeatureType::JointOrigin;
    origin.name = "Middle";
    origin.targetBodyId = "body_1";
    origin.targetFaceId = Face("body_1", {0, 0, 1});
    origin.toolBodyId = "body_1";
    origin.toolFaceId = Face("body_1", {0, 0, -1});
    origin.parameters = {{param::kDz, 25.0}, {param::kAngleDeg, 90.0}};
    const auto middle = Add(origin);
    const auto at = session.GetFeature(middle)->plane;
    EXPECT_NEAR(at.origin.x, 15.0, 1e-9);
    EXPECT_NEAR(at.origin.y, 10.0, 1e-9);
    EXPECT_NEAR(at.origin.z, 30.0, 1e-9);
    EXPECT_NEAR(at.normal.z, 1.0, 1e-9);

    auto joint = Constrain(ConstraintKind::Rigid, {0, 0, 1}, {0, 0, -1});
    joint.toolFaceId = spark3d::document::JointOriginId("body_1", middle);
    const auto id = Add(joint);
    EXPECT_NEAR(Second().min.z, 30.0, 1e-5); // Its lower side lies on the origin.
    EXPECT_NEAR(Second().min.x, 0.0 + 15.0 - 10.0, 1e-5) << "it is turned by 90 degrees";
    ASSERT_TRUE(session.SetParameter(middle, param::kDz, 45.0).ok);
    EXPECT_NEAR(Second().min.z, 50.0, 1e-5);
    // What is needed cannot go alone.
    EXPECT_FALSE(session.RemoveFeature(middle, false).ok && session.GetFeature(id)->error.empty());
}

TEST_F(ConstraintTest, APartBringsItsJointOrigins) {
    DocumentSession part;
    const auto body = AddBox(part, 30, 20, 10);
    FeatureNode origin;
    origin.type = FeatureType::JointOrigin;
    origin.name = "Hook";
    origin.targetBodyId = body;
    origin.targetFaceId = part.ListFaces(body).front().id;
    origin.parameters = {{param::kDz, 7.0}};
    ASSERT_TRUE(part.AddFeature(origin).ok);
    const auto file = folder / "parts" / "hook.spark3d";
    Save(part, file);
    auto placed = Component(file, {0, 0, 200});
    ASSERT_EQ(placed.component->jointOrigins.size(), 1u);
    EXPECT_EQ(placed.component->jointOrigins[0].name, "Hook");
    ASSERT_TRUE(session.AddFeature(placed).ok);

    auto joint = Constrain(ConstraintKind::Ball, {0, 0, 1}, {0, 0, 1});
    joint.targetBodyId = "body_3";
    joint.targetFaceId = spark3d::document::JointOriginId("body_3", placed.component->jointOrigins[0].id, true);
    Add(joint);
    const auto f = session.ListFeatures().at(2);
    const auto& frame = placed.component->jointOrigins[0].frame;
    const auto held = spark3d::kernel::PlaceOnFrame(placed.component->shape, f.plane);
    ASSERT_TRUE(held);
    const auto& x = f.plane.xDir;
    const auto& z = f.plane.normal;
    const Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
    EXPECT_NEAR(f.plane.origin.x + frame.origin.x * x.x + frame.origin.y * y.x + frame.origin.z * z.x, 15.0, 1e-5);
    EXPECT_NEAR(f.plane.origin.z + frame.origin.x * x.z + frame.origin.y * y.z + frame.origin.z * z.z, 10.0, 1e-5);

    joint.targetFaceId = spark3d::document::JointOriginId("body_3", "gone", true);
    EXPECT_NE(session.AddFeature(joint).error.find("joint origin"), std::string::npos);
}

TEST_F(ConstraintTest, AConstraintIsDrivenAndItsValueKept) {
    using spark3d::assembly::DrivenValue;
    const auto mate = Add(Constrain(ConstraintKind::Mate, {0, 0, 1}, {0, 0, -1}));
    const auto before = session.ContentId();
    const auto drive = session.DriveConstraint(mate, DrivenValue::Offset, false);
    ASSERT_TRUE(drive.ok) << drive.error;
    EXPECT_NEAR(drive.value->Value(), 0.0, 1e-9);
    EXPECT_TRUE(drive.value->To(12.0));
    ASSERT_EQ(drive.value->Places().size(), 1U);
    EXPECT_EQ(session.ContentId(), before); // Nothing is kept yet.
    ASSERT_TRUE(session.KeepDriven(*drive.value).ok);
    EXPECT_NEAR(Second().min.z, 22.0, 1e-3);
    EXPECT_NEAR(session.GetFeature(mate)->parameters.at(param::kOffset), 12.0, 1e-9);
    ASSERT_TRUE(session.Undo().ok); // Value and places are one step.
    EXPECT_NEAR(Second().min.z, 10.0, 1e-3);
    EXPECT_FALSE(session.DriveConstraint(mate, DrivenValue::Angle, false).ok);
}

TEST_F(ConstraintTest, ADriveStopsWherePartsTouch) {
    using spark3d::assembly::DrivenValue;
    auto second = *session.GetFeature("feat_2");
    second.plane = spark3d::document::PlaceFromAngles({100, 0, 0}, {0, 0, 0});
    ASSERT_TRUE(session.UpdateFeature(second).ok);
    // The right side of the first plate and the left one of the second plate, 70 mm apart
    auto apart = Constrain(ConstraintKind::Mate, {1, 0, 0}, {-1, 0, 0});
    apart.parameters[param::kOffset] = 70.0;
    const auto mate = Add(apart);
    const auto through = session.DriveConstraint(mate, DrivenValue::Offset, false);
    ASSERT_TRUE(through.ok) << through.error;
    EXPECT_TRUE(through.value->To(-10.0));
    const auto careful = session.DriveConstraint(mate, DrivenValue::Offset, true);
    ASSERT_TRUE(careful.ok) << careful.error;
    EXPECT_FALSE(careful.value->To(-10.0));
    EXPECT_NEAR(careful.value->Value(), 0.0, 0.06);
    ASSERT_TRUE(careful.value->StoppedBy());
    EXPECT_EQ(careful.value->StoppedBy()->first, "body_1");
    EXPECT_TRUE(careful.value->To(20.0)); // Away again
    EXPECT_FALSE(careful.value->StoppedBy());
}

TEST_F(ConstraintTest, PartsOfAContactSetStopWhenTheyTouch) {
    // The second plate stands on the same ground, 70 mm away.
    auto second = *session.GetFeature("feat_2");
    second.plane = spark3d::document::PlaceFromAngles({100, 0, 0}, {0, 0, 0});
    ASSERT_TRUE(session.UpdateFeature(second).ok);
    const auto dragTo = [&](Vec3 target) {
        const auto drag = session.DragComponent("body_2", {100, 0, 0});
        EXPECT_TRUE(drag.ok) << drag.error;
        const auto places = drag.value->To(target);
        return std::pair{places.empty() ? Vec3{100, 0, 0} : places.at(0).place.origin, drag.value->StoppedBy()};
    };
    EXPECT_NEAR(dragTo({10, 0, 0}).first.x, 10.0, 1e-9) << "nothing stops it yet";

    FeatureNode set;
    set.type = FeatureType::Constraint;
    set.toolBodyIds = {"body_1", "body_2"};
    set.parameters = {{param::kKind, static_cast<double>(ConstraintKind::ContactSet)}};
    Add(set);
    EXPECT_EQ(session.GetAssemblyState().freedom.at("feat_2"), 6);
    const auto [stopped, by] = dragTo({10, 0, 0});
    EXPECT_NEAR(stopped.x, 30.0, 0.06);
    ASSERT_TRUE(by);
    EXPECT_EQ(by->first, "body_1");
    EXPECT_NEAR(dragTo({-300, 0, 0}).first.x, 30.0, 0.06) << "it does not jump over the other part";
    const auto slid = dragTo({10, 12, 0}).first; // Along the side that it hit
    EXPECT_NEAR(slid.x, 30.0, 0.06);
    EXPECT_NEAR(slid.y, 12.0, 0.1);
    const auto [past, free] = dragTo({100, 80, 0});
    EXPECT_NEAR(past.y, 80.0, 1e-9);
    EXPECT_FALSE(free);

    // Parts that are in each other from the start still move.
    second = *session.GetFeature("feat_2");
    second.plane.origin = {10, 0, 0};
    ASSERT_TRUE(session.UpdateFeature(second).ok);
    const auto drag = session.DragComponent("body_2", {10, 0, 0});
    ASSERT_TRUE(drag.ok);
    EXPECT_EQ(drag.value->OverlappedBefore().size(), 1u);
    EXPECT_NEAR(drag.value->To({15, 0, 0}).at(0).place.origin.x, 15.0, 1e-9);
}

TEST_F(ComponentTest, AShaftInItsHoleTouchesButDoesNotOverlap) {
    using spark3d::assembly::ContactSurface;
    const auto cylinder = [](double radius, double height) {
        DocumentSession part;
        FeatureNode f;
        f.type = FeatureType::Cylinder;
        f.parameters = {{param::kRadius, radius}, {param::kHeight, height}};
        const auto made = part.AddFeature(f);
        EXPECT_TRUE(made.ok) << made.error;
        return part.GetBodyShape(made.affectedBodyIds.at(0)).value;
    };
    DocumentSession block;
    const auto body = AddBox(block, 40, 40, 20, {-20, -20, 0});
    const auto drilled = spark3d::kernel::KernelAdapter::Boolean(block.GetBodyShape(body).value, cylinder(8, 20), spark3d::kernel::BooleanOp::Cut);
    ASSERT_TRUE(drilled) << drilled.error;
    const auto hole = ContactSurface::Make(drilled.value);
    const auto shaft = ContactSurface::Make(cylinder(8, 60));
    ASSERT_TRUE(hole) << hole.error;
    ASSERT_TRUE(shaft) << shaft.error;
    const auto at = [](Vec3 place, Vec3 turned) { return spark3d::document::PlaceFromAngles(place, turned); };
    for (const double turn : {0.0, 7.0, 13.5, 45.0, 90.0}) {
        for (const double z : {-30.0, -11.3, 0.0}) {
            EXPECT_FALSE(FindOverlap(*hole.value, {}, *shaft.value, at({0, 0, z}, {0, 0, turn}))) << turn << " " << z;
        }
    }
    const auto hit = FindOverlap(*hole.value, {}, *shaft.value, at({0.3, 0, -10}, {}));
    EXPECT_TRUE(hit);
    EXPECT_TRUE(FindOverlap(*hole.value, {}, *shaft.value, at({0, 0, -10}, {0, 5, 0})));
    EXPECT_FALSE(FindOverlap(*hole.value, {}, *shaft.value, at({0, 0, 20}, {}))) << "it stands on top";
    EXPECT_TRUE(FindOverlap(*hole.value, {}, *ContactSurface::Make(cylinder(2, 4)).value, at({14, 14, 8}, {}))) << "all of it is inside";
    EXPECT_FALSE(ContactSurface::Make({}));
}

TEST_F(ConstraintTest, PartsAreCopiedWithTheirJoints) {
    using spark3d::document::ConstraintSide;
    // The second plate hangs on the first one, and a third one turns on the second one, geared to nothing yet.
    const auto outer = Add(Constrain(ConstraintKind::Rigid, {0, 0, 1}, {0, 0, -1}));
    ASSERT_TRUE(session.AddFeature(Component(plate, {0, 0, 100})).ok);
    FeatureNode origin;
    origin.type = FeatureType::JointOrigin;
    origin.name = "Pivot1";
    origin.targetBodyId = "body_2";
    origin.targetFaceId = Face("body_2", {0, 0, 1});
    origin.parameters = {{param::kDx, 6.0}};
    const auto pivot = Add(origin);
    auto hinge = Constrain(ConstraintKind::Rotational, {0, 0, 1}, {0, 0, 1});
    hinge.name = "Hinge1";
    hinge.toolBodyId = "body_2";
    hinge.toolFaceId = spark3d::document::JointOriginId("body_2", pivot);
    hinge.targetBodyId = "body_3";
    hinge.targetFaceId = Face("body_3", {0, 0, -1});
    Add(hinge);
    FeatureNode group;
    group.type = FeatureType::Constraint;
    group.toolBodyIds = {"body_1", "body_2"};
    group.parameters = {{param::kKind, static_cast<double>(ConstraintKind::RigidGroup)}};
    Add(group);

    const std::vector<std::string> copied{"body_2", "body_3"};
    const auto open = spark3d::document::OutsideConstraints(session.ListFeatures(), copied);
    ASSERT_EQ(open.size(), 1u);
    EXPECT_EQ(open[0].featureId, outer);
    EXPECT_EQ(open[0].outside.bodyId, "body_1");

    // Without a new place, only what is among them comes along.
    const auto loose = spark3d::document::CopyWithConstraints(session.ExportState(), copied, {0, 100, 0});
    ASSERT_EQ(loose.size(), 4u);
    const auto result = session.AddFeatures(loose);
    ASSERT_TRUE(result.ok) << result.error;
    ASSERT_EQ(session.ListBodies().size(), 5u);
    const auto bodies = session.ListBodies();
    EXPECT_NEAR(bodies[3].bounds.min.y, bodies[1].bounds.min.y + 100, 1e-5);
    EXPECT_NEAR(bodies[4].bounds.min.z, bodies[2].bounds.min.z, 1e-5);
    EXPECT_NEAR(bodies[4].bounds.min.x, bodies[2].bounds.min.x, 1e-5);
    EXPECT_EQ(session.ListFeatures().back().name, "Hinge2");
    const auto state = session.GetAssemblyState();
    EXPECT_EQ(state.freedom.at(loose[0].id), 6);
    ASSERT_TRUE(session.Undo().ok); // One step
    EXPECT_EQ(session.ListBodies().size(), 3u);

    // On another face of the first plate
    const auto held = spark3d::document::CopyWithConstraints(session.ExportState(), copied, {0, 0, -50},
                                                             {{outer, ConstraintSide{"body_1", Face("body_1", {0, 0, -1})}}});
    ASSERT_EQ(held.size(), 5u);
    const auto again = session.AddFeatures(held);
    ASSERT_TRUE(again.ok) << again.error;
    EXPECT_NEAR(session.ListBodies()[3].bounds.max.z, 0.0, 1e-5);
    EXPECT_EQ(session.GetAssemblyState().freedom.at(held[0].id), 0);
}

TEST_F(ConstraintTest, EveryPositionHasValuesOfItsOwn) {
    using namespace spark3d::document;
    const auto mate = Add(Constrain(ConstraintKind::Mate, {0, 0, 1}, {0, 0, -1}));
    const auto offset = [&](double value) {
        auto f = *session.GetFeature(mate);
        f.parameters[param::kOffset] = value;
        const auto changed = session.UpdateFeature(f);
        ASSERT_TRUE(changed.ok) << changed.error;
    };
    ASSERT_TRUE(AddPosition(session, "Open").ok);
    offset(25.0);
    EXPECT_NEAR(Second().min.z, 35.0, 1e-3);

    ASSERT_TRUE(ActivatePosition(session, 0).ok);
    EXPECT_NEAR(Second().min.z, 10.0, 1e-3);
    ASSERT_TRUE(session.Undo().ok); // One step
    EXPECT_NEAR(Second().min.z, 35.0, 1e-3);
    EXPECT_EQ(ReadRepresentations(session).activePosition, 1);
    ASSERT_TRUE(session.Redo().ok);

    // The main position changes by itself, and the other one keeps its value.
    offset(3.0);
    ASSERT_TRUE(ActivatePosition(session, 1).ok);
    EXPECT_NEAR(Second().min.z, 35.0, 1e-3);
    EXPECT_FALSE(RemovePosition(session, 1).ok);
    ASSERT_TRUE(session.SetSuppressed(mate, true).ok);
    ASSERT_TRUE(ActivatePosition(session, 0).ok);
    EXPECT_FALSE(session.GetFeature(mate)->suppressed);
    EXPECT_NEAR(Second().min.z, 13.0, 1e-3);
    ASSERT_TRUE(ActivatePosition(session, 1).ok);
    EXPECT_TRUE(session.GetFeature(mate)->suppressed);
    ASSERT_TRUE(ActivatePosition(session, 0).ok);
    ASSERT_TRUE(RemovePosition(session, 1).ok);
    EXPECT_TRUE(session.Record(kRepresentationsRecord).empty());
}

TEST_F(ConstraintTest, APositionReachesOnlyConstraintsAndPlacedParts) {
    const auto body = AddBox(session, 5, 5, 5, {0, 0, 200});
    const auto features = session.ListFeatures();
    const auto& box = features.back();
    spark3d::document::AssemblyValues values;
    values.values[box.id]["dx"] = {50.0, {}};
    values.suppressed[box.id] = true;
    values.places[box.id] = {{0, 0, 900}, {0, 0, 1}, {1, 0, 0}};
    ASSERT_TRUE(session.SetAssemblyValues(values, spark3d::document::kRepresentationsRecord, {}).ok);
    EXPECT_EQ(session.GetFeature(box.id)->parameters, box.parameters);
    EXPECT_FALSE(session.GetFeature(box.id)->suppressed);
    EXPECT_NEAR(session.GetFeature(box.id)->plane.origin.z, box.plane.origin.z, 1e-9);
    // A place without directions, from a damaged file, changes nothing.
    values = {};
    values.places[features[1].id] = {{}, {0, 0, 0}, {0, 0, 0}};
    const auto before = Second();
    EXPECT_FALSE(session.SetAssemblyValues(values, spark3d::document::kRepresentationsRecord, {}).ok);
    EXPECT_NEAR(Second().min.z, before.min.z, 1e-9);
    EXPECT_FALSE(body.empty());
}

TEST_F(ConstraintTest, DesignViewsAreSaved) {
    using namespace spark3d::document;
    Representations r;
    EXPECT_EQ(AddView(r, "Inside"), 1);
    r.views[0].hiddenBodies = {"body_1"};
    r.views[0].bodyColors["body_2"] = {1.0, 0.5, 0.0};
    r.views[0].camera = PresentationCamera{};
    r.views[0].isLocked = true;
    EXPECT_EQ(AddView(r, "Second"), 2); // Begins like the active one
    EXPECT_FALSE(r.views[1].isLocked);
    EXPECT_EQ(r.views[1].hiddenBodies, r.views[0].hiddenBodies);
    ASSERT_TRUE(StoreRepresentations(session, r).ok);
    const auto read = ReadRepresentations(session);
    EXPECT_EQ(read.views, r.views);
    ASSERT_NE(read.ActiveView(), nullptr);
    EXPECT_EQ(read.ActiveView()->name, "Second");
}

TEST_F(ComponentTest, AnAssemblyIsSimplified) {
    using namespace spark3d::document;
    DocumentSession session;
    const auto plate = SavePlate(); // 30 x 20 x 10
    ASSERT_TRUE(session.AddFeature(Component(plate)).ok);
    ASSERT_TRUE(session.AddFeature(Component(plate, {0, 0, 10})).ok);
    AddBox(session, 1, 1, 1, {200, 0, 0});
    std::vector<std::string> bodies;
    for (const auto& body : session.ListBodies()) {
        bodies.push_back(body.id);
    }
    SimplifyOptions options;
    options.smallestPart = 5.0;
    const auto seen = BodiesSeenFromOutside(session, bodies);
    ASSERT_TRUE(seen.ok) << seen.error;
    const auto out = LeftOut(session, bodies, seen.value, options);
    EXPECT_EQ(out, (std::set<std::string>{bodies[2]}));
    const auto light = Simplify(session, bodies, out, options);
    ASSERT_TRUE(light.ok) << light.error;
    EXPECT_EQ(light.value.note, "");
    EXPECT_EQ(light.value.bodies, 2);
    EXPECT_EQ(light.value.facesBefore, 18);
    EXPECT_EQ(light.value.faces, 6); // One block
    EXPECT_EQ(session.ListBodies().size(), 3U);
    EXPECT_FALSE(Simplify(session, bodies, {bodies.begin(), bodies.end()}, options).ok);
}

TEST_F(ComponentTest, CopiesFollowAPatternInsideAPart) {
    // A plate with a hole that a circular pattern repeats around the origin
    const auto path = folder / "parts" / "flange.spark3d";
    const auto saveFlange = [&](int count) {
        DocumentSession part;
        const auto body = AddBox(part, 60, 60, 10, {-30, -30, 0});
        FeatureNode hole;
        hole.type = FeatureType::Hole;
        hole.targetBodyId = body;
        for (const auto& face : part.ListFaces(body)) {
            if (face.info.normal.z > 0.99) {
                hole.targetFaceId = face.id;
            }
        }
        hole.parameters = {{param::kDiameter, 4.0}, {param::kThroughAll, 1.0}, {param::kOffsetU, 20.0}};
        const auto drilled = part.AddFeature(hole);
        ASSERT_TRUE(drilled.ok) << drilled.error;
        FeatureNode around;
        around.type = FeatureType::PatternCircular;
        around.name = "Holes";
        around.targetBodyId = body;
        around.referenceFeatureIds = {drilled.affectedFeatureIds.at(0)};
        around.parameters = {{param::kCount, static_cast<double>(count)}, {param::kAngleDeg, 360.0}, {param::kAxis, 2.0}};
        const auto repeated = part.AddFeature(around);
        ASSERT_TRUE(repeated.ok) << repeated.error;
        Save(part, path);
    };
    saveFlange(4);
    const auto screw = folder / "parts" / "screw.spark3d";
    {
        DocumentSession part;
        AddBox(part, 2, 2, 2, {-1, -1, -1});
        Save(part, screw);
    }
    DocumentSession session;
    const auto flange = session.AddFeature(Component(path, {100, 0, 0}, {90, 0, 0})); // Its Z points along -Y now.
    ASSERT_TRUE(flange.ok) << flange.error;
    const auto patterns = session.ListFeatures()[0].component->patterns;
    ASSERT_EQ(patterns.size(), 1U);
    EXPECT_EQ(patterns[0].name, "Holes");
    EXPECT_EQ(patterns[0].places.size(), 3U);
    const auto one = session.AddFeature(Component(screw, {120, 0, 0}));
    ASSERT_TRUE(one.ok) << one.error;
    FeatureNode follow;
    follow.type = FeatureType::PatternFollow;
    follow.targetBodyId = one.affectedBodyIds.at(0);
    follow.toolBodyId = flange.affectedBodyIds.at(0);
    follow.sourceId = patterns[0].id;
    const auto added = session.AddFeature(follow);
    ASSERT_TRUE(added.ok) << added.error;
    const auto centers = [&]() {
        std::set<std::pair<int, int>> out; // X and Z
        for (const auto& body : session.ListBodies()) {
            const auto& box = body.bounds;
            if (box.max.x - box.min.x < 5.0) {
                out.insert({static_cast<int>(std::lround(0.5 * (box.max.x + box.min.x))), static_cast<int>(std::lround(0.5 * (box.max.z + box.min.z)))});
            }
        }
        return out;
    };
    EXPECT_EQ(centers(), (std::set<std::pair<int, int>>{{120, 0}, {80, 0}, {100, 20}, {100, -20}}));

    // The document keeps the link, and more holes bring more screws.
    Save(session, folder / "assembly.spark3d");
    DocumentSession opened;
    Open(opened, folder / "assembly.spark3d");
    EXPECT_EQ(opened.ListBodies().size(), 5U);
    saveFlange(6);
    auto changed = session.ListFeatures()[0];
    changed.component = library.Load(changed.componentFile);
    ASSERT_TRUE(session.UpdateFeature(changed).ok);
    EXPECT_EQ(session.ListBodies().size(), 7U);
}

TEST_F(ComponentTest, AStandardPartStaysInItsHole) {
    // Two holes in a row, 20 mm apart
    const auto path = folder / "parts" / "strip.spark3d";
    const auto saveStrip = [&](double y) {
        DocumentSession part;
        const auto body = AddBox(part, 60, 40, 10, {-30, -20, 0});
        FeatureNode hole;
        hole.type = FeatureType::Hole;
        hole.targetBodyId = body;
        for (const auto& face : part.ListFaces(body)) {
            if (face.info.normal.z > 0.99) {
                hole.targetFaceId = face.id;
            }
        }
        hole.parameters = {{param::kDiameter, 9.0}, {param::kThroughAll, 1.0}, {param::kOffsetU, y}};
        const auto drilled = part.AddFeature(hole);
        ASSERT_TRUE(drilled.ok) << drilled.error;
        FeatureNode row;
        row.type = FeatureType::PatternRectangular;
        row.targetBodyId = body;
        row.referenceFeatureIds = {drilled.affectedFeatureIds.at(0)};
        row.parameters = {{param::kCountX, 2.0}, {param::kCountY, 1.0}, {param::kSpacingX, 20.0}};
        const auto repeated = part.AddFeature(row);
        ASSERT_TRUE(repeated.ok) << repeated.error;
        Save(part, path);
    };
    for (const bool grounded : {true, false}) {
        for (const bool below : {false, true}) {
            SCOPED_TRACE(std::string(grounded ? "grounded" : "loose") + (below ? ", turned over" : ""));
            saveStrip(0.0);
            DocumentSession session;
            auto strip = Component(path);
            strip.parameters[param::kGrounded] = grounded ? 1.0 : 0.0;
            const auto plate = session.AddFeature(strip).affectedBodyIds.at(0);
            std::string rim;
            std::string wall;
            for (const auto& edge : session.ListEdges(plate)) {
                if (edge.info.radius > 0.0 && std::abs(edge.info.center.z - 10.0) < 1.0e-6 && std::abs(edge.info.center.x) < 1.0e-6) {
                    rim = edge.id;
                }
            }
            for (const auto& face : session.ListFaces(plate)) {
                if (face.info.surfaceType == spark3d::kernel::FaceSurfaceType::Cylinder && std::abs(face.info.centroid.x) < 1.0) {
                    wall = face.id;
                }
            }
            ASSERT_FALSE(rim.empty());
            ASSERT_FALSE(wall.empty());
            FeatureNode bolt;
            bolt.type = FeatureType::Component;
            bolt.componentFile = "library:iso-4017?size=M8&length=30";
            bolt.component = library.Load(bolt.componentFile);
            bolt.plane = spark3d::document::PlaceFromAngles({0, 0, 10}, {below ? 180.0 : 0.0, 0, 0});
            const auto screw = session.AddFeature(bolt).affectedBodyIds.at(0);
            const auto middle = [&](const std::string& body) {
                const auto box = session.GetBodyBoundingBox(body).value;
                return Vec3{0.5 * (box.min.x + box.max.x), 0.5 * (box.min.y + box.max.y), 0.5 * (box.min.z + box.max.z)};
            };
            const Vec3 before = middle(screw);
            EXPECT_FALSE(spark3d::document::HoldOnSeat(session, session.ListFaces(screw).front().id, plate)) << "not on a rim";
            const auto onWall = spark3d::document::HoldOnSeat(session, wall, screw);
            ASSERT_TRUE(onWall);
            EXPECT_EQ(onWall->toolFaceId, rim) << "the end where it sits";
            const auto hold = spark3d::document::HoldOnSeat(session, rim, screw);
            ASSERT_TRUE(hold);
            EXPECT_TRUE(spark3d::document::HoldsOnSeat(*hold, screw));
            EXPECT_FALSE(spark3d::document::HoldsOnSeat(*hold, plate));
            const auto held = session.AddFeature(*hold);
            ASSERT_TRUE(held.ok) << held.error;
            EXPECT_NEAR(middle(screw).z, before.z, 1.0e-3) << "it stays where it was put";
            FeatureNode follow;
            follow.type = FeatureType::PatternFollow;
            follow.targetBodyId = screw;
            follow.toolBodyId = plate;
            follow.sourceId = session.ListFeatures()[0].component->patterns.at(0).id;
            const auto copied = session.AddFeature(follow);
            ASSERT_TRUE(copied.ok) << copied.error;
            const auto copy = session.ListBodies().back().id;
            EXPECT_NEAR(middle(copy).x, 20.0, 1.0e-3);

            // The hole moves in the file of the part.
            saveStrip(7.0);
            auto changed = session.ListFeatures()[0];
            changed.component = library.Load(changed.componentFile);
            const auto updated = session.UpdateFeature(changed);
            ASSERT_TRUE(updated.ok) << updated.error;
            EXPECT_NEAR(middle(plate).y, 0.0, 1.0e-3) << "the plate stays";
            const double moved = middle(screw).y; // Which way U runs is up to the face.
            EXPECT_NEAR(std::abs(moved), 7.0, 1.0e-3);
            EXPECT_NEAR(middle(copy).y, moved, 1.0e-3);
            EXPECT_NEAR(middle(copy).x, 20.0, 1.0e-3);

            if (!grounded) { // The plate takes them along.
                const auto drag = session.DragComponent(plate, {0, 0, 0});
                ASSERT_TRUE(drag) << drag.error;
                ASSERT_TRUE(session.SetComponentPlaces(drag.value->To({50, 30, 0})).ok);
                const Vec3 now = middle(plate);
                EXPECT_GT(now.x, 20.0);
                EXPECT_NEAR(middle(screw).x, now.x, 1.0e-3);
                EXPECT_NEAR(middle(screw).y, now.y + moved, 1.0e-3);
                EXPECT_NEAR(middle(copy).x, now.x + 20.0, 1.0e-3);
            }
        }
    }
}

TEST_F(ComponentTest, SomePartsCanBeLeftOut) {
    const auto plate = SavePlate();
    const auto bolt = folder / "parts" / "bolt.spark3d";
    {
        DocumentSession part;
        AddBox(part, 5, 5, 20);
        Save(part, bolt);
    }
    const auto path = folder / "whole.spark3d";
    std::string plateId;
    std::string boltId;
    std::string patternId;
    const auto count = [](const auto& session, const std::string& name) {
        int all = 0;
        for (const auto& line : spark3d::document::BillOfMaterials(session, "Steel", "Steel", [](auto, auto) { return 1000.0; })) {
            all += line.name == name ? line.count : 0;
        }
        return all;
    };
    {
        DocumentSession session;
        const auto a = session.AddFeature(Component(plate));
        const auto b = session.AddFeature(Component(bolt, {0, 0, 10}));
        plateId = a.affectedFeatureIds.at(0);
        boltId = b.affectedFeatureIds.at(0);
        FeatureNode row;
        row.type = FeatureType::PatternRectangular;
        row.targetBodyId = b.affectedBodyIds.at(0);
        row.parameters = {{param::kCountX, 4}, {param::kCountY, 1}, {param::kSpacingX, 6}};
        const auto pattern = session.AddFeature(row);
        ASSERT_TRUE(pattern.ok) << pattern.error;
        patternId = pattern.affectedFeatureIds.at(0);
        ASSERT_EQ(session.ListBodies().size(), 5U);

        // Taking a part out takes along what needs it, and one undo brings all back.
        const auto out = session.SetPartsLoaded({boltId}, false, library);
        ASSERT_TRUE(out.ok) << out.error;
        EXPECT_TRUE(out.failedFeatureIds.empty());
        EXPECT_EQ(session.ListBodies().size(), 1U);
        EXPECT_EQ(session.GetFeature(patternId)->suppressedWith, boltId);
        EXPECT_EQ(count(session, "bolt"), 4);
        EXPECT_FALSE(session.SetPartsLoaded({boltId}, false, library).ok);
        ASSERT_TRUE(session.Undo().ok);
        EXPECT_EQ(session.ListBodies().size(), 5U);
        ASSERT_TRUE(session.Redo().ok);
        Save(session, path);

        // Bringing it back in the usual way works too.
        ASSERT_TRUE(session.SetSuppressed(boltId, false).ok);
        EXPECT_FALSE(session.GetFeature(boltId)->notLoaded);
        EXPECT_EQ(session.ListBodies().size(), 5U);
    }

    // The file opens whole, whatever was loaded when it was saved.
    DocumentSession whole;
    Open(whole, path);
    EXPECT_EQ(whole.ListBodies().size(), 5U);

    // Without the bolts, their file is not read. It may even be missing.
    fs::rename(bolt, folder / "away.spark3d");
    ComponentLibrary fresh;
    auto state = spark3d::document::LoadDocumentWithoutParts(path, fresh);
    ASSERT_TRUE(state.ok) << state.error;
    spark3d::document::LeaveOutParts(state.value, {boltId}, fresh);
    DocumentSession part;
    const auto loaded = part.LoadState(state.value);
    ASSERT_TRUE(loaded.ok) << loaded.error;
    EXPECT_EQ(part.ListBodies().size(), 1U);
    EXPECT_EQ(part.GetFeature(boltId)->component->name, "bolt");
    fs::rename(folder / "away.spark3d", bolt);
    const auto back = part.SetPartsLoaded({boltId}, true, fresh);
    ASSERT_TRUE(back.ok) << back.error;
    EXPECT_EQ(part.ListBodies().size(), 5U);
    EXPECT_FALSE(part.GetFeature(patternId)->suppressed);

    // The other way around: the plate stays out, and nothing depends on it.
    state = spark3d::document::LoadDocumentWithoutParts(path, fresh);
    spark3d::document::LeaveOutParts(state.value, {plateId}, fresh);
    ASSERT_TRUE(part.LoadState(state.value).ok);
    EXPECT_EQ(part.ListBodies().size(), 4U);
    EXPECT_EQ(count(part, "plate"), 1);
    EXPECT_TRUE(part.ReloadComponents(fresh).ok);
    EXPECT_TRUE(part.GetFeature(plateId)->notLoaded);
}

TEST_F(ComponentTest, VersionsForgetThatAPartIsNotLoaded) {
    DocumentSession session;
    const auto added = session.AddFeature(Component(SavePlate()));
    AddBox(session, 1, 1, 1);
    const std::string id = added.affectedFeatureIds.at(0);
    spark3d::document::ConfigurationTable table;
    table.features = {id};
    table.rows.resize(2);
    table.rows[0].name = "Full";
    table.rows[1].name = "Bare";
    table.rows[0].suppressed[id] = false;
    table.rows[1].suppressed[id] = true;
    table.active = "Full";
    const auto set = session.SetConfigurations(table);
    ASSERT_TRUE(set.ok) << set.error;
    ASSERT_TRUE(session.SetPartsLoaded({id}, false, library).ok);
    EXPECT_FALSE(session.Configurations().rows[0].suppressed.at(id));
    ASSERT_TRUE(session.ActivateConfiguration("Bare").ok);
    ASSERT_TRUE(session.SetPartsLoaded({id}, true, library).ok);
    EXPECT_TRUE(session.GetFeature(id)->suppressed); // This version does not have it.
    ASSERT_TRUE(session.ActivateConfiguration("Full").ok);
    EXPECT_FALSE(session.GetFeature(id)->suppressed);
}

} // namespace
