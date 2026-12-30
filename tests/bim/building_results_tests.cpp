// Results of the Building tab against values that were worked out by hand

#include "spark3d/bim/authoring.hpp"
#include "spark3d/bim/bim_constraints.hpp"
#include "spark3d/bim/code_compliance.hpp"
#include "spark3d/bim/drawing_2d.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/engineering_checks.hpp"
#include "spark3d/bim/model_audit.hpp"
#include "spark3d/bim/part_amounts.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <sstream>
#include <string>

using namespace spark3d::bim;

namespace {

constexpr double kStorey = 3.0;

IfcDocument TwoStoreys() {
    IfcDocument doc("Test house");
    doc.AddLevel({"L1", "Ground floor", 0.0});
    doc.AddLevel({"L2", "First floor", kStorey});
    return doc;
}

void Wall(IfcDocument& doc, const std::string& id, Vec3 from, Vec3 to, const std::string& level = "L1", double thickness = 0.2) {
    ASSERT_TRUE(BimAuthoring::AddWallBetween(doc, id, id, level, from, to, thickness, kStorey, "Brick").ok);
}

/// 8 x 6 m between the middles of its walls, with one inner wall at x = 5
IfcDocument House() {
    auto doc = TwoStoreys();
    EXPECT_TRUE(BimAuthoring::AddSlab(doc, "SLAB_1", "Floor", "L1", -0.1, -0.1, 8.1, 6.1, 0.2, "Concrete").ok);
    EXPECT_TRUE(BimAuthoring::AddSlab(doc, "SLAB_2", "Upper floor", "L2", -0.1, -0.1, 8.1, 6.1, 0.2, "Concrete").ok);
    Wall(doc, "SOUTH", {0, 0, 0}, {8, 0, 0});
    Wall(doc, "NORTH", {0, 6, 0}, {8, 6, 0});
    Wall(doc, "WEST", {0, 0, 0}, {0, 6, 0});
    Wall(doc, "EAST", {8, 0, 0}, {8, 6, 0});
    Wall(doc, "INNER", {5, 0, 0}, {5, 6, 0});
    EXPECT_TRUE(BimAuthoring::AddHostedOpening(doc, "SOUTH", "FRONT_DOOR", "Front door", IfcElementType::Door, 1.0, 0.0, 1.0, 2.1, "Wood").ok);
    EXPECT_TRUE(BimAuthoring::AddHostedOpening(doc, "INNER", "INNER_DOOR", "Inner door", IfcElementType::Door, 4.0, 0.0, 0.9, 2.1, "Wood").ok);
    EXPECT_TRUE(BimAuthoring::AddHostedOpening(doc, "EAST", "WINDOW", "Window", IfcElementType::Window, 2.0, 0.9, 1.2, 1.2, "Glass").ok);
    EXPECT_TRUE(BimAuthoring::AddRoomSpace(doc, "LIVING", "Living room", "L1", 0.1, 0.1, 4.9, 5.9, 2.8, 2).ok);
    EXPECT_TRUE(BimAuthoring::AddRoomSpace(doc, "BED", "Bedroom", "L1", 5.1, 0.1, 7.9, 5.9, 2.8, 2).ok);
    return doc;
}

double Mass(const IfcDocument& doc, const std::string& id) {
    return PartAmounts(doc).MassOf(*doc.FindElement(id));
}

EgressCheckResult RouteFrom(const std::vector<EgressCheckResult>& all, const std::string& room) {
    return *std::find_if(all.begin(), all.end(), [&](const auto& each) { return each.spaceGlobalId == room; });
}

TEST(BuildingResultsTest, ADuctWeighsAsMuchAsItsSheet) {
    auto doc = TwoStoreys();
    ASSERT_TRUE(BimAuthoring::AddMepRun(doc, "DUCT", "L1", IfcElementType::Duct, {{0, 0, 2.5}, {6, 0, 2.5}}, 0.4, 0.3, "Galvanized Steel").ok);
    const auto& duct = doc.Elements().front();
    const double length = duct.bounds.SizeX();
    // Around it 2 x (0.4 + 0.3) m of sheet of 0.6 mm
    EXPECT_NEAR(Mass(doc, duct.globalId), 1.4 * length * 0.0006 * 7850.0, 1e-6);
    EXPECT_LT(Mass(doc, duct.globalId), 50.0);
}

TEST(BuildingResultsTest, APipeWeighsAsMuchAsItsWall) {
    auto doc = TwoStoreys();
    ASSERT_TRUE(BimAuthoring::AddMepRun(doc, "PIPE", "L1", IfcElementType::Pipe, {{0, 0, 1}, {4, 0, 1}}, 0.05, 0.05, "Copper").ok);
    const auto& pipe = doc.Elements().front();
    EXPECT_NEAR(Mass(doc, pipe.globalId), std::acos(-1.0) * 0.0485 * 0.0015 * pipe.bounds.SizeX() * 8960.0, 1e-6);
}

TEST(BuildingResultsTest, WindowsAndDoorsWeighAsMuchAsPanesAndLeaves) {
    const auto doc = House();
    EXPECT_NEAR(Mass(doc, "WINDOW"), 1.2 * 1.2 * 0.008 * 2500.0, 1e-6); // 28.8 kg
    EXPECT_NEAR(Mass(doc, "FRONT_DOOR"), 1.0 * 2.1 * 0.040 * 600.0, 1e-6); // 50.4 kg
}

TEST(BuildingResultsTest, SteelMembersAreRolledSectionsNotBars) {
    // Areas from the tables of rolled sections, in m2
    EXPECT_NEAR(SteelSectionArea(0.150, 0.300) / 53.8e-4, 1.0, 0.1);  // IPE 300
    EXPECT_NEAR(SteelSectionArea(0.100, 0.200) / 28.5e-4, 1.0, 0.13); // IPE 200
    EXPECT_NEAR(SteelSectionArea(0.254, 0.254) / 92.9e-4, 1.0, 0.1);  // W10x49
    EXPECT_NEAR(SteelSectionArea(0.200, 0.190) / 53.8e-4, 1.0, 0.13); // HEA 200

    auto doc = TwoStoreys();
    ASSERT_TRUE(BimAuthoring::AddStructuralBeam(doc, "STRAIGHT", "Beam", "L2", {0, 0, 0}, {5, 0, 0}, 0.15, 0.3, 0.0, "Steel S355").ok);
    ASSERT_TRUE(BimAuthoring::AddStructuralBeam(doc, "SLANTED", "Beam", "L2", {0, 0, 0}, {3, 4, 0}, 0.15, 0.3, 0.0, "Steel S355").ok);
    EXPECT_NEAR(Mass(doc, "STRAIGHT"), 5.0 * SteelSectionArea(0.15, 0.3) * 7850.0, 1e-6);
    EXPECT_NEAR(Mass(doc, "SLANTED"), Mass(doc, "STRAIGHT"), 1e-3);
    EXPECT_NEAR(BimCodeCompliance::ComputeSteelTonnage(doc).front().massKg, 2.0 * Mass(doc, "STRAIGHT"), 1e-2);
}

TEST(BuildingResultsTest, WallsAreCountedWithoutTheirOpenings) {
    const auto doc = House();
    const PartAmounts amounts(doc);
    EXPECT_NEAR(amounts.VolumeOf(*doc.FindElement("SOUTH")), (8.0 * 3.0 - 1.0 * 2.1) * 0.2, 1e-9);
    EXPECT_NEAR(amounts.VolumeOf(*doc.FindElement("NORTH")), 8.0 * 3.0 * 0.2, 1e-9);
    double brick = 0.0;
    for (const auto& row : doc.BuildSchedule()) {
        brick += row.type == IfcElementType::Wall ? row.totalVolumeM3 : 0.0;
    }
    EXPECT_NEAR(brick, ((8.0 + 8.0 + 6.0 + 6.0 + 6.0) * 3.0 - 2.1 - 1.89 - 1.44) * 0.2, 1e-9);
}

TEST(BuildingResultsTest, ASlantedWallHasItsRealSizes) {
    auto doc = TwoStoreys();
    Wall(doc, "SLANTED", {0, 0, 0}, {3, 4, 0});
    const auto wall = *doc.FindElement("SLANTED");
    EXPECT_NEAR(PlanSizeOf(wall).length, 5.0, 1e-6);
    EXPECT_NEAR(PlanSizeOf(wall).width, 0.2, 1e-6);
    EXPECT_NEAR(FootprintArea(wall), 1.0, 1e-6);
    EXPECT_NEAR(PartAmounts(doc).VolumeOf(wall), 3.0, 1e-6);
}

TEST(BuildingResultsTest, ASlantedWallIsDrawnAsASlantedWall) {
    auto doc = TwoStoreys();
    Wall(doc, "SLANTED", {0, 0, 0}, {3, 4, 0});
    const auto plan = Drawing2DGenerator::GenerateFloorPlanSvg(doc, "L1").value;
    const auto from = plan.find("<path id=\"SLANTED\" d=\"");
    ASSERT_NE(from, std::string::npos);
    std::istringstream path(plan.substr(from + 22, plan.find('"', from + 22) - from - 22));
    std::vector<Vec3> corners;
    std::string word;
    while (path >> word && word != "Z") {
        Vec3 p;
        path >> p.x >> p.y;
        corners.push_back(p);
    }
    ASSERT_EQ(corners.size(), 4U);
    const auto side = [&](std::size_t i) {
        const auto& a = corners[i];
        const auto& b = corners[(i + 1) % 4];
        return std::hypot(b.x - a.x, b.y - a.y);
    };
    EXPECT_NEAR(std::max(side(0), side(1)) / std::min(side(0), side(1)), 25.0, 0.1); // 5 m by 0.2 m
}

TEST(BuildingResultsTest, SectionsShowOnlyWhatIsCutInBold) {
    const auto doc = House();
    const auto section = Drawing2DGenerator::GenerateSectionSvg(doc, 'Y', 3.0).value;
    const auto lineOf = [&](const std::string& id) {
        const auto from = section.find("id=\"" + id + "\"");
        return from == std::string::npos ? std::string{} : section.substr(from, section.find('\n', from) - from);
    };
    EXPECT_NE(lineOf("WEST").find("stroke-width=\"1.4\""), std::string::npos);
    EXPECT_NE(lineOf("NORTH").find("stroke-width=\"0.7\""), std::string::npos);
    EXPECT_TRUE(lineOf("SOUTH").empty()); // Behind the viewer
}

TEST(BuildingResultsTest, NormalJointsAreNoCollisions) {
    auto doc = House();
    Wall(doc, "UPPER_WEST", {0, 0, 0}, {0, 6, 0}, "L2");
    ASSERT_TRUE(BimAuthoring::AddStructuralColumn(doc, "COLUMN", "Column", "L1", "L2", 0.0, 0.0, 0.2, "Steel").ok);
    ASSERT_TRUE(BimAuthoring::AddStructuralBeam(doc, "BEAM", "Beam", "L2", {0, 3, 0}, {8, 3, 0}, 0.15, 0.3, 0.1, "Steel").ok);
    for (const bool acrossOnly : {true, false}) {
        const auto found = doc.DetectClashes(acrossOnly, 0.0);
        EXPECT_TRUE(found.empty()) << (found.empty() ? "" : found.front().description);
    }
}

TEST(BuildingResultsTest, RealCollisionsAreFound) {
    auto doc = House();
    ASSERT_TRUE(BimAuthoring::AddStructuralColumn(doc, "COLUMN", "Column in the front door", "L1", "L2", 1.5, 0.0, 0.2, "Steel").ok);
    ASSERT_TRUE(BimAuthoring::AddMepRun(doc, "DUCT", "L1", IfcElementType::Duct, {{4, 3, 2.5}, {6, 3, 2.5}}, 0.3, 0.2, "Steel").ok);
    Wall(doc, "TWICE", {0, 6, 0}, {8, 6, 0});
    const auto found = doc.DetectClashes(false, 0.0);
    const auto has = [&](const std::string& a, const std::string& b) {
        return std::any_of(found.begin(), found.end(), [&](const ClashIssue& each) {
            return (each.elementAGlobalId == a && each.elementBGlobalId.starts_with(b)) || (each.elementBGlobalId == a && each.elementAGlobalId.starts_with(b));
        });
    };
    EXPECT_TRUE(has("COLUMN", "FRONT_DOOR"));
    EXPECT_TRUE(has("INNER", "DUCT"));
    EXPECT_TRUE(has("NORTH", "TWICE"));
    EXPECT_EQ(found.size(), 3U);
}

TEST(BuildingResultsTest, OnlyTheShapesDecideWhetherSlantedPartsCollide) {
    auto doc = TwoStoreys();
    Wall(doc, "SLANTED", {0, 0, 0}, {6, 6, 0});
    const auto pipe = [&](const std::string& id, double x, double y) {
        doc.AddElement({id, id, IfcElementType::Pipe, IfcDiscipline::MEP, "L1", "", "Copper", "", BimPhase::NewConstruction,
                        {{x - 0.05, y - 0.05, 0.0}, {x + 0.05, y + 0.05, 2.0}}, {}});
    };
    pipe("BESIDE", 5.0, 1.0); // Within the bounds of the wall, but 2.8 m away from it
    EXPECT_TRUE(doc.DetectClashes(true, 0.0).empty());
    pipe("IN_IT", 3.0, 3.0);
    const auto found = doc.DetectClashes(true, 0.0);
    ASSERT_EQ(found.size(), 1U);
    EXPECT_EQ(found.front().elementBGlobalId, "IN_IT");
    EXPECT_NEAR(found.front().midpoint.x, 3.0, 0.02);
}

TEST(BuildingResultsTest, SlantedPartsThatTouchDoNotCollide) {
    auto doc = TwoStoreys();
    Wall(doc, "ONE", {0, 0, 0}, {3, 4, 0});
    // Beside it, face to face: moved by its thickness at a right angle
    Wall(doc, "TWO", {0.16, -0.12, 0}, {3.16, 3.88, 0});
    auto two = *doc.FindElement("TWO");
    two.type = IfcElementType::Generic;
    two.discipline = IfcDiscipline::MEP;
    doc.UpdateElement(two);
    EXPECT_TRUE(doc.DetectClashes(true, 0.0).empty());
    two.bounds.min.x -= 0.02;
    two.bounds.max.x -= 0.02;
    doc.UpdateElement(two);
    EXPECT_EQ(doc.DetectClashes(true, 0.0).size(), 1U);
}

TEST(BuildingResultsTest, EscapeRoutesEndAtADoorToTheOutside) {
    const auto doc = House();
    const auto routes = BimEngineeringTools::CheckEgressDistances(doc);
    ASSERT_EQ(routes.size(), 2U);
    const auto bed = RouteFrom(routes, "BED");
    EXPECT_EQ(bed.nearestDoorId, "FRONT_DOOR"); // Not the inner door, which is nearer
    // From the corner at (7.9, 0.1) to the inner door at (5, 4.45), then to the front door at (1.5, 0)
    const double shortest = std::hypot(2.8, 3.9) + std::hypot(3.0, 4.0);
    EXPECT_GT(bed.travelDistanceM, shortest * 0.95);
    EXPECT_LT(bed.travelDistanceM, shortest * 1.2);
    EXPECT_TRUE(bed.pass);
    EXPECT_LT(RouteFrom(routes, "LIVING").travelDistanceM, bed.travelDistanceM);
}

TEST(BuildingResultsTest, ARoomWithoutADoorHasNoEscapeRoute) {
    auto doc = House();
    ASSERT_TRUE(doc.RemoveElement("INNER_DOOR"));
    const auto routes = BimEngineeringTools::CheckEgressDistances(doc);
    EXPECT_FALSE(RouteFrom(routes, "BED").pass);
    EXPECT_EQ(RouteFrom(routes, "BED").nearestDoorId, "NONE");
    EXPECT_TRUE(RouteFrom(routes, "LIVING").pass);
}

TEST(BuildingResultsTest, UpstairsTheRouteGoesDownTheStairs) {
    auto doc = House();
    for (const auto& [id, from, to] : {std::tuple{"U_SOUTH", Vec3{0, 0, 0}, Vec3{8, 0, 0}}, std::tuple{"U_NORTH", Vec3{0, 6, 0}, Vec3{8, 6, 0}},
                                       std::tuple{"U_WEST", Vec3{0, 0, 0}, Vec3{0, 6, 0}}, std::tuple{"U_EAST", Vec3{8, 0, 0}, Vec3{8, 6, 0}}}) {
        Wall(doc, id, from, to, "L2");
    }
    ASSERT_TRUE(BimAuthoring::AddHostedOpening(doc, "U_NORTH", "BALCONY", "Balcony door", IfcElementType::Door, 6.0, 0.0, 0.9, 2.1, "Wood").ok);
    ASSERT_TRUE(BimAuthoring::AddRoomSpace(doc, "UPSTAIRS", "Upstairs", "L2", 0.1, 0.1, 7.9, 5.9, 2.8, 2).ok);
    EXPECT_FALSE(RouteFrom(BimEngineeringTools::CheckEgressDistances(doc), "UPSTAIRS").pass);
    ASSERT_TRUE(BimAuthoring::AddStair(doc, "STAIR", "Stair", "L1", "L2", 0.5, 4.8, 1.0, 4.0, 16, "Concrete").ok);
    const auto route = RouteFrom(BimEngineeringTools::CheckEgressDistances(doc), "UPSTAIRS");
    EXPECT_EQ(route.nearestDoorId, "FRONT_DOOR");
    EXPECT_GT(route.travelDistanceM, std::hypot(4.0, 3.0) + 4.0);
}

TEST(BuildingResultsTest, NewPartsHaveKnownTypes) {
    const auto doc = House();
    for (const auto& issue : BimModelAudit::RunAudit(doc).issues) {
        EXPECT_NE(issue.code, "AUD-UNKNOWN-TYPE") << issue.message;
        EXPECT_NE(issue.code, "AUD-NO-TYPE") << issue.message;
        EXPECT_NE(issue.code, "AUD-CLASH") << issue.message;
    }
    EXPECT_EQ(doc.FindElement("SOUTH")->familyTypeId, "Wall 200 mm, Brick");
    EXPECT_EQ(doc.FindFamilyType("Wall 200 mm, Brick")->materialName, "Brick");
}

TEST(BuildingResultsTest, DuctsOfOlderFilesAreDucts) {
    const std::string ifc = R"(ISO-10303-21;
HEADER;
FILE_DESCRIPTION((''),'2;1');
FILE_NAME('','',(''),(''),'','','');
FILE_SCHEMA(('IFC2X3'));
ENDSEC;
DATA;
#1=IFCPROJECT('p',$,'Old',$,$,$,$,(),$);
#2=IFCBUILDINGSTOREY('s',$,'Level',$,$,$,$,$,.ELEMENT.,0.);
#3=IFCFLOWSEGMENT('d',$,'Segment 1',$,$,$,$,$);
#4=IFCFLOWFITTING('f',$,'Elbow',$,$,$,$,$);
#5=IFCFLOWSEGMENT('w',$,'Segment 2',$,$,$,$,$);
#6=IFCDISTRIBUTIONPORT('o',$,'Port',$,$,$,$,.SOURCE.);
#7=IFCDUCTSEGMENTTYPE('dt',$,'Rectangular',$,$,$,$,$,$,.RIGIDSEGMENT.);
#8=IFCDUCTFITTINGTYPE('ft',$,'Elbow',$,$,$,$,$,$,.BEND.);
#9=IFCPIPESEGMENTTYPE('pt',$,'Copper',$,$,$,$,$,$,.RIGIDSEGMENT.);
#10=IFCRELDEFINESBYTYPE('r1',$,$,$,(#3),#7);
#11=IFCRELDEFINESBYTYPE('r2',$,$,$,(#4),#8);
#12=IFCRELDEFINESBYTYPE('r3',$,$,$,(#5),#9);
#13=IFCRELCONTAINEDINSPATIALSTRUCTURE('c',$,$,$,(#3,#4,#5,#6),#2);
ENDSEC;
END-ISO-10303-21;
)";
    const auto read = IfcDocument::ParseIfc4(ifc);
    ASSERT_TRUE(read.ok) << read.error;
    ASSERT_EQ(read.value.Elements().size(), 3U); // A port is no part of its own
    EXPECT_EQ(read.value.FindElement("d")->type, IfcElementType::Duct);
    EXPECT_EQ(read.value.FindElement("f")->type, IfcElementType::Duct);
    EXPECT_EQ(read.value.FindElement("w")->type, IfcElementType::Pipe);
    EXPECT_EQ(read.value.FindElement("w")->discipline, IfcDiscipline::MEP);
}

} // namespace

TEST(BuildingResultsTest, EscapeRoutesOfAnOddFileStaySmall) {
    auto doc = House();
    for (int i = 0; i < 300; ++i) { // With a million squares for each, these would take many gigabytes.
        doc.AddLevel({"EXTRA_" + std::to_string(i), "Extra", 100.0 + i});
    }
    IfcElement far;
    far.globalId = "FAR";
    far.type = IfcElementType::Column;
    far.bounds = {{1.0e7, 0.0, 0.0}, {1.0e7 + 1.0, 1.0, 3.0}};
    doc.AddElement(far);
    const auto rooms = std::count_if(doc.Elements().begin(), doc.Elements().end(), [](const IfcElement& each) { return each.type == IfcElementType::Space; });
    EXPECT_EQ(static_cast<long>(BimEngineeringTools::CheckEgressDistances(doc).size()), static_cast<long>(rooms));
}
