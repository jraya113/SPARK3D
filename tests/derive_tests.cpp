// Versions of a placed part, and what a document takes over from another file.
#include "spark3d/document/bill_of_materials.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>

namespace {

namespace fs = std::filesystem;
namespace param = spark3d::document::param;
using spark3d::document::ComponentFileName;
using spark3d::document::ComponentLibrary;
using spark3d::document::ConfigurationTable;
using spark3d::document::DocumentSession;
using spark3d::document::FeatureNode;
using spark3d::document::FeatureType;

class DeriveTest : public ::testing::Test {
protected:
    void SetUp() override {
        const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
        folder = fs::temp_directory_path() / (std::string("spark3d_derive_") + test->name());
        fs::remove_all(folder);
        fs::create_directories(folder);
    }
    void TearDown() override { fs::remove_all(folder); }

    static FeatureNode Box(const std::string& length) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.name = "Block";
        f.parameters = {{param::kDx, 10}, {param::kDy, 20}, {param::kDz, 10}};
        f.formulas = {{param::kDx, length}};
        return f;
    }

    static FeatureNode Rectangle(double width) {
        using namespace spark3d::document;
        SketchData sketch;
        sketch.points = {{1, {0, 0}, false}, {2, {width, 0}, false}, {3, {width, 5}, false}, {4, {0, 5}, false}};
        for (int i = 0; i < 4; ++i) {
            sketch.curves.push_back({5 + i, spark3d::kernel::SketchCurveKind::Line, {i + 1, (i + 1) % 4 + 1}, 0.0, false, false, {}, {}});
        }
        sketch.nextId = 9;
        FeatureNode f;
        f.type = FeatureType::Sketch;
        f.name = "Outline";
        f.parameters = {{param::kPlane, 2}};
        f.sketch = std::make_shared<const SketchData>(sketch);
        return f;
    }

    /// A block with the parameter Length and the versions Short (30) and Long (60).
    static void MakeBlock(DocumentSession& part) {
        ASSERT_TRUE(part.SetGlobalParameter("Length", "30").ok);
        ASSERT_TRUE(part.AddFeature(Box("Length")).ok);
        ConfigurationTable table;
        table.parameters = {"Length"};
        table.properties = {"material"};
        table.rows = {{"Short", {{"Length", "30"}}, {}, {{"material", "Brass"}}}, {"Long", {{"Length", "60"}}, {}, {}}};
        table.active = "Short";
        const auto set = part.SetConfigurations(table);
        ASSERT_TRUE(set.ok) << set.error;
    }

    std::string Save(const DocumentSession& session, const char* name, const char* material = "Steel") const {
        auto state = session.ExportState();
        state.properties["material"] = material;
        const auto path = folder / name;
        const auto saved = spark3d::document::SaveDocument(state, path);
        EXPECT_TRUE(saved.ok) << saved.error;
        static int tick = 0; // Two saves can fall into one tick of the clock of the file system.
        fs::last_write_time(path, fs::last_write_time(path) + std::chrono::seconds(++tick));
        return ComponentFileName(path);
    }

    FeatureNode From(FeatureType type, const std::string& file, const std::string& source = {}) {
        FeatureNode f;
        f.type = type;
        f.componentFile = file;
        f.sourceId = source;
        f.component = library.Load(f);
        return f;
    }

    void Open(DocumentSession& session, const std::string& file) {
        const auto state = spark3d::document::LoadDocument(spark3d::document::ComponentPath(file), &library);
        ASSERT_TRUE(state.ok) << state.error;
        const auto loaded = session.LoadState(state.value);
        ASSERT_TRUE(loaded.ok) << loaded.error;
    }

    fs::path folder;
    ComponentLibrary library;
};

TEST_F(DeriveTest, EachVersionOfAPartIsPlacedOnItsOwn) {
    DocumentSession part;
    MakeBlock(part);
    const auto file = Save(part, "block.spark3d");
    DocumentSession session;
    auto small = From(FeatureType::Component, file);
    auto large = small;
    large.componentConfiguration = "Long";
    large.component = library.Load(large);
    ASSERT_TRUE(session.AddFeature(small).ok);
    ASSERT_TRUE(session.AddFeature(large).ok);
    EXPECT_NEAR(session.ListBodies()[0].volume, 6000, 1e-6);
    EXPECT_NEAR(session.ListBodies()[1].volume, 12000, 1e-6);
    EXPECT_EQ(large.component->configurations, (std::vector<std::string>{"Short", "Long"}));
    EXPECT_EQ(small.component->shownConfiguration, "Short");
    EXPECT_EQ(library.Load(large), large.component) << "each version is read once";

    // They are different parts, with the material of their version.
    const auto lines = spark3d::document::BillOfMaterials(session, "Generic", "Generic", [](const auto&, const auto*) { return 1000.0; });
    ASSERT_EQ(lines.size(), 2u);
    EXPECT_EQ(lines[0].name, "block (Short)");
    EXPECT_EQ(lines[0].material, "Brass");
    EXPECT_EQ(lines[1].material, "Steel") << "an empty cell means that of the document";

    const auto assembly = Save(session, "assembly.spark3d");
    DocumentSession reopened;
    Open(reopened, assembly);
    EXPECT_EQ(reopened.ListFeatures()[1].componentConfiguration, "Long");
    EXPECT_NEAR(reopened.ListBodies()[1].volume, 12000, 1e-6);

    // The file can go on to show another version without changing the assembly.
    ASSERT_TRUE(part.ActivateConfiguration("Long").ok);
    ASSERT_TRUE(part.SetParameter(part.ListFeatures()[0].id, param::kDy, 10).ok);
    Save(part, "block.spark3d");
    auto held = *reopened.GetFeature(reopened.ListFeatures()[0].id);
    held.componentConfiguration = "Short";
    held.component = library.Load(held);
    ASSERT_TRUE(reopened.UpdateFeature(held).ok);
    ASSERT_TRUE(reopened.ReloadComponents(library).ok);
    EXPECT_NEAR(reopened.ListBodies()[0].volume, 3000, 1e-6);
    EXPECT_NEAR(reopened.ListBodies()[1].volume, 6000, 1e-6);
}

TEST_F(DeriveTest, AVersionThatIsGoneIsNamed) {
    DocumentSession part;
    MakeBlock(part);
    auto f = From(FeatureType::Component, Save(part, "block.spark3d"));
    f.componentConfiguration = "Huge";
    f.component = library.Load(f);
    DocumentSession session;
    EXPECT_NE(session.AddFeature(f).error.find("has no version 'Huge'"), std::string::npos);
}

TEST_F(DeriveTest, AMaterialColumnGoesThroughASpreadsheet) {
    DocumentSession part;
    MakeBlock(part);
    const auto path = folder / "sizes.csv";
    ASSERT_TRUE(spark3d::document::WriteConfigurationSheet(part.Configurations(), part.ListFeatures(), path).ok);
    auto read = spark3d::document::ReadConfigurationSheet(path, part.ListFeatures());
    ASSERT_TRUE(read.ok) << read.error;
    read.value.active = "Short";
    EXPECT_EQ(read.value, part.Configurations());

    DocumentSession reopened;
    Open(reopened, Save(part, "block.spark3d"));
    EXPECT_EQ(reopened.Configurations(), part.Configurations());
}

TEST_F(DeriveTest, AnEmptyFileCanBePlacedAndFilledLater) {
    DocumentSession part;
    const auto file = Save(part, "new.spark3d");
    DocumentSession session;
    const auto added = session.AddFeature(From(FeatureType::Component, file));
    ASSERT_TRUE(added.ok) << added.error;
    EXPECT_TRUE(session.ListBodies().empty());
    ASSERT_TRUE(session.Rebuild().ok);
    ASSERT_TRUE(part.SetGlobalParameter("L", "30").ok);
    ASSERT_TRUE(part.AddFeature(Box("L")).ok);
    Save(part, "new.spark3d");
    const auto updated = session.ReloadComponents(library);
    ASSERT_TRUE(updated.ok) << updated.error;
    ASSERT_EQ(session.ListBodies().size(), 1u);
    EXPECT_EQ(session.ListBodies()[0].id, session.ListFeatures()[0].outputBodyId);
}

TEST_F(DeriveTest, ADerivedBodyFollowsItsFile) {
    DocumentSession part;
    MakeBlock(part);
    const auto file = Save(part, "block.spark3d");
    DocumentSession session;
    const auto added = session.AddFeature(From(FeatureType::Derive, file, "body_1"));
    ASSERT_TRUE(added.ok) << added.error;
    const auto body = added.affectedBodyIds.at(0);
    // It is a body like any other, so more can be done to it.
    std::string edge;
    for (const auto& e : session.ListEdges(body)) {
        if (e.info.bounds.SizeX() > 1.0) {
            edge = e.id;
        }
    }
    ASSERT_TRUE(session.FilletEdges(body, {edge}, 2.0).ok);
    const double rounded = 6000 - session.ListBodies()[0].volume;
    EXPECT_GT(rounded, 1.0);

    const auto saved = Save(session, "derived.spark3d");
    EXPECT_EQ(spark3d::document::ReadDocumentText(folder / "derived.spark3d").value.find(ComponentFileName(folder)), std::string::npos)
        << "the path of the folder is in the file";
    auto table = part.Configurations();
    table.rows[0].parameters["Length"] = "40";
    ASSERT_TRUE(part.SetConfigurations(table).ok);
    Save(part, "block.spark3d");
    DocumentSession reopened;
    Open(reopened, saved);
    EXPECT_EQ(reopened.ListFeatures()[1].error, "");
    EXPECT_NEAR(reopened.ListBodies()[0].volume, 8000 - rounded * 40.0 / 30.0, 1e-3) << "the fillet stays on its edge";
    ASSERT_TRUE(session.ReloadComponents(library).ok);
    EXPECT_NEAR(session.ListBodies()[0].volume, reopened.ListBodies()[0].volume, 1e-6);
}

TEST_F(DeriveTest, SketchesAndParametersFollowTheirFile) {
    DocumentSession part;
    MakeBlock(part);
    ASSERT_TRUE(part.AddFeature(Rectangle(10)).ok);
    const auto sketchId = part.ListFeatures().back().id;
    const auto file = Save(part, "block.spark3d");

    DocumentSession session;
    ASSERT_TRUE(session.SetGlobalParameter("Own", "1").ok);
    auto parameters = From(FeatureType::DerivedParameters, file);
    parameters.derivedParameters = {{"Own", "Length"}};
    EXPECT_NE(session.AddFeature(parameters).error.find("already a parameter"), std::string::npos);
    parameters.derivedParameters = {{"BlockLength", "Length"}};
    ASSERT_TRUE(session.AddFeatures({From(FeatureType::Sketch, file, sketchId), parameters}).ok);
    FeatureNode extrude;
    extrude.type = FeatureType::ExtrudeSketch;
    extrude.referenceFeatureId = session.ListFeatures()[0].id;
    extrude.parameters = {{param::kDistance, 1.0}};
    extrude.formulas = {{param::kDistance, "BlockLength / 3"}};
    const auto made = session.AddFeature(extrude);
    ASSERT_TRUE(made.ok) << made.error;
    EXPECT_NEAR(session.ListBodies()[0].volume, 10 * 5 * 10, 1e-6);

    EXPECT_NE(session.SetGlobalParameter("BlockLength", "5").error.find("comes from block"), std::string::npos);
    EXPECT_NE(session.RemoveGlobalParameter("BlockLength").error.find("comes from block"), std::string::npos);
    EXPECT_NE(session.SetSketch(session.ListFeatures()[0].id, {}).error.find("another file"), std::string::npos);
    ASSERT_TRUE(session.RenameGlobalParameter("BlockLength", "L").ok);

    ASSERT_TRUE(part.ActivateConfiguration("Long").ok);
    ASSERT_TRUE(part.SetSketch(sketchId, *Rectangle(20).sketch).ok);
    Save(part, "block.spark3d");
    const auto updated = session.ReloadComponents(library);
    ASSERT_TRUE(updated.ok) << updated.error;
    EXPECT_EQ(session.GetGlobalParameterValue("L"), 60.0);
    EXPECT_NEAR(session.ListBodies()[0].volume, 20 * 5 * 20, 1e-6);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(session.ListBodies()[0].volume, 500, 1e-6);

    // Without the link, the parameter is an ordinary one.
    ASSERT_TRUE(session.RemoveFeature(session.ListFeatures()[1].id).ok);
    EXPECT_TRUE(session.SetGlobalParameter("L", "6").ok);
}

TEST_F(DeriveTest, WhatIsGoneInTheFileKeepsItsLastState) {
    DocumentSession part;
    MakeBlock(part);
    ASSERT_TRUE(part.AddFeature(Rectangle(10)).ok);
    const auto sketchId = part.ListFeatures().back().id;
    const auto file = Save(part, "block.spark3d");
    DocumentSession session;
    ASSERT_TRUE(session.AddFeatures({From(FeatureType::Sketch, file, sketchId), From(FeatureType::Derive, file, "body_1")}).ok);
    const auto saved = Save(session, "user.spark3d");
    ASSERT_TRUE(part.RemoveFeature(sketchId).ok);
    Save(part, "block.spark3d");
    ASSERT_TRUE(session.ReloadComponents(library).ok);
    EXPECT_NE(session.ListFeatures()[0].error.find("no longer has this sketch"), std::string::npos);
    EXPECT_EQ(session.ListFeatures()[1].error, "");

    fs::remove(folder / "block.spark3d");
    DocumentSession reopened;
    Open(reopened, saved);
    EXPECT_NE(reopened.ListFeatures()[1].error.find("was not found"), std::string::npos) << reopened.ListFeatures()[1].error;
}

TEST_F(DeriveTest, AFileCannotDeriveFromItself) {
    DocumentSession part;
    MakeBlock(part);
    const auto file = Save(part, "block.spark3d");
    DocumentSession second;
    ASSERT_TRUE(second.AddFeature(From(FeatureType::Derive, file, "body_1")).ok);
    const auto derived = Save(second, "derived.spark3d");
    EXPECT_TRUE(spark3d::document::UsesFile(*library.Load(derived), folder / "block.spark3d"));

    // Even when someone builds a circle by hand, reading it ends.
    ASSERT_TRUE(part.AddFeature(From(FeatureType::Derive, derived, "body_1")).ok);
    Save(part, "block.spark3d");
    ComponentLibrary fresh;
    const auto loaded = fresh.Load(file);
    EXPECT_EQ(loaded->bodies.size(), 1u);
}

} // namespace
