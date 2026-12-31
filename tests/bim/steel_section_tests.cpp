#include "sample_house.hpp"
#include "spark3d/bim/building_edit.hpp"
#include "spark3d/bim/building_text.hpp"
#include "spark3d/bim/building_types.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_amounts.hpp"
#include "spark3d/bim/part_form.hpp"
#include "spark3d/bim/steel_sections.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <utility>

using namespace spark3d::bim;

namespace {

/// IPE 200 without its round corners
SteelSection Ipe200() {
    const double w = 0.05;
    const double h = 0.1;
    const double t = 0.0028;
    const double f = h - 0.0085;
    return {"IPE 200", {{{-w, -h}, {w, -h}, {w, -f}, {t, -f}, {t, f}, {w, f}, {w, h}, {-w, h}, {-w, f}, {-t, f}, {-t, -f}, {-w, -f}}}};
}

IfcDocument Frame() {
    IfcDocument building("Frame");
    building.AddLevel({"L1", "Ground", 0.0});
    building.AddLevel({"L2", "Roof", 3.0});
    EXPECT_TRUE(BimAuthoring::AddStructuralColumn(building, "COLUMN", "Column 1", "L1", "L2", 1.0, 2.0, 0.3, "Steel S235"));
    EXPECT_TRUE(BimAuthoring::AddStructuralBeam(building, "BEAM", "Beam 1", "L2", {1, 2, 0}, {5, 2, 0}, 0.2, 0.3, 0.0, "Steel S235"));
    EXPECT_TRUE(BimAuthoring::AddStructuralBeam(building, "SLANTED", "Beam 2", "L2", {1, 2, 0}, {4, 6, 0}, 0.2, 0.3, 0.0, "Steel S235"));
    return building;
}

} // namespace

TEST(SteelSections, ValuesFollowFromTheEdges) {
    const auto values = ValuesOf(Ipe200().edges);
    EXPECT_NEAR(values.area * 1e4, 27.25, 0.02);
    EXPECT_NEAR(values.iy * 1e8, 1846.0, 5.0);
    EXPECT_NEAR(values.iz * 1e8, 142.0, 0.5);
    EXPECT_NEAR(values.iyz, 0.0, 1e-14);
    EXPECT_NEAR(values.wy * 1e6, 184.6, 0.5);
    EXPECT_NEAR(values.torsion * 1e8, 5.0, 1.0);
    const auto beam = RectangleValues(0.2, 0.4);
    EXPECT_NEAR(beam.iy, 0.2 * 0.4 * 0.4 * 0.4 / 12.0, 1e-12);
    EXPECT_NEAR(beam.wz, 0.4 * 0.2 * 0.2 / 6.0, 1e-12);
    // A square tube
    const auto ring = [](double s) { return std::vector<Vec3>{{-s, -s}, {s, -s}, {s, s}, {-s, s}}; };
    const auto tube = ValuesOf({ring(0.05), ring(0.045)});
    EXPECT_NEAR(tube.area, 0.01 - 0.0081, 1e-12);
    EXPECT_NEAR(tube.torsion, 0.005 * 0.095 * 0.095 * 0.095, 4e-8);
    EXPECT_NEAR(tube.Least(), tube.iy, 1e-12);
}

TEST(SteelSections, BeamsAndColumnsTakeASectionAndItsType) {
    auto building = Frame();
    const double top = building.FindElement("BEAM")->bounds.max.z;
    ASSERT_TRUE(GiveSection(building, {"BEAM", "COLUMN", "SLANTED"}, Ipe200(), 0.0));
    UpdateShapes(building);
    const double area = ValuesOf(Ipe200().edges).area;
    const auto beam = *building.FindElement("BEAM");
    EXPECT_NEAR(SolidVolume(beam), area * 4.0, 1e-9);
    EXPECT_NEAR(beam.bounds.max.z, top, 1e-9);
    EXPECT_NEAR(beam.bounds.SizeZ(), 0.2, 1e-9);
    EXPECT_NEAR(beam.bounds.SizeY(), 0.1, 1e-9);
    EXPECT_NEAR(SolidVolume(*building.FindElement("SLANTED")), area * 5.0, 1e-9);
    const auto column = *building.FindElement("COLUMN");
    EXPECT_NEAR(SolidVolume(column), area * 3.0, 1e-9);
    EXPECT_NEAR(column.bounds.Center().x, 1.0, 1e-9);
    EXPECT_NEAR(PartAmounts(building).MassOf(column), area * 3.0 * 7850.0, 1.0);
    EXPECT_EQ(beam.familyTypeId, "Beam IPE 200, Steel S235");

    // Its type gives the section to others.
    ASSERT_TRUE(BimAuthoring::AddStructuralBeam(building, "MORE", "Beam 3", "L2", {1, 0, 0}, {5, 0, 0}, 0.2, 0.3, 0.0, "Concrete"));
    ASSERT_TRUE(ApplyType(building, {"MORE"}, beam.familyTypeId));
    EXPECT_NEAR(SolidVolume(*building.FindElement("MORE")), area * 4.0, 1e-9);
}

TEST(SteelSections, TurnAndTakeAway) {
    auto building = Frame();
    ASSERT_TRUE(GiveSection(building, {"BEAM", "COLUMN"}, Ipe200(), 90.0));
    EXPECT_NEAR(building.FindElement("BEAM")->bounds.SizeZ(), 0.1, 1e-9);
    EXPECT_NEAR(building.FindElement("COLUMN")->bounds.SizeX(), 0.2, 1e-9);
    ASSERT_TRUE(TurnParts(building, {"COLUMN"}, {1, 2, 0}, 90.0));
    const auto column = *building.FindElement("COLUMN");
    EXPECT_NEAR(column.bounds.SizeX(), 0.1, 1e-9);
    EXPECT_EQ(column.form->section.name, "IPE 200");
    EXPECT_NEAR(std::abs(column.form->turn), 180.0, 1e-9);

    // Another height by hand makes a rectangle of it.
    auto form = *building.FindElement("BEAM")->form;
    form.height = 0.5;
    ASSERT_TRUE(ChangeForm(building, "BEAM", form));
    EXPECT_TRUE(building.FindElement("BEAM")->form->section.IsEmpty());
    ASSERT_TRUE(GiveSection(building, {"COLUMN"}, {}, 0.0));
    EXPECT_TRUE(IsPlainBox(*building.FindElement("COLUMN")));
    EXPECT_FALSE(GiveSection(building, {"NONE"}, Ipe200(), 0.0));
}

TEST(SteelSections, AreKeptInTheFile) {
    auto building = Frame();
    ASSERT_TRUE(GiveSection(building, {"BEAM", "COLUMN", "SLANTED"}, Ipe200(), 30.0));
    UpdateShapes(building);
    const auto text = building.SerializeIfc4().value;
    EXPECT_NE(text.find("IFCEXTRUDEDAREASOLID"), std::string::npos);
    EXPECT_NE(text.find("'IPE 200'"), std::string::npos);
    const auto read = IfcDocument::ParseIfc4(text);
    ASSERT_TRUE(read);
    for (const char* id : {"BEAM", "COLUMN", "SLANTED"}) {
        const auto before = *building.FindElement(id);
        const auto after = *read.value.FindElement(id);
        ASSERT_TRUE(after.form) << id;
        EXPECT_EQ(after.form->section, before.form->section) << id;
        EXPECT_NEAR(after.form->turn, 30.0, 1e-9);
        EXPECT_NEAR(SolidVolume(after), SolidVolume(before), 1e-7) << id;
        for (const auto& [a, b] : {std::pair{after.bounds.min, before.bounds.min}, std::pair{after.bounds.max, before.bounds.max}}) {
            EXPECT_NEAR(a.x, b.x, 1e-5) << id;
            EXPECT_NEAR(a.y, b.y, 1e-5) << id;
            EXPECT_NEAR(a.z, b.z, 1e-5) << id;
        }
    }
    EXPECT_EQ(read.value.FindFamilyType("Beam IPE 200, Steel S235")->section, Ipe200());
}
