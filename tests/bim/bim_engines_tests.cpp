// The building tools with the real geometry, sketch, drawing and simulation engines.
#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/dxf_exporter.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/bim/sheet_composer.hpp"
#include "spark3d/bim/steel_sections.hpp"
#include "spark3d/bim_engines/bim_engines.hpp"
#include "spark3d/bim_engines/building_files.hpp"
#include "spark3d/bim_engines/cutting_plan.hpp"
#include "spark3d/bim_engines/part_shapes.hpp"
#include "spark3d/bim_engines/profile_catalog.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/process/dwg_converter.hpp"
#include "spark3d/process/temporary_folder.hpp"
#include "spark3d/simulation/run_study.hpp"

#include <BRepCheck_Analyzer.hxx>
#include <TopExp_Explorer.hxx>
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <fstream>
#include <functional>
#include <string>
#include <vector>

namespace {

using namespace spark3d::bim;
namespace engines = spark3d::bim_engines;

IfcElement Box(const std::string& id, IfcElementType type, const Aabb3& bounds, IfcDiscipline discipline = IfcDiscipline::Architecture) {
    IfcElement out;
    out.globalId = id;
    out.name = id;
    out.type = type;
    out.discipline = discipline;
    out.levelGlobalId = "LVL_1";
    out.bounds = bounds;
    return out;
}

/// Two walls that meet in a corner, 20 cm and 10 cm thick, and an axis
IfcDocument SmallPlan() {
    IfcDocument doc;
    doc.AddLevel({"LVL_1", "Ground floor", 0.0});
    doc.AddElement(Box("LONG", IfcElementType::Wall, {{0.0, 0.0, 0.0}, {6.0, 0.2, 3.0}}));
    doc.AddElement(Box("SHORT", IfcElementType::Wall, {{0.0, 0.2, 0.0}, {0.1, 4.0, 3.0}}));
    doc.AddGridLine({"1", {0.0, -1.0, 0.0}, {0.0, 5.0, 0.0}});
    return doc;
}

std::vector<IfcElement> WallsOf(const IfcDocument& doc) {
    std::vector<IfcElement> out;
    for (const auto& element : doc.Elements()) {
        if (element.type == IfcElementType::Wall) {
            out.push_back(element);
        }
    }
    return out;
}

void ExpectSmallPlan(const IfcDocument& doc) {
    auto walls = WallsOf(doc);
    ASSERT_EQ(walls.size(), 2U);
    std::sort(walls.begin(), walls.end(), [](const auto& a, const auto& b) { return a.bounds.SizeX() > b.bounds.SizeX(); });
    EXPECT_NEAR(walls[0].bounds.SizeX(), 6.0, 1e-3);
    EXPECT_NEAR(walls[0].bounds.SizeY(), 0.2, 1e-3);
    EXPECT_NEAR(walls[0].bounds.min.y, 0.0, 1e-3);
    EXPECT_NEAR(walls[1].bounds.SizeX(), 0.1, 1e-3);
    EXPECT_NEAR(walls[1].bounds.SizeY(), 3.8, 1e-3);
    EXPECT_NEAR(walls[1].bounds.min.x, 0.0, 1e-3);
}

double VolumeOf(const RenderMeshNode& node) {
    double sum = 0.0;
    for (std::size_t i = 0; i + 2 < node.indices.size(); i += 3) {
        const auto& a = node.vertices[node.indices[i]].position;
        const auto& b = node.vertices[node.indices[i + 1]].position;
        const auto& c = node.vertices[node.indices[i + 2]].position;
        sum += a.x * (b.y * c.z - b.z * c.y) + a.y * (b.z * c.x - b.x * c.z) + a.z * (b.x * c.y - b.y * c.x);
    }
    return sum / 6.0;
}

TEST(BimEngines, ReadsTheWallsOfADxfPlan) {
    const spark3d::process::TemporaryFolder folder("spark3d_bim_test_");
    const auto file = folder.Path() / "plan.dxf";
    const auto dxf = DxfExporter::ExportFloorPlanDxf(SmallPlan(), "LVL_1");
    ASSERT_TRUE(dxf) << dxf.error;
    ASSERT_TRUE(DxfExporter::WriteDxfFile(dxf.value, file));

    IfcDocument read;
    const auto added = engines::MakeCadBridge()->ImportDwgOrDxf(read, file);
    ASSERT_TRUE(added) << added.error;
    EXPECT_EQ(added.value, 3U);
    ExpectSmallPlan(read);
    EXPECT_EQ(read.GridLines().size(), 1U);

    // A second plan does not replace the first one
    ASSERT_TRUE(engines::MakeCadBridge()->ImportDwgOrDxf(read, file));
    EXPECT_EQ(WallsOf(read).size(), 4U);
}

#ifdef SPARK3D_DWG_PROGRAM
TEST(BimEngines, ReadsTheWallsOfADwgPlan) {
    const spark3d::process::TemporaryFolder folder("spark3d_bim_test_");
    // Two lines 24 cm apart, in millimeters
    spark3d::io::Drawing2D drawing;
    drawing.visibleSharp = {{{{0.0, 0.0}, {5000.0, 0.0}}, false}, {{{0.0, 240.0}, {5000.0, 240.0}}, false}};
    drawing.maxPt = {5000.0, 240.0};
    ASSERT_TRUE(spark3d::io::IoPipeline::ExportDrawingDxf(drawing, folder.Path() / "a.dxf"));
    ASSERT_EQ(spark3d::process::RunDxf2Dwg(SPARK3D_DWG_PROGRAM, folder.Path() / "a.dxf", folder.Path() / "a.dwg", std::chrono::minutes(1)), "");

    IfcDocument read;
    const auto added = engines::MakeCadBridge(SPARK3D_DWG_PROGRAM)->ImportDwgOrDxf(read, folder.Path() / "a.dwg");
    ASSERT_TRUE(added) << added.error;
    const auto walls = WallsOf(read);
    ASSERT_EQ(walls.size(), 1U);
    EXPECT_NEAR(walls[0].bounds.SizeX(), 5.0, 1e-3);
    EXPECT_NEAR(walls[0].bounds.SizeY(), 0.24, 1e-3);
}
#endif

TEST(BimEngines, SaysWhatIsWrongWithAPlan) {
    const spark3d::process::TemporaryFolder folder("spark3d_bim_test_");
    IfcDocument doc;
    EXPECT_FALSE(engines::MakeCadBridge()->ImportDwgOrDxf(doc, folder.Path() / "missing.dxf"));
    std::ofstream(folder.Path() / "plan.dwg") << "AC1015";
    const auto dwg = engines::MakeCadBridge("no-such-program")->ImportDwgOrDxf(doc, folder.Path() / "plan.dwg");
    EXPECT_FALSE(dwg);
    EXPECT_NE(dwg.error.find("as DXF"), std::string::npos) << dwg.error;
    const auto file = folder.Path() / "empty.dxf";
    std::ofstream(file) << "0\nSECTION\n2\nENTITIES\n0\nLINE\n8\n0\n10\n0\n20\n0\n11\n5\n21\n0\n0\nENDSEC\n0\nEOF\n";
    const auto added = engines::MakeCadBridge()->ImportDwgOrDxf(doc, file);
    EXPECT_FALSE(added);
    EXPECT_NE(added.error.find("no walls"), std::string::npos) << added.error;
}

TEST(BimEngines, WritesEverySheetAsLinesInAPdf) {
    const spark3d::process::TemporaryFolder folder("spark3d_bim_test_");
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    std::vector<std::string> numbers;
    for (const auto& sheet : SheetComposer::AllSheets()) {
        numbers.push_back(sheet.number);
    }
    const auto file = folder.Path() / "sheets.pdf";
    const auto written = engines::MakeCadBridge()->ExportRichPdf(doc, numbers, file);
    ASSERT_TRUE(written) << written.error;

    using spark3d::io::IoPipeline;
    const auto pages = IoPipeline::CountPdfPages(file);
    ASSERT_TRUE(pages) << pages.error;
    EXPECT_EQ(pages.value, static_cast<int>(numbers.size()));
    // The third page is A101. Its lines are lines in the file, and no picture
    const auto plan = IoPipeline::ImportPdf(file, 3);
    ASSERT_TRUE(plan) << plan.error;
    EXPECT_GT(plan.value.segments.size() + plan.value.polylines.size(), 100U);

    EXPECT_FALSE(engines::MakeCadBridge()->ExportRichPdf(doc, {"X999"}, folder.Path() / "none.pdf"));
    EXPECT_FALSE(engines::MakeCadBridge()->ExportRichPdf(doc, {}, folder.Path() / "none.pdf"));
}

TEST(BimEngines, SavesABuildingInEveryFormat) {
    const spark3d::process::TemporaryFolder folder("spark3d_bim_test_");
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    for (const auto& format : engines::BuildingFormats()) {
        const auto file = folder.Path() / ("office" + format.extension);
        const auto saved = engines::SaveBuilding(doc, file);
        ASSERT_TRUE(saved) << format.extension << ": " << saved.error;
        EXPECT_GT(std::filesystem::file_size(file), 1000U) << format.extension;
    }
    const auto read = engines::OpenBuilding(folder.Path() / "office.ifc");
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.Elements().size(), doc.Elements().size());
    EXPECT_FALSE(engines::SaveBuilding(doc, folder.Path() / "office.docx"));
}

TEST(BimEngines, OpensABuildingWithAnyLettersInItsName) {
    // Windows can't turn all of these letters into its old character sets.
    const spark3d::process::TemporaryFolder folder("spark3d_bim_test_");
    const auto file = folder.Path() / u8"B\u00fcro \u6771\u4eac.ifc";
    const auto doc = BimViewerSession::BuildDemoOfficeBuilding();
    ASSERT_TRUE(engines::SaveBuilding(doc, file));
    const auto read = engines::OpenBuilding(file);
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.Elements().size(), doc.Elements().size());
}

TEST(BimEngines, AStepFileHasExactSolids) {
    // A house shaped like an L with a slanted wall, a window in it, and a floor with the same outline
    auto doc = spark3d::bim::EmptyBuilding("House", 1);
    const auto level = doc.Levels()[0].globalId;
    const std::vector<spark3d::bim::Vec3> corners{{0, 0, 0}, {8, 0, 0}, {8, 4, 0}, {5, 7, 0}, {5, 9, 0}, {0, 9, 0}};
    double walls = 0.0;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const auto& to = corners[(i + 1) % corners.size()];
        ASSERT_TRUE(BimAuthoring::AddWallBetween(doc, "W" + std::to_string(i), "Wall", level, corners[i], to, 0.2, 2.8, "Brick").ok);
        walls += std::hypot(to.x - corners[i].x, to.y - corners[i].y) * 0.2 * 2.8;
    }
    ASSERT_TRUE(BimAuthoring::AddHostedOpening(doc, "W2", "O", "Window", IfcElementType::Window, 1.0, 0.9, 1.2, 1.2).ok);
    ASSERT_TRUE(BimAuthoring::AddOutline(doc, "F", "Floor", level, IfcElementType::Slab, {corners}, 0.25).ok);
    spark3d::bim::UpdateShapes(doc);

    const spark3d::process::TemporaryFolder folder("spark3d_bim_test_");
    const auto saved = engines::SaveBuilding(doc, folder.Path() / "house.step");
    ASSERT_TRUE(saved) << saved.error;
    const auto read = spark3d::io::IoPipeline::ImportStep(folder.Path() / "house.step");
    ASSERT_TRUE(read) << read.error;
    double volume = 0.0;
    int faces = 0;
    const std::function<void(const spark3d::io::AssemblyNode&)> look = [&](const auto& node) {
        if (node.children.empty()) {
            const auto one = spark3d::kernel::KernelAdapter::ComputeVolume(node.shape);
            ASSERT_TRUE(one) << node.name;
            volume += one.value / 1e9;
            for (TopExp_Explorer at(spark3d::kernel::OcctShape(node.shape), TopAbs_FACE); at.More(); at.Next()) {
                ++faces;
            }
            EXPECT_TRUE(BRepCheck_Analyzer(spark3d::kernel::OcctShape(node.shape)).IsValid()) << node.name;
        }
        for (const auto& child : node.children) {
            look(child);
        }
    };
    for (const auto& root : read.value.roots) {
        look(root);
    }
    // The outline is 8 x 9 m without a corner of 3 x 5 m, but with a triangle of 3 x 3 m in it. The window fills its hole.
    const double floor = (72.0 - 15.0 + 4.5) * 0.25;
    EXPECT_NEAR(volume, walls + floor, 1e-6);
    EXPECT_EQ(faces, 6 * 6 + 4 + 6 + 8) << "6 walls, 4 sides of the hole, the window, and the floor";
}

TEST(BimEngines, SheetsHaveNoInventedDetails) {
    const auto sheet = SheetComposer::ComposeByNumber(BimViewerSession::BuildDemoOfficeBuilding(), "A101");
    ASSERT_TRUE(sheet) << sheet.error;
    for (const char* invented : {"Main Street", "Lead Architect", "Coordination Review", "Spark Designer Owner", "1:100"}) {
        EXPECT_EQ(sheet.value.find(invented), std::string::npos) << invented;
    }
}

TEST(BimEngines, CutsAnOpeningIntoAWall) {
    const auto bridge = engines::MakeBrepBridge();
    // Turned by 45 degrees, 5 m long
    const double side = 5.0 / std::sqrt(2.0);
    const auto wall = bridge->TessellateBrepWallWithOpening({1.0, 1.0, 0.0}, {1.0 + side, 1.0 + side, 0.0}, 0.2, 3.0, 1.0, 2.1, 1.5);
    ASSERT_TRUE(wall) << wall.error;
    EXPECT_NEAR(VolumeOf(wall.value), 0.2 * (5.0 * 3.0 - 1.0 * 2.1), 1e-4);
    EXPECT_NEAR(wall.value.clippedBounds.max.z, 3.0, 1e-4);

    EXPECT_FALSE(bridge->TessellateBrepWallWithOpening({}, {5.0, 0.0, 0.0}, 0.2, 3.0, 1.0, 2.1, 4.5));
    EXPECT_FALSE(bridge->TessellateBrepWallWithOpening({}, {}, 0.2, 3.0, 0.0, 0.0, 0.0));
}

TEST(BimEngines, SolvesTheConstraintsOfASketch) {
    const auto bridge = engines::MakeBrepBridge();
    std::vector<Vec3> room{{0.0, 0.0, 0.0}, {5.2, 0.3, 0.0}, {5.1, 3.8, 0.0}, {0.2, 4.1, 0.0}};
    const auto solved = bridge->Solve2DSketchConstraints(
        room, {"fixed 0", "horizontal 0 1", "vertical 1 2", "horizontal 2 3", "vertical 3 0", "distance 0 1 5", "distance 1 2 4"});
    ASSERT_TRUE(solved) << solved.error;
    EXPECT_NEAR(room[2].x, 5.0, 1e-6);
    EXPECT_NEAR(room[2].y, 4.0, 1e-6);
    EXPECT_NEAR(room[3].x, 0.0, 1e-6);

    const auto before = room;
    EXPECT_FALSE(bridge->Solve2DSketchConstraints(room, {"fixed 0", "distance 0 1 5", "distance 0 1 6"}));
    EXPECT_FALSE(bridge->Solve2DSketchConstraints(room, {"distance 0 9 5"}));
    EXPECT_FALSE(bridge->Solve2DSketchConstraints(room, {"distance 0 1"}));
    EXPECT_FALSE(bridge->Solve2DSketchConstraints(room, {"sideways 0 1"}));
    EXPECT_DOUBLE_EQ(room[1].x, before[1].x);
}

TEST(BimEngines, BendsAColumnAsCalculatedByHand) {
    const auto bridge = engines::MakeFeaBridge();
    if (!bridge || !spark3d::simulation::SolverIsInstalled()) {
        GTEST_SKIP() << "CalculiX is not installed";
    }
    IfcDocument doc;
    doc.AddLevel({"LVL_1", "Ground floor", 0.0});
    auto column = Box("COLUMN", IfcElementType::Column, {{0.0, 0.0, 0.0}, {0.3, 0.3, 3.0}}, IfcDiscipline::Structure);
    column.materialName = "Concrete";
    doc.AddElement(column);
    const auto result = bridge->RunStatic3DAnalysis(doc, 10.0, 0.0);
    ASSERT_TRUE(result) << result.error;
    EXPECT_TRUE(result.value.converged);
    EXPECT_GT(result.value.elementCount, 100U);
    // F L^3 / (8 E I) for bending, and 1.2 F L / (2 G A) for shear
    EXPECT_NEAR(result.value.maxDisplacementMm, 1.515 + 0.015, 0.06);
    EXPECT_NE(result.value.reportText.find("no proof"), std::string::npos);
}

TEST(BimEngines, SaysWhyABuildingCannotBeCalculated) {
    const auto bridge = engines::MakeFeaBridge();
    if (!bridge) {
        GTEST_SKIP() << "This build has no solver";
    }
    EXPECT_FALSE(bridge->RunStatic3DAnalysis(SmallPlan(), 10.0, 1.0)); // Walls that carry nothing
}

TEST(BimEnginesTest, APartFromAFileKeepsItsShapeInMeters) {
    const spark3d::process::TemporaryFolder folder("spark3d_part");
    const auto file = folder.Path() / "post.step";
    const auto shape = spark3d::kernel::KernelAdapter::MakeBox(100.0, 200.0, 1000.0);
    ASSERT_TRUE(shape) << shape.error;
    spark3d::io::AssemblyDocument parts;
    parts.roots.emplace_back();
    parts.roots.back().name = "Post";
    parts.roots.back().shape = shape.value;
    ASSERT_TRUE(spark3d::io::IoPipeline::ExportStep(parts, file));
    const auto read = engines::PartShapeFrom(file);
    ASSERT_TRUE(read) << read.error;
    IfcElement part;
    SetShape(part, read.value);
    EXPECT_NEAR(SolidVolume(part), 0.02, 1e-6);
    EXPECT_NEAR(part.bounds.SizeZ(), 1.0, 1e-6);
    EXPECT_FALSE(engines::PartShapeFrom(folder.Path() / "missing.step"));
}

} // namespace

TEST(ProfileCatalog, KnowsTheSectionsOfTheContentCenter) {
    const auto ipe = engines::SectionNamed("ipe200");
    ASSERT_FALSE(ipe.IsEmpty());
    EXPECT_EQ(ipe.name, "IPE 200");
    const auto values = ValuesOf(ipe.edges);
    EXPECT_NEAR(values.area * 1e4, 28.5, 0.3); // The tables say 28.5 cm2 and 1943 cm4.
    EXPECT_NEAR(values.iy * 1e8, 1943.0, 20.0);
    EXPECT_TRUE(engines::SectionNamed("IPE 201").IsEmpty());
    for (const auto& family : engines::ProfileCatalog()) {
        for (std::size_t i = 0; i < family.sizes.size(); ++i) {
            const auto section = engines::SectionOf(family.family, i);
            EXPECT_EQ(ProblemOf(section), "") << family.sizes[i];
        }
    }
}

TEST(CuttingPlan, SawsEqualPiecesFromFewBars) {
    auto building = EmptyBuilding("Frame", 2, 3.0);
    for (int i = 0; i < 4; ++i) {
        ASSERT_TRUE(BimAuthoring::AddStructuralBeam(building, "B" + std::to_string(i), "Beam", "LVL_2", {0, i * 3.0, 0}, {i == 3 ? 7.0 : 2.9, i * 3.0, 0}, 0.1, 0.2, 0.0, "Steel S235"));
    }
    ASSERT_TRUE(GiveSection(building, {"B0", "B1", "B2", "B3"}, engines::SectionNamed("IPE 200"), 0.0));
    const auto plan = engines::CuttingPlanOf(building, 6.0, 3.0);
    ASSERT_EQ(plan.bars.lines.size(), 2U); // Two pieces from one bar, and the third from another
    EXPECT_EQ(plan.bars.lines[0].cells[3].text, "2 x 2.9 m");
    EXPECT_NEAR(*plan.bars.lines[0].cells[4].number, 6.0 - 2 * 2.9 - 0.006, 1e-6);
    ASSERT_EQ(plan.tooLong.size(), 1U);
    EXPECT_EQ(plan.tooLong[0], "IPE 200, Steel S235, 7 m");
}
