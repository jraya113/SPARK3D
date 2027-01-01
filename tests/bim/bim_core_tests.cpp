#include "spark3d/bim/addon_interface.hpp"
#include "spark3d/bim/ifc_document.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

using namespace spark3d::bim;

namespace {

IfcDocument BuildSampleOfficeBuilding() {
    IfcDocument doc("Spark Designer Sample Office");
    doc.AddLevel({"LVL_1", "Level 1", 0.0});
    doc.AddLevel({"LVL_2", "Level 2", 3.5});
    doc.AddGridLine({"A", {0, 0, 0}, {0, 12, 0}});
    doc.AddGridLine({"1", {0, 0, 0}, {12, 0, 0}});

    // Level 1 floor slab
    doc.AddElement({"SLAB_1", "Ground Slab", IfcElementType::Slab, IfcDiscipline::Structure,
                    "LVL_1", "", "Concrete C30", "SL-C30", BimPhase::Existing, {{0, 0, -0.2}, {12, 10, 0.0}}, {}});
    // Exterior wall hosting a window
    doc.AddElement({"WALL_1", "North Wall", IfcElementType::Wall, IfcDiscipline::Architecture,
                    "LVL_1", "", "CMU 200mm", "WT-CMU200", BimPhase::NewConstruction, {{0, 10, 0.0}, {12, 10.2, 3.5}}, {}});
    doc.AddElement({"WIN_1", "Window W1", IfcElementType::Window, IfcDiscipline::Architecture,
                    "LVL_1", "WALL_1", "Double Glazing", "WN-GLAZED", BimPhase::NewConstruction, {{4, 10, 1.0}, {6, 10.2, 2.4}}, {}});
    // Structural steel beam on Level 1 ceiling
    doc.AddElement({"BEAM_1", "Steel Beam W14x22", IfcElementType::Beam, IfcDiscipline::Structure,
                    "LVL_1", "", "Steel A992", "BM-W14X22", BimPhase::NewConstruction, {{0, 4.8, 3.0}, {12, 5.1, 3.4}}, {}});
    // Intentional clash: HVAC supply duct runs right through BEAM_1
    doc.AddElement({"DUCT_1", "Supply Duct 400x300", IfcElementType::Duct, IfcDiscipline::MEP,
                    "LVL_1", "", "Galvanized Steel", "DT-SUPPLY", BimPhase::NewConstruction, {{5.0, 4.5, 3.05}, {5.4, 6.0, 3.35}}, {}});
    // Clean MEP pipe on Level 2 with no clash
    doc.AddElement({"PIPE_1", "Chilled Water Pipe", IfcElementType::Pipe, IfcDiscipline::MEP,
                    "LVL_2", "", "Copper", "PP-CHW", BimPhase::NewConstruction, {{2.0, 2.0, 6.2}, {10.0, 2.1, 6.3}}, {}});
    return doc;
}

} // namespace

TEST(BimCoreTest, Ifc4StepRoundTripPreservesLevelsElementsAndBounds) {
    const auto doc = BuildSampleOfficeBuilding();
    const auto serialized = doc.SerializeIfc4();
    ASSERT_TRUE(serialized.ok);
    EXPECT_NE(serialized.value.find("ISO-10303-21;"), std::string::npos);
    EXPECT_NE(serialized.value.find("IFCBUILDINGSTOREY"), std::string::npos);
    EXPECT_NE(serialized.value.find("IFCBEAM"), std::string::npos);
    EXPECT_NE(serialized.value.find("IFCDUCTSEGMENT"), std::string::npos);

    const auto parsed = IfcDocument::ParseIfc4(serialized.value);
    ASSERT_TRUE(parsed.ok);
    EXPECT_EQ(parsed.value.ProjectName(), "Spark Designer Sample Office");
    ASSERT_EQ(parsed.value.Levels().size(), 2u);
    EXPECT_DOUBLE_EQ(parsed.value.Levels()[1].elevationMeters, 3.5);
    ASSERT_EQ(parsed.value.Elements().size(), 6u);

    const auto beam = parsed.value.FindElement("BEAM_1");
    ASSERT_TRUE(beam.has_value());
    EXPECT_EQ(beam->discipline, IfcDiscipline::Structure);
    EXPECT_EQ(beam->materialName, "Steel A992");
    EXPECT_NEAR(beam->bounds.SizeX(), 12.0, 1e-4);
    EXPECT_NEAR(beam->bounds.SizeZ(), 0.4, 1e-4);
}

TEST(BimCoreTest, LevelDisciplineAndSectionBoxFiltering) {
    const auto doc = BuildSampleOfficeBuilding();
    const auto lvl2 = doc.FilterElements("LVL_2");
    ASSERT_EQ(lvl2.size(), 1u);
    EXPECT_EQ(lvl2.front().globalId, "PIPE_1");

    const auto mep = doc.FilterElements(std::nullopt, IfcDiscipline::MEP);
    EXPECT_EQ(mep.size(), 2u);

    SectionBox3D box;
    box.enabled = true;
    box.bounds = {{4.5, 4.0, 2.8}, {6.0, 6.2, 3.6}};
    const auto cropped = doc.FilterElements(std::nullopt, std::nullopt, box);
    ASSERT_EQ(cropped.size(), 2u);
}

TEST(BimCoreTest, DetectsBeamDuctClashAndExportsBcfJson) {
    const auto doc = BuildSampleOfficeBuilding();
    const auto clashes = doc.DetectClashes(true, 0.0);
    ASSERT_EQ(clashes.size(), 1u);
    EXPECT_EQ(clashes[0].elementAGlobalId, "BEAM_1");
    EXPECT_EQ(clashes[0].elementBGlobalId, "DUCT_1");
    EXPECT_GT(clashes[0].penetrationDepthMeters, 0.25);

    const auto topics = doc.BuildBcfTopicsFromClashes(clashes);
    ASSERT_EQ(topics.size(), 1u);
    const auto outPath = std::filesystem::temp_directory_path() / "spark3d_bim_test_bcf.json";
    ASSERT_TRUE(IfcDocument::ExportBcfJson(topics, outPath).ok);
    std::ifstream ifs(outPath);
    ASSERT_TRUE(ifs.is_open());
    std::string content((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    ifs.close();
    EXPECT_NE(content.find("BCF-JSON/1.0"), std::string::npos);
    EXPECT_NE(content.find("BEAM_1"), std::string::npos);
    EXPECT_NE(content.find("DUCT_1"), std::string::npos);
    std::filesystem::remove(outPath);
}

TEST(BimCoreTest, GeneratesQuantityTakeOffScheduleAndAddonDescriptor) {
    const auto doc = BuildSampleOfficeBuilding();
    const auto rows = doc.BuildSchedule();
    EXPECT_EQ(rows.size(), 6u);

    bool foundSlab = false;
    for (const auto& r : rows) {
        if (r.type == IfcElementType::Slab) {
            foundSlab = true;
            EXPECT_NEAR(r.totalVolumeM3, 24.0, 1e-4);
            EXPECT_NEAR(r.totalFootprintM2, 120.0, 1e-4);
        }
    }
    EXPECT_TRUE(foundSlab);

    AddonDescriptor desc;
    EXPECT_EQ(desc.apiVersion, kBimAddonApiVersion);
    EXPECT_TRUE(desc.supportsWindows);
    EXPECT_TRUE(desc.supportsLinux);
    EXPECT_TRUE(desc.supportsAndroidTablet);
}
