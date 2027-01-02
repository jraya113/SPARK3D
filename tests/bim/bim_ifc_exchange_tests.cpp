#include "spark3d/bim/advanced_geometry.hpp"
#include "spark3d/bim/bim_constraints.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/ifc_document.hpp"
#include "spark3d/bim/scene_model.hpp"

#include <gtest/gtest.h>

#include <numbers>
#include <string>

using namespace spark3d::bim;

namespace {

/// A file in millimeters: a storey at 3 m, and in it one wall that `shape` belongs to
std::string FileWith(const std::string& shape, const std::string& more = "") {
    return "ISO-10303-21;\nHEADER;\nFILE_DESCRIPTION((''),'2;1');\nFILE_NAME('','',(''),(''),'','','');\n"
           "FILE_SCHEMA(('IFC4'));\nENDSEC;\nDATA;\n"
           "#1= IFCPROJECT('0YvctVUKr0kugbFTf53O9L',$,'House',$,$,$,$,(#9),#2);\n"
           "#2= IFCUNITASSIGNMENT((#3));\n#3= IFCSIUNIT(*,.LENGTHUNIT.,.MILLI.,.METRE.);\n"
           "#4= IFCCARTESIANPOINT((0.,0.,3000.));\n#5= IFCAXIS2PLACEMENT3D(#4,$,$);\n#6= IFCLOCALPLACEMENT($,#5);\n"
           "#7= IFCBUILDINGSTOREY('1YvctVUKr0kugbFTf53O9L',$,'Upper floor',$,$,#6,$,$,.ELEMENT.,3000.);\n"
           "#8= IFCRELCONTAINEDINSPATIALSTRUCTURE('2YvctVUKr0kugbFTf53O9L',$,$,$,(#20),#7);\n"
           "#9= IFCGEOMETRICREPRESENTATIONCONTEXT($,'Model',3,1.E-05,#5,$);\n"
           "#10= IFCCARTESIANPOINT((1000.,2000.,0.));\n#11= IFCDIRECTION((0.,0.,1.));\n#12= IFCDIRECTION((0.,1.,0.));\n"
           "#13= IFCAXIS2PLACEMENT3D(#10,#11,#12); /* a quarter turn */\n#14= IFCLOCALPLACEMENT(#6,#13);\n"
           "#15= IFCSHAPEREPRESENTATION(#9,'Body','SweptSolid',(#30));\n#16= IFCPRODUCTDEFINITIONSHAPE($,$,(#15));\n"
           "#20= IFCWALLSTANDARDCASE('2O2Fr$t4X7Zf8NOew3FLOH',$,'Wall; \\X2\\00FC\\X0\\ (A)',$,$,#14,#16,$);\n" +
           shape + more + "ENDSEC;\nEND-ISO-10303-21;\n";
}

const std::string kBoxShape = "#30= IFCEXTRUDEDAREASOLID(#31,$,#11,2500.);\n#31= IFCRECTANGLEPROFILEDEF(.AREA.,$,$,4000.,200.);\n";

IfcElement OnlyElement(const std::string& text) {
    const auto read = IfcDocument::ParseIfc4(text);
    EXPECT_TRUE(read.ok) << read.error;
    EXPECT_EQ(read.value.Elements().size(), 1U);
    return read.value.Elements().empty() ? IfcElement{} : read.value.Elements().front();
}

void ExpectSame(const Aabb3& a, const Aabb3& b, const std::string& name) {
    EXPECT_NEAR(a.min.x, b.min.x, 1e-6) << name;
    EXPECT_NEAR(a.min.y, b.min.y, 1e-6) << name;
    EXPECT_NEAR(a.min.z, b.min.z, 1e-6) << name;
    EXPECT_NEAR(a.max.x, b.max.x, 1e-6) << name;
    EXPECT_NEAR(a.max.y, b.max.y, 1e-6) << name;
    EXPECT_NEAR(a.max.z, b.max.z, 1e-6) << name;
}

void ExpectReturns(const IfcDocument& document) {
    const auto text = document.SerializeIfc4();
    ASSERT_TRUE(text.ok);
    const auto valid = IfcDocument::ValidateIfc4Text(text.value);
    EXPECT_TRUE(valid.ok) << valid.error;
    const auto read = IfcDocument::ParseIfc4(text.value);
    ASSERT_TRUE(read.ok) << read.error;
    EXPECT_TRUE(read.value.ImportNotes().empty());
    ASSERT_EQ(read.value.Elements().size(), document.Elements().size());
    EXPECT_EQ(read.value.Levels().size(), document.Levels().size());
    EXPECT_EQ(read.value.GridLines().size(), document.GridLines().size());
    EXPECT_EQ(read.value.FamilyTypes().size(), document.FamilyTypes().size());
    for (std::size_t i = 0; i < document.Elements().size(); ++i) {
        const auto& before = document.Elements()[i];
        const auto& after = read.value.Elements()[i];
        EXPECT_EQ(after.globalId, before.globalId);
        EXPECT_EQ(after.name, before.name);
        EXPECT_EQ(after.type, before.type) << before.globalId;
        EXPECT_EQ(after.discipline, before.discipline) << before.globalId;
        EXPECT_EQ(after.levelGlobalId, before.levelGlobalId) << before.globalId;
        EXPECT_EQ(after.hostGlobalId, before.hostGlobalId) << before.globalId;
        EXPECT_EQ(after.materialName, before.materialName) << before.globalId;
        EXPECT_EQ(after.familyTypeId, before.familyTypeId) << before.globalId;
        EXPECT_EQ(after.phase, before.phase) << before.globalId;
        EXPECT_EQ(after.properties, before.properties) << before.globalId;
        EXPECT_EQ(after.shape == nullptr, before.shape == nullptr) << before.globalId;
        EXPECT_NEAR(SolidVolume(after), SolidVolume(before), 1e-6) << before.globalId;
        ExpectSame(after.bounds, before.bounds, before.globalId);
    }
}

} // namespace

TEST(BimIfcExchangeTest, EveryTemplateReturnsUnchanged) {
    ExpectReturns(BimViewerSession::BuildDemoOfficeBuilding());
    ExpectReturns(BimViewerSession::BuildGableHouseTemplate());
    ExpectReturns(BimViewerSession::BuildTowerTemplate(3));
}

TEST(BimIfcExchangeTest, UnusualContentReturnsUnchanged) {
    IfcDocument document("It's a \\ test \xC3\xBC \xF0\x9F\x8F\xA0");
    document.AddLevel({"L1", "Ground", -0.5});
    document.AddGridLine({"A", {1, 2, 0}, {1, 9, 0}});
    ASSERT_TRUE(AdvancedGeometryBuilder::AddAngledWall(document, "W1", "Angled", "L1", {0, 0, 0}, {3, 4, 0}, 0.2, 2.5, "Brick").ok);
    // No level, a host that is not there, characters that the file format uses itself, and no volume
    document.AddElement({"D1", "Door; #1=('x')", IfcElementType::Door, IfcDiscipline::Site, "", "GONE", "", "NO_TYPE",
                         BimPhase::Demolished, {{0, 0, 0}, {1, 0.1, 2}}, {{"A;B=C|D", "1 = 2; 'x'"}}});
    document.AddElement({"F1", "Flat", IfcElementType::Generic, IfcDiscipline::MEP, "NO_LEVEL", "W1", "Steel", "",
                         BimPhase::Existing, {{1, 1, 1}, {2, 2, 1}}, {}});
    ExpectReturns(document);
}

TEST(BimIfcExchangeTest, WritesIdsThatIfcAllows) {
    const auto text = BimViewerSession::BuildDemoOfficeBuilding().SerializeIfc4().value;
    EXPECT_EQ(text.find("IFCBEAM('BEAM_1'"), std::string::npos);
    const auto at = text.find("IFCBEAM('");
    ASSERT_NE(at, std::string::npos);
    EXPECT_EQ(text.substr(at + 31, 1), "'"); // Behind 22 characters
}

TEST(BimIfcExchangeTest, ReadsUnitsPlacementsAndLevelsOfAnotherProgram) {
    const auto read = IfcDocument::ParseIfc4(FileWith(kBoxShape));
    ASSERT_TRUE(read.ok) << read.error;
    ASSERT_EQ(read.value.Levels().size(), 1U);
    EXPECT_DOUBLE_EQ(read.value.Levels()[0].elevationMeters, 3.0);
    ASSERT_EQ(read.value.Elements().size(), 1U);
    const auto& wall = read.value.Elements()[0];
    EXPECT_EQ(wall.globalId, "2O2Fr$t4X7Zf8NOew3FLOH");
    EXPECT_EQ(wall.name, "Wall; \xC3\xBC (A)");
    EXPECT_EQ(wall.type, IfcElementType::Wall);
    EXPECT_EQ(wall.levelGlobalId, read.value.Levels()[0].globalId);
    EXPECT_TRUE(IsPlainBox(wall));
    ExpectSame(wall.bounds, {{0.9, 0.0, 3.0}, {1.1, 4.0, 5.5}}, "wall"); // Turned, so it runs along y
}

TEST(BimIfcExchangeTest, ReadsAProfileWithAHole) {
    const auto wall = OnlyElement(FileWith(
        "#30= IFCEXTRUDEDAREASOLID(#31,$,#11,1000.);\n#31= IFCARBITRARYPROFILEDEFWITHVOIDS(.AREA.,$,#32,(#33));\n"
        "#32= IFCINDEXEDPOLYCURVE(#34,$,.F.);\n#33= IFCPOLYLINE((#36,#37,#38,#39,#36));\n"
        "#34= IFCCARTESIANPOINTLIST2D(((0.,0.),(3000.,0.),(3000.,1000.),(1000.,1000.),(1000.,3000.),(0.,3000.),(0.,0.)));\n"
        "#36= IFCCARTESIANPOINT((200.,200.));\n#37= IFCCARTESIANPOINT((800.,200.));\n"
        "#38= IFCCARTESIANPOINT((800.,800.));\n#39= IFCCARTESIANPOINT((200.,800.));\n"));
    EXPECT_FALSE(IsPlainBox(wall));
    EXPECT_NEAR(SolidVolume(wall), 5.0 - 0.36, 1e-9);
}

TEST(BimIfcExchangeTest, ReadsArcs) {
    const auto wall = OnlyElement(FileWith( // Half a disk with a radius of 1 m
        "#30= IFCEXTRUDEDAREASOLID(#31,$,#11,1000.);\n#31= IFCARBITRARYCLOSEDPROFILEDEF(.AREA.,$,#32);\n"
        "#32= IFCINDEXEDPOLYCURVE(#34,(IFCARCINDEX((1,2,3)),IFCLINEINDEX((3,1))),.F.);\n"
        "#34= IFCCARTESIANPOINTLIST2D(((1000.,0.),(0.,1000.),(-1000.,0.)));\n"));
    EXPECT_NEAR(SolidVolume(wall), std::numbers::pi / 2.0, 0.02);
}

TEST(BimIfcExchangeTest, ReadsTrianglesFacesAndRepeatedShapes) {
    const std::string points = "#34= IFCCARTESIANPOINTLIST3D(((0.,0.,0.),(1000.,0.,0.),(0.,1000.,0.),(0.,0.,1000.)));\n";
    const auto triangles = OnlyElement(FileWith("#30= IFCTRIANGULATEDFACESET(#34,$,.T.,((1,3,2),(1,2,4),(2,3,4),(3,1,4)),$);\n" + points));
    EXPECT_NEAR(SolidVolume(triangles), 1.0 / 6.0, 1e-9);

    const auto faces = OnlyElement(FileWith(
        "#30= IFCPOLYGONALFACESET(#34,.T.,(#41,#42,#43,#44),$);\n#41= IFCINDEXEDPOLYGONALFACE((1,3,2));\n"
        "#42= IFCINDEXEDPOLYGONALFACE((1,2,4));\n#43= IFCINDEXEDPOLYGONALFACE((2,3,4));\n#44= IFCINDEXEDPOLYGONALFACE((3,1,4));\n" + points));
    EXPECT_NEAR(SolidVolume(faces), 1.0 / 6.0, 1e-9);

    const auto repeated = OnlyElement(FileWith( // Twice as large, and mirrored
        "#30= IFCMAPPEDITEM(#40,#41);\n#40= IFCREPRESENTATIONMAP(#5,#42);\n"
        "#41= IFCCARTESIANTRANSFORMATIONOPERATOR3D($,#45,#44,2.,$);\n#44= IFCCARTESIANPOINT((0.,0.,0.));\n"
        "#45= IFCDIRECTION((0.,-1.,0.));\n#42= IFCSHAPEREPRESENTATION(#9,'Body','Tessellation',(#43));\n"
        "#43= IFCTRIANGULATEDFACESET(#34,$,.T.,((1,3,2),(1,2,4),(2,3,4),(3,1,4)),$);\n" + points));
    EXPECT_NEAR(SolidVolume(repeated), 8.0 / 6.0, 1e-9);
}

TEST(BimIfcExchangeTest, ReadsAStairWithImpossibleSizes) {
    std::string text = FileWith(
        "#30= IFCTRIANGULATEDFACESET(#34,$,.T.,((1,3,2),(1,2,4),(2,3,4),(3,1,4)),$);\n"
        "#34= IFCCARTESIANPOINTLIST3D(((0.,0.,-1.5E308),(1000.,0.,0.),(0.,1000.,0.),(0.,0.,1.5E308)));\n");
    const std::string wall = "IFCWALLSTANDARDCASE", milli = ".MILLI.";
    text.replace(text.find(wall), wall.size(), "IFCSTAIR");
    text.replace(text.find(milli), milli.size(), "$");
    EXPECT_EQ(OnlyElement(text).type, IfcElementType::Stair); // Such a size has no shape to compare with.
}

TEST(BimIfcExchangeTest, SaysWhatItCouldNotRead) {
    const auto read = IfcDocument::ParseIfc4(FileWith("#30= IFCREVOLVEDAREASOLID(#31,$,#32,6.28);\n"));
    ASSERT_TRUE(read.ok);
    ASSERT_EQ(read.value.ImportNotes().size(), 2U);
    EXPECT_NE(read.value.ImportNotes()[0].find("IFCREVOLVEDAREASOLID (1)"), std::string::npos);
}

TEST(BimIfcExchangeTest, ReadsPropertiesMaterialsAndParts) {
    const auto read = IfcDocument::ParseIfc4(FileWith(
        kBoxShape,
        "#50= IFCPROPERTYSET('3YvctVUKr0kugbFTf53O9L',$,'Pset_WallCommon',$,(#51,#52));\n"
        "#51= IFCPROPERTYSINGLEVALUE('FireRating',$,IFCLABEL('2HR'),$);\n#52= IFCPROPERTYSINGLEVALUE('IsExternal',$,IFCBOOLEAN(.T.),$);\n"
        "#53= IFCRELDEFINESBYPROPERTIES('0ZvctVUKr0kugbFTf53O9L',$,$,$,(#20),#50);\n"
        "#54= IFCMATERIAL('Brick',$,$);\n#55= IFCMATERIALLAYER(#54,200.,$,$,$,$,$);\n#56= IFCMATERIALLAYERSET((#55),$,$);\n"
        "#57= IFCMATERIALLAYERSETUSAGE(#56,.AXIS2.,.POSITIVE.,0.,$);\n#58= IFCRELASSOCIATESMATERIAL('1ZvctVUKr0kugbFTf53O9L',$,$,$,(#20),#57);\n"
        "#60= IFCSTAIR('2ZvctVUKr0kugbFTf53O9L',$,'Stair',$,$,#6,$,$,$);\n#61= IFCSTAIRFLIGHT('3ZvctVUKr0kugbFTf53O9L',$,'Run',$,$,#14,#16,$,$,$,$,$,$);\n"
        "#62= IFCRELAGGREGATES('0avctVUKr0kugbFTf53O9L',$,$,$,#60,(#61));\n"
        "#63= IFCRELCONTAINEDINSPATIALSTRUCTURE('1avctVUKr0kugbFTf53O9L',$,$,$,(#60),#7);\n"));
    ASSERT_TRUE(read.ok) << read.error;
    ASSERT_EQ(read.value.Elements().size(), 2U);
    const auto& wall = read.value.Elements()[0];
    EXPECT_EQ(wall.materialName, "Brick");
    EXPECT_EQ(wall.properties.at("FireRating"), "2HR");
    EXPECT_EQ(wall.properties.at("IsExternal"), "true");
    const auto& stair = read.value.Elements()[1]; // With the shape of its flight
    EXPECT_EQ(stair.name, "Stair");
    EXPECT_NEAR(SolidVolume(stair), 2.0, 1e-9);
}

TEST(BimIfcExchangeTest, KeepsWhatOtherProgramsKnowAboutTheirParts) {
    const auto read = IfcDocument::ParseIfc4(FileWith(
        kBoxShape,
        // The wall is red and has a length in millimeters and a quantity.
        "#40= IFCSTYLEDITEM(#30,(#41),$);\n#41= IFCSURFACESTYLE('Red',.BOTH.,(#42));\n#42= IFCSURFACESTYLESHADING(#43,0.);\n#43= IFCCOLOURRGB($,1.,0.,0.);\n"
        "#50= IFCPROPERTYSET('3YvctVUKr0kugbFTf53O9L',$,'Maker',$,(#51,#52));\n#51= IFCPROPERTYSINGLEVALUE('Joint',$,IFCLENGTHMEASURE(12.5),$);\n"
        "#52= IFCPROPERTYLISTVALUE('Colors',$,(IFCLABEL('Red'),IFCLABEL('Blue')),$);\n"
        "#53= IFCRELDEFINESBYPROPERTIES('0ZvctVUKr0kugbFTf53O9L',$,$,$,(#20),#50);\n"
        "#54= IFCELEMENTQUANTITY('1ZvctVUKr0kugbFTf53O9L',$,'Qto_WallBaseQuantities',$,'Counted',(#55));\n#55= IFCQUANTITYLENGTH('Perimeter',$,$,8400.,$);\n"
        "#56= IFCRELDEFINESBYPROPERTIES('2ZvctVUKr0kugbFTf53O9L',$,$,$,(#20),#54);\n"
        // A valve in a system
        "#60= IFCVALVE('3ZvctVUKr0kugbFTf53O9L',$,'Valve',$,$,#14,#16,$,.ISOLATING.);\n#61= IFCRELCONTAINEDINSPATIALSTRUCTURE('0avctVUKr0kugbFTf53O9L',$,$,$,(#60,#70),#7);\n"
        "#62= IFCDISTRIBUTIONSYSTEM('1avctVUKr0kugbFTf53O9L',$,'Heating',$,$,$,.HEATING.);\n#63= IFCRELASSIGNSTOGROUP('2avctVUKr0kugbFTf53O9L',$,$,$,(#60),$,#62);\n"
        // A bar of steel, 1 m long and 16 mm thick
        "#70= IFCREINFORCINGBAR('3avctVUKr0kugbFTf53O9L',$,'Bar',$,$,#14,#71,$,$,16.,$,$,$,$);\n#71= IFCPRODUCTDEFINITIONSHAPE($,$,(#72));\n"
        "#72= IFCSHAPEREPRESENTATION(#9,'Body','AdvancedSweptSolid',(#73));\n#73= IFCSWEPTDISKSOLID(#74,8.,$,$,$);\n#74= IFCPOLYLINE((#75,#76));\n"
        "#75= IFCCARTESIANPOINT((0.,0.,0.));\n#76= IFCCARTESIANPOINT((1000.,0.,0.));\n"));
    ASSERT_TRUE(read.ok) << read.error;
    const auto text = read.value.SerializeIfc4();
    ASSERT_TRUE(text.ok);
    const auto again = IfcDocument::ParseIfc4(text.value);
    ASSERT_TRUE(again.ok) << again.error;
    for (const auto* building : {&read.value, &again.value}) {
        ASSERT_EQ(building->Elements().size(), 3U);
        const auto wall = building->Elements()[0];
        EXPECT_EQ(wall.color, (PartColor{255, 0, 0}));
        EXPECT_EQ(wall.properties.at("Joint"), "0.0125"); // In meters
        EXPECT_EQ(wall.properties.at("Colors"), "Red, Blue");
        EXPECT_EQ(wall.properties.at("Perimeter"), "8.4");
        const auto& homes = building->Homes().at("IFCWALL");
        EXPECT_EQ(homes.at("Joint"), (PropertyHome{"Maker", "Joint", "IFCLENGTHMEASURE"}));
        EXPECT_EQ(homes.at("Perimeter"), (PropertyHome{"Qto_WallBaseQuantities", "Perimeter", "IFCQUANTITYLENGTH"}));
        const auto valve = building->Elements()[1];
        EXPECT_EQ(valve.ifcClass, "IFCVALVE.ISOLATING");
        ASSERT_EQ(building->Systems().size(), 1U);
        EXPECT_EQ(building->Systems()[0].name, "Heating");
        EXPECT_EQ(building->Systems()[0].kind, "IFCDISTRIBUTIONSYSTEM.HEATING");
        EXPECT_EQ(valve.systems, std::vector{building->Systems()[0].id});
        const auto bar = building->Elements()[2];
        EXPECT_EQ(bar.type, IfcElementType::Rebar);
        EXPECT_NEAR(SolidVolume(bar), std::numbers::pi * 0.008 * 0.008, 5e-6);
    }
}

TEST(BimIfcExchangeTest, DamagedFilesFailWithoutHarm) {
    const std::string good = FileWith(kBoxShape);
    for (std::size_t length = 0; length < good.rfind("ENDSEC;"); length += 7) {
        EXPECT_FALSE(IfcDocument::ParseIfc4(good.substr(0, length)).ok) << length;
    }
    // Things that contain themselves, numbers that are out of range, and brackets without an end
    for (const std::string& shape :
         {std::string("#30= IFCMAPPEDITEM(#40,$);\n#40= IFCREPRESENTATIONMAP($,#15);\n"), std::string("#30= IFCBOOLEANRESULT(.UNION.,#30,#30);\n"),
          std::string("#30= IFCTRIANGULATEDFACESET(#34,$,.T.,((1,9,-3),(1E300,0,2)),$);\n#34= IFCCARTESIANPOINTLIST3D(((0.,0.,0.)));\n"),
          std::string("#30= IFCEXTRUDEDAREASOLID(#30,#30,#30,-1E999);\n"), std::string("#30= IFCFACETEDBREP(" + std::string(5000, '(') + std::string(5000, ')') + ");\n")}) {
        EXPECT_TRUE(IfcDocument::ParseIfc4(FileWith(shape)).ok);
    }
}

TEST(BimIfcExchangeTest, NamesAreAlwaysUtf8) {
    const auto nameOf = [](const std::string& written) {
        auto file = FileWith(kBoxShape);
        const std::string name = "Wall; \\X2\\00FC\\X0\\ (A)";
        const auto read = IfcDocument::ParseIfc4(file.replace(file.find(name), name.size(), written));
        return read.ok && read.value.Elements().size() == 1 ? read.value.Elements()[0].name : "not read: " + read.error;
    };
    EXPECT_EQ(nameOf("T\xFCr"), "T\xC3\xBCr") << "Latin-1, as older programs write it";
    EXPECT_EQ(nameOf("T\xC3\xBCr"), "T\xC3\xBCr");
    EXPECT_EQ(nameOf("\xE5\xAE\xB6 \xF0\x9F\x8F\xA0"), "\xE5\xAE\xB6 \xF0\x9F\x8F\xA0");
    EXPECT_EQ(nameOf("a\xE5\xAE"), "a\xC3\xA5\xC2\xAE") << "a letter that is cut off";
    EXPECT_EQ(nameOf("\\X2\\DC00\\X0\\"), "\xEF\xBF\xBD") << "half a letter";
    EXPECT_EQ(nameOf("a\\\\b"), "a\\b");
}

TEST(BimIfcExchangeTest, TheValidatorFindsAMissingEntity) {
    const auto result = IfcDocument::ValidateIfc4Text(FileWith("#30= IFCEXTRUDEDAREASOLID(#99,$,#11,1.);\n"));
    EXPECT_FALSE(result.ok);
    EXPECT_NE(result.error.find("#99"), std::string::npos);
}

TEST(BimElementShapeTest, ShapesFollowTheBoundsAndCanBeMirrored) {
    IfcDocument document;
    document.AddLevel({"L1", "Ground", 0.0});
    ASSERT_TRUE(AdvancedGeometryBuilder::AddAngledWall(document, "W1", "Wall", "L1", {0, 0, 0}, {3, 4, 0}, 0.2, 2.5, "").ok);
    auto wall = *document.FindElement("W1");
    EXPECT_NEAR(SolidVolume(wall), 5.0 * 0.2 * 2.5, 1e-9);
    ASSERT_EQ(BimConstraints::MirrorElement(document, "W1", 'x', 0.0), "W1_MIR");
    const auto mirrored = *document.FindElement("W1_MIR");
    EXPECT_NEAR(SolidVolume(mirrored), 2.5, 1e-9);
    // The lowest corner of the wall is on the other side now
    const auto lowest = [](const IfcElement& element) {
        const auto mesh = ShapeOf(element);
        return std::min_element(mesh.points.begin(), mesh.points.end(), [](const Vec3& a, const Vec3& b) { return a.y < b.y; })->x;
    };
    EXPECT_NEAR(lowest(mirrored), -lowest(wall), 1e-9);
}

TEST(BimElementShapeTest, AGableRoofCountsAsHalfItsBox) {
    const auto house = BimViewerSession::BuildGableHouseTemplate();
    const auto roof = *house.FindElement("ROOF_GABLE");
    EXPECT_NEAR(SolidVolume(roof), roof.bounds.Volume() / 2.0, 1e-9);
    for (const auto& row : house.BuildSchedule()) {
        if (row.type == IfcElementType::Roof) {
            EXPECT_NEAR(row.totalVolumeM3, SolidVolume(roof), 1e-9);
        }
    }
}

TEST(BimElementShapeTest, ASectionBoxCutsTheShape) {
    BimViewerSession session(BimViewerSession::BuildGableHouseTemplate());
    session.SetSectionBox({true, {{0, 0, 0}, {5, 8, 4}}});
    const auto scene = session.BuildRenderScene();
    ASSERT_FALSE(scene.nodes.empty());
    for (const auto& node : scene.nodes) {
        for (const auto& vertex : node.vertices) {
            EXPECT_LE(vertex.position.x, 5.0 + 1e-9) << node.globalId;
            EXPECT_LE(vertex.position.z, 4.0 + 1e-9) << node.globalId;
        }
    }
}

TEST(BimIfcExchangeTests, CutsTheOpeningsOfOtherProgramsIntoTheirWall) {
    // The wall is 4 m by 0.2 m by 2.5 m. The window's opening is as thick as the wall, the round one goes deeper.
    const std::string openings = "#40= IFCOPENINGELEMENT('3YvctVUKr0kugbFTf53O9A',$,$,$,$,#41,#44,$,.OPENING.);\n"
                                 "#41= IFCLOCALPLACEMENT(#14,#42);\n#42= IFCAXIS2PLACEMENT3D(#43,$,$);\n#43= IFCCARTESIANPOINT((-1000.,0.,900.));\n"
                                 "#44= IFCPRODUCTDEFINITIONSHAPE($,$,(#45));\n#45= IFCSHAPEREPRESENTATION(#9,'Body','SweptSolid',(#46));\n"
                                 "#46= IFCEXTRUDEDAREASOLID(#47,$,#11,1200.);\n#47= IFCRECTANGLEPROFILEDEF(.AREA.,$,$,1000.,200.);\n"
                                 "#48= IFCRELVOIDSELEMENT('4YvctVUKr0kugbFTf53O9A',$,$,$,#20,#40);\n"
                                 "#50= IFCOPENINGELEMENT('5YvctVUKr0kugbFTf53O9A',$,$,$,$,#51,#54,$,.OPENING.);\n"
                                 "#51= IFCLOCALPLACEMENT(#14,#52);\n#52= IFCAXIS2PLACEMENT3D(#53,#59,$);\n#53= IFCCARTESIANPOINT((1000.,300.,1500.));\n"
                                 "#54= IFCPRODUCTDEFINITIONSHAPE($,$,(#55));\n#55= IFCSHAPEREPRESENTATION(#9,'Body','SweptSolid',(#56));\n"
                                 "#56= IFCEXTRUDEDAREASOLID(#57,$,#11,600.);\n#57= IFCCIRCLEPROFILEDEF(.AREA.,$,$,300.);\n"
                                 "#58= IFCRELVOIDSELEMENT('6YvctVUKr0kugbFTf53O9A',$,$,$,#20,#50);\n#59= IFCDIRECTION((0.,-1.,0.));\n";
    const auto whole = OnlyElement(FileWith(kBoxShape));
    const auto cut = OnlyElement(FileWith(kBoxShape, openings));
    ExpectSame(cut.bounds, whole.bounds, "the outside stays");
    const double window = 1.0 * 1.2 * 0.2;
    const double round = std::numbers::pi * 0.09 * 0.2;
    EXPECT_NEAR(SolidVolume(cut), 4.0 * 0.2 * 2.5 - window - round, 0.02 * round);
    // The walls in files of this program have their openings already, also in those that it wrote under its earlier name.
    for (const std::string program : {"Spark Designer", "SPARK3D"}) {
        std::string own = FileWith(kBoxShape, openings);
        const std::string nobody = "(''),(''),'','',''";
        own.replace(own.find(nobody), nobody.size(), "(''),(''),'" + program + "','" + program + "',''");
        EXPECT_NEAR(SolidVolume(OnlyElement(own)), SolidVolume(whole), 1e-9) << program;
    }
    // Saved and opened again it is still the same wall.
    const auto read = IfcDocument::ParseIfc4(FileWith(kBoxShape, openings));
    const auto saved = read.value.SerializeIfc4();
    ASSERT_TRUE(saved.ok) << saved.error;
    EXPECT_NEAR(SolidVolume(OnlyElement(saved.value)), SolidVolume(cut), 1e-6);
}
