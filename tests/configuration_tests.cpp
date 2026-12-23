// Several versions of one part in a table.
#include "spark3d/document/configuration_table.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/project_properties.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>

namespace {

using namespace spark3d::document;

/// A block of Width x 20 x 10 with a hole of 6 mm.
class ConfigurationTest : public ::testing::Test {
protected:
    ConfigurationTest() {
        EXPECT_TRUE(session.SetGlobalParameters({{"Width", "40"}, {"Half", "Width / 2"}, {"Other", "3"}}).ok);
        FeatureNode block;
        block.type = FeatureType::Box;
        block.name = "Block1";
        block.parameters = {{"dx", 40.0}, {"dy", 20.0}, {"dz", 10.0}};
        block.formulas = {{"dx", "Width"}};
        const auto made = session.AddFeature(block);
        EXPECT_TRUE(made.ok) << made.error;
        body = made.affectedBodyIds.at(0);
        box = made.affectedFeatureIds.at(0);
        FeatureNode drill;
        drill.type = FeatureType::Hole;
        drill.name = "Hole1";
        drill.targetBodyId = body;
        for (const auto& face : session.ListFaces(body)) {
            if (face.info.normal.z > 0.9) {
                drill.targetFaceId = face.id;
            }
        }
        drill.origin = {10.0, 10.0, 10.0};
        drill.parameters = {{param::kDiameter, 6.0}, {param::kDepth, 10.0}};
        const auto drilled = session.AddFeature(drill);
        EXPECT_TRUE(drilled.ok) << drilled.error;
        hole = drilled.affectedFeatureIds.at(0);
    }

    ConfigurationTable Sizes() const {
        ConfigurationTable table;
        table.parameters = {"Width"};
        table.features = {hole};
        table.rows = {{"Small", {{"Width", "40"}}, {{hole, false}}}, {"Large", {{"Width", "100"}}, {{hole, true}}}};
        table.active = "Small";
        return table;
    }

    double Volume() const { return session.GetBodyVolume(body).value; }
    static constexpr double kHole = 282.743338823;

    DocumentSession session;
    std::string body;
    std::string box;
    std::string hole;
};

} // namespace

TEST_F(ConfigurationTest, ShowsTheChosenVersionInOneUndoStep) {
    ASSERT_TRUE(session.SetConfigurations(Sizes()).ok);
    EXPECT_NEAR(Volume(), 8000.0 - kHole, 1e-3);
    const auto changed = session.ActivateConfiguration("Large");
    ASSERT_TRUE(changed.ok) << changed.error;
    EXPECT_NEAR(Volume(), 20000.0, 1e-3);
    EXPECT_EQ(session.Configurations().active, "Large");
    EXPECT_TRUE(session.GetFeature(hole)->suppressed);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(Volume(), 8000.0 - kHole, 1e-3);
    EXPECT_EQ(session.Configurations().active, "Small");
    ASSERT_TRUE(session.Redo().ok);
    ASSERT_TRUE(session.ActivateConfiguration("Small").ok);
    EXPECT_NEAR(Volume(), 8000.0 - kHole, 1e-3);
    EXPECT_FALSE(session.ActivateConfiguration("Huge").ok);
}

TEST_F(ConfigurationTest, KeepsChangesInTheRowOfTheActiveOne) {
    ASSERT_TRUE(session.SetConfigurations(Sizes()).ok);
    ASSERT_TRUE(session.SetGlobalParameter("Width", "50").ok);
    ASSERT_TRUE(session.SetGlobalParameter("Other", "9").ok);
    ASSERT_TRUE(session.SetSuppressed(hole, true).ok);
    auto table = session.Configurations();
    EXPECT_EQ(table.Find("Small")->parameters.at("Width"), "50");
    EXPECT_TRUE(table.Find("Small")->suppressed.at(hole));
    EXPECT_EQ(table.Find("Large")->parameters.at("Width"), "100");
    ASSERT_TRUE(session.ActivateConfiguration("Large").ok);
    EXPECT_EQ(session.GetGlobalParameterValue("Other"), 9.0) << "it is no column, so it is the same everywhere";
    // Renaming and deleting reach every row.
    ASSERT_TRUE(session.RenameGlobalParameter("Width", "Length").ok);
    table = session.Configurations();
    EXPECT_EQ(table.parameters, std::vector<std::string>{"Length"});
    EXPECT_EQ(table.Find("Small")->parameters.at("Length"), "50");
    ASSERT_TRUE(session.RemoveFeature(hole).ok);
    EXPECT_TRUE(session.Configurations().features.empty());
    EXPECT_TRUE(session.Configurations().Find("Small")->suppressed.empty());
}

TEST_F(ConfigurationTest, TakesAlongWhatNeedsASuppressedFeature) {
    FeatureNode copies;
    copies.type = FeatureType::PatternRectangular;
    copies.name = "Pattern1";
    copies.targetBodyId = body;
    copies.referenceFeatureIds = {hole};
    copies.parameters = {{param::kCountX, 2.0}, {param::kSpacingX, 10.0}, {param::kCountY, 1.0}, {param::kSpacingY, 10.0}};
    const auto added = session.AddFeature(copies);
    ASSERT_TRUE(added.ok) << added.error;
    const std::string pattern = added.affectedFeatureIds.at(0);
    const double before = Volume();
    ASSERT_TRUE(session.SetConfigurations(Sizes()).ok);
    const auto changed = session.ActivateConfiguration("Large");
    ASSERT_TRUE(changed.ok) << changed.error;
    EXPECT_TRUE(session.GetFeature(pattern)->suppressed);
    ASSERT_TRUE(session.ActivateConfiguration("Small").ok);
    EXPECT_FALSE(session.GetFeature(pattern)->suppressed);
    EXPECT_NEAR(Volume(), before, 1e-6);
}

TEST_F(ConfigurationTest, RefusesTablesThatCannotWork) {
    const auto refuse = [&](const ConfigurationTable& table, const char* part) {
        const auto result = session.SetConfigurations(table);
        EXPECT_FALSE(result.ok);
        EXPECT_NE(result.error.find(part), std::string::npos) << result.error;
        EXPECT_TRUE(session.Configurations().rows.empty());
    };
    auto table = Sizes();
    table.rows[1].name = "small";
    refuse(table, "Two configurations");
    table = Sizes();
    table.rows[1].name.clear();
    refuse(table, "needs a name");
    table = Sizes();
    table.parameters = {"Depth"};
    refuse(table, "no parameter 'Depth'");
    table = Sizes();
    table.rows[1].parameters["Width"] = "Half * 2";
    refuse(table, "Large: ");
    // A row that gives an impossible part is refused when it is used, and the model stays.
    table = Sizes();
    table.rows[1].parameters["Width"] = "-5";
    ASSERT_TRUE(session.SetConfigurations(table).ok);
    const auto result = session.ActivateConfiguration("Large");
    EXPECT_FALSE(result.ok);
    EXPECT_NE(result.error.find("Large"), std::string::npos) << result.error;
    EXPECT_EQ(session.Configurations().active, "Small");
    EXPECT_NEAR(Volume(), 8000.0 - kHole, 1e-3);
}

TEST_F(ConfigurationTest, IsSavedWithTheDocument) {
    ASSERT_TRUE(session.SetConfigurations(Sizes()).ok);
    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto state = ParseDocument(text.value);
    ASSERT_TRUE(state) << state.error;
    DocumentSession other;
    ASSERT_TRUE(other.LoadState(state.value).ok);
    EXPECT_EQ(other.Configurations(), session.Configurations());
    ASSERT_TRUE(other.ActivateConfiguration("Large").ok);
    EXPECT_NEAR(other.GetBodyVolume(body).value, 20000.0, 1e-3);
}

TEST_F(ConfigurationTest, ACopyLeavesTheDocumentAlone) {
    ASSERT_TRUE(session.SetConfigurations(Sizes()).ok);
    const auto copy = session.Copy();
    EXPECT_FALSE(copy->CanUndo());
    ASSERT_TRUE(copy->ActivateConfiguration("Large").ok);
    EXPECT_NEAR(copy->GetBodyVolume(body).value, 20000.0, 1e-3);
    EXPECT_NEAR(Volume(), 8000.0 - kHole, 1e-3);
    EXPECT_EQ(session.Configurations().active, "Small");
}

TEST_F(ConfigurationTest, ReadsASheet) {
    const auto features = session.ListFeatures();
    const auto read = [&](std::string_view csv) { return ConfigurationsFromSheet(ReadCsv(csv).value, features); };
    const auto table = read("Size,Width [in],Half,Include Hole1\nSmall,2,,yes\n# remark\nLarge,4,Width / 4,No\n");
    ASSERT_TRUE(table) << table.error;
    EXPECT_EQ(table.value.parameters, (std::vector<std::string>{"Width", "Half"}));
    EXPECT_EQ(table.value.features, std::vector<std::string>{hole});
    ASSERT_EQ(table.value.rows.size(), 2u);
    EXPECT_EQ(table.value.rows[0].parameters.at("Width"), "50.8");
    EXPECT_FALSE(table.value.rows[0].parameters.contains("Half"));
    EXPECT_TRUE(table.value.rows[1].suppressed.at(hole));
    ASSERT_TRUE(session.SetConfigurations(table.value).ok);
    EXPECT_EQ(session.Configurations().rows[0].parameters.at("Half"), "Width / 2") << "an empty cell keeps the value";
    EXPECT_NE(read("Size,Include Hole9\nA,yes\n").error.find("no feature 'Hole9'"), std::string::npos);
    EXPECT_NE(read("Size,Include Hole1\nA,maybe\n").error.find("Row 2"), std::string::npos);
    EXPECT_NE(read("Size,Width\n").error.find("no configurations"), std::string::npos);
    EXPECT_NE(read("Size,Width\n,4\n").error.find("Row 2"), std::string::npos);
}

TEST_F(ConfigurationTest, ReadsBackWhatItWrote) {
    ASSERT_TRUE(session.SetConfigurations(Sizes()).ok);
    const auto folder = std::filesystem::path(::testing::TempDir()) / "configuration_sheet";
    std::filesystem::create_directories(folder);
    std::vector<const char*> names{"sizes.csv"};
    if (CanUseExcelFiles()) {
        names.push_back("sizes.xlsx");
    }
    for (const auto* name : names) {
        const auto written = WriteConfigurationSheet(session.Configurations(), session.ListFeatures(), folder / name);
        ASSERT_TRUE(written) << written.error;
        auto table = ReadConfigurationSheet(folder / name, session.ListFeatures());
        ASSERT_TRUE(table) << table.error;
        table.value.active = "Small";
        EXPECT_EQ(table.value, session.Configurations()) << name;
    }
    std::filesystem::remove_all(folder);
}

TEST_F(ConfigurationTest, EachVersionHasItsOwnPartNumber) {
    ProjectProperties all;
    all.partNumber = "A-1";
    all.vendor = "Acme";
    all.description = "=Plate <Width>, <Part Number>";
    ASSERT_TRUE(StoreProjectProperties(session, all).ok);
    auto table = Sizes();
    table.properties = {"Part Number", "Coating"};
    table.rows[1].properties = {{"Part Number", "A-2"}, {"Coating", "Zinc"}};
    const auto set = session.SetConfigurations(table);
    ASSERT_TRUE(set.ok) << set.error;
    EXPECT_EQ(TextOf(PropertiesOf(session), "Part Number"), "A-1") << "an empty cell takes what the document has";
    ASSERT_TRUE(session.ActivateConfiguration("Large").ok);
    EXPECT_EQ(TextOf(PropertiesOf(session), "Description"), "Plate 100, A-2");
    EXPECT_EQ(TextOf(PropertiesOf(session), "Coating"), "Zinc");
    EXPECT_EQ(TextOf(PropertiesOf(session), "Vendor"), "Acme");

    const auto file = std::filesystem::temp_directory_path() / "spark3d_family_numbers.spark3d";
    ASSERT_TRUE(SaveDocument(session.ExportState(), file));
    ComponentLibrary library;
    EXPECT_EQ(TextOf(PropertiesOf(*library.Load(ComponentFileName(file), "Small")), "Part Number"), "A-1");
    const auto large = library.Load(ComponentFileName(file), "Large");
    EXPECT_EQ(TextOf(PropertiesOf(*large), "Part Number"), "A-2");
    EXPECT_FALSE(large->hasVersionLook);
    std::filesystem::remove(file);

    table.properties = {"Coating", "coating"};
    EXPECT_FALSE(session.SetConfigurations(table).ok);
}

TEST_F(ConfigurationTest, AnAssemblyIsAFamilyOfItsPartsVersions) {
    const auto folder = std::filesystem::temp_directory_path() / "spark3d_assembly_family";
    std::filesystem::create_directories(folder);
    ASSERT_TRUE(session.SetConfigurations(Sizes()).ok);
    ASSERT_TRUE(SaveDocument(session.ExportState(), folder / "block.spark3d"));

    ComponentLibrary library;
    DocumentSession whole;
    FeatureNode part;
    part.type = FeatureType::Component;
    part.name = "block:1";
    part.componentFile = ComponentFileName(folder / "block.spark3d");
    part.component = library.Load(part);
    const auto placed = whole.AddFeature(part);
    ASSERT_TRUE(placed.ok) << placed.error;
    const auto id = placed.affectedFeatureIds.at(0);
    const auto volume = [&]() { return whole.ListBodies().at(0).volume; };

    ConfigurationTable table;
    table.components = {id};
    table.rows = {{"Short", {}, {}, {}, {{id, "Small"}}}, {"Long", {}, {}, {}, {{id, "Large"}}}, {"Wrong", {}, {}, {}, {{id, "Huge"}}}};
    ASSERT_TRUE(whole.SetConfigurations(table).ok);
    EXPECT_NEAR(volume(), 8000.0 - kHole, 1e-3);
    ASSERT_TRUE(whole.ActivateConfiguration("Long").ok);
    EXPECT_NEAR(volume(), 20000.0, 1e-3);
    EXPECT_FALSE(whole.ActivateConfiguration("Wrong").ok);
    EXPECT_NEAR(volume(), 20000.0, 1e-3);

    // Another version for the placed part goes into the row that is shown.
    auto changed = *whole.GetFeature(id);
    changed.componentConfiguration = "Small";
    changed.component = library.Load(changed);
    ASSERT_TRUE(whole.UpdateFeature(changed).ok);
    EXPECT_EQ(whole.Configurations().Find("Long")->versions.at(id), "Small");
    ASSERT_TRUE(whole.Undo().ok);

    // The assembly is placed in another one, in either version.
    ASSERT_TRUE(SaveDocument(whole.ExportState(), folder / "whole.spark3d"));
    const auto file = ComponentFileName(folder / "whole.spark3d");
    EXPECT_NEAR(library.Load(file, "Short")->ownVolume + library.Load(file, "Short")->children.at(0).part->ownVolume, 8000.0 - kHole, 1e-3);
    EXPECT_EQ(library.Load(file)->shownConfiguration, "Long");

    ASSERT_TRUE(whole.RemoveFeature(id).ok);
    EXPECT_TRUE(whole.Configurations().components.empty());
    std::filesystem::remove_all(folder);
}

TEST_F(ConfigurationTest, NumbersAndVersionsAreInTheSheet) {
    SheetCells cells;
    cells.rows = {{"Size", "Width", "Property Part Number", "Version Block1"}, {"Small", "40", "A-1", "Thin"}};
    const auto table = ConfigurationsFromSheet(cells, session.ListFeatures());
    ASSERT_TRUE(table) << table.error;
    EXPECT_EQ(table.value.properties, std::vector<std::string>{"Part Number"});
    EXPECT_EQ(table.value.components, std::vector<std::string>{box});
    EXPECT_EQ(table.value.rows[0].properties.at("Part Number"), "A-1");
    EXPECT_EQ(table.value.rows[0].versions.at(box), "Thin");
    EXPECT_FALSE(session.SetConfigurations(table.value).ok) << "the block comes from no file";
}
