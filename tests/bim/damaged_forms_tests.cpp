// Forms from files that make no sense. They must not take all memory or time, and the shape in the file stays.
#include "spark3d/bim/building_text.hpp"
#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/part_form.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <numbers>
#include <sstream>

using namespace spark3d::bim;

namespace {

using Texts = std::map<std::string, std::string>;

/// A box with this form, as the reader and older versions of the program could make it
IfcElement Damaged(IfcElementType type, const Texts& texts) {
    IfcElement part;
    part.globalId = "PART_1";
    part.type = type;
    part.bounds = {{0, 0, 0}, {5, 1, 1}};
    part.form = FormFrom(texts);
    if (part.form) {
        part.form->box = part.bounds;
    }
    return part;
}

void ExpectSafe(IfcElementType type, const Texts& texts) {
    IfcDocument building;
    building.AddLevel({"LVL_1", "Ground", 0.0});
    const auto part = Damaged(type, texts);
    ASSERT_TRUE(part.form);
    EXPECT_NE(ProblemOfForm(type, *part.form), "");
    building.AddElement(part);
    UpdateShapes(building);
    const auto& made = building.Elements().front();
    EXPECT_NEAR(made.bounds.Volume(), 5.0, 1e-9);
    EXPECT_NEAR(SolidVolume(made), 5.0, 1e-9);

    const auto read = IfcDocument::ParseIfc4(BuildingText().Write(building));
    ASSERT_TRUE(read) << read.error;
    EXPECT_FALSE(read.value.Elements().front().form);
    EXPECT_NEAR(SolidVolume(read.value.Elements().front()), 5.0, 1e-6);
}

const Texts kRailing{{"Height", "1"}, {"Width", "0.05"}, {"Frame", "0.05"}, {"Across", "1"}, {"Up", "0.1"}};

Texts With(Texts texts, const Texts& more) {
    for (const auto& [key, value] : more) {
        texts[key] = value;
    }
    return texts;
}

} // namespace

TEST(DamagedForms, ARailingNeedsALine) {
    ExpectSafe(IfcElementType::Railing, With(kRailing, {{"Outline", "0 0 0 5 0 0 5 1 0 0 1 0"}}));
}

TEST(DamagedForms, ARailingDoesNotGoStraightUp) {
    ExpectSafe(IfcElementType::Railing, With(kRailing, {{"Line", "0 0 0 0 0 5"}}));
}

TEST(DamagedForms, NoMillionsOfPanesOrBars) {
    const Texts fine{{"Across", "0.02"}, {"Up", "0.02"}};
    ExpectSafe(IfcElementType::CurtainWall, With(With(kRailing, fine), {{"Height", "1000"}, {"Line", "0 0 0 1000 0 0"}}));
    std::ostringstream line;
    for (int i = 0; i < 200; ++i) {
        line << i * 100 << " " << (i % 2) * 100 << " 0 ";
    }
    ExpectSafe(IfcElementType::Railing, With(With(kRailing, fine), {{"Line", line.str()}}));
}

TEST(DamagedForms, ASlopedRoofHasAtMost200Corners) {
    std::ostringstream outline;
    std::string slopes;
    for (int i = 0; i < 600; ++i) {
        const double angle = 2.0 * std::numbers::pi * i / 600;
        outline << 10.0 * std::cos(angle) << " " << 10.0 * std::sin(angle) << " 0 ";
        slopes += "0.5 ";
    }
    ExpectSafe(IfcElementType::Roof, {{"Height", "0.2"}, {"Outline", outline.str()}, {"Slopes", slopes}});
}

TEST(DamagedForms, SizesAndPointsAreNotEndless) {
    EXPECT_FALSE(FormFrom({{"Height", "3"}, {"Width", "0.2"}, {"Line", "0 0 0 1e300 0 0"}}));
    EXPECT_FALSE(FormFrom({{"Height", "1e200"}, {"Outline", "0 0 0 5 0 0 5 1 0 0 1 0"}}));
    IfcElement part;
    SetShape(part, {{{0, 0, 0}, {1, 0, 0}, {0, std::nan(""), 0}}, {{0, 1, 2}}});
    EXPECT_FALSE(part.shape);
}

TEST(DamagedForms, EachKindHasALineOrAnOutline) {
    const PartForm line = RunForm({0, 0, 0}, {5, 0, 0}, 0.2, 3.0);
    const PartForm outline = AreaForm({{{0, 0, 0}, {5, 0, 0}, {5, 4, 0}}}, 0.2);
    EXPECT_EQ(ProblemOfForm(IfcElementType::Wall, line), "");
    EXPECT_NE(ProblemOfForm(IfcElementType::Wall, outline), "");
    EXPECT_EQ(ProblemOfForm(IfcElementType::Roof, outline), "");
    EXPECT_NE(ProblemOfForm(IfcElementType::Roof, line), "");
    EXPECT_NE(ProblemOfForm(IfcElementType::Stair, outline), "");
    EXPECT_NE(ProblemOfForm(IfcElementType::CurtainWall, outline), "");
    PartForm turned = line;
    turned.line.push_back({5, 5, 0});
    EXPECT_NE(ProblemOfForm(IfcElementType::Beam, turned), "");
}
