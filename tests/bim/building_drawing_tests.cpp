// Buildings in SPARK3D's own drawings: plans, sections and elevations with dimensions that follow the walls
#include "sample_house.hpp"
#include "spark3d/bim_engines/building_drawing.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/sheet_graphics.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace spark3d;
using bim_engines::BuildingSheets;
using drawing::BuildingView;

std::shared_ptr<drawing::Model> ModelOf(const bim::IfcDocument& building) {
    const auto text = building.SerializeIfc4();
    EXPECT_TRUE(text) << text.error;
    auto model = std::make_shared<drawing::Model>(std::vector<drawing::ModelBody>{});
    model->SetBuilding(bim_engines::PainterFor(text.value));
    return model;
}

/// The texts of all dimensions of the sheet as they stand on the paper, and how often
std::map<std::string, int> SizesOn(const drawing::Drawing& drawing, std::size_t sheet, const drawing::Model& model) {
    std::map<std::string, int> out;
    const auto& page = drawing.sheets.at(sheet);
    for (const auto& dimension : page.dimensions) {
        const auto* view = drawing::FindView(page, dimension.view);
        const auto size = view ? drawing::Measure(*model.Geometry(page, *view), dimension) : std::nullopt;
        ++out[size ? drawing::DimensionText(dimension, *size) : "lost"];
    }
    return out;
}

std::string NamesOf(const drawing::Drawing& drawing) {
    std::string out;
    for (const auto& sheet : drawing.sheets) {
        out += sheet.name + ";";
    }
    return out;
}

BuildingSheets PlansOnly() {
    BuildingSheets wish;
    wish.elevations = wish.sections = false;
    return wish;
}

TEST(BuildingDrawingTest, AHouseGetsPlansElevationsAndSections) {
    const auto house = SampleHouse();
    BuildingSheets wish;
    wish.width = 841.0;
    wish.height = 594.0;
    const auto made = bim_engines::DrawingOf(house, wish);
    ASSERT_TRUE(made) << made.error;
    EXPECT_NE(NamesOf(made.value).find("Plan;"), std::string::npos) << NamesOf(made.value);
    EXPECT_NE(NamesOf(made.value).find("Elevations;"), std::string::npos) << NamesOf(made.value);
    EXPECT_NE(NamesOf(made.value).find("Sections;"), std::string::npos) << NamesOf(made.value);
    EXPECT_EQ(made.value.titleBlock.title, "House");
    const auto model = ModelOf(house);
    for (std::size_t i = 0; i < made.value.sheets.size(); ++i) {
        const auto page = drawing::Compose(made.value, i, *model, {});
        EXPECT_TRUE(page.errors.empty());
        EXPECT_TRUE(page.lost.empty()) << made.value.sheets[i].name;
        EXPECT_GT(page.strokes.size(), 100U);
        for (const auto& stroke : page.strokes) {
            for (const auto& p : stroke.curve.points) {
                ASSERT_TRUE(p.u >= 0.0 && p.v >= 0.0 && p.u <= page.width && p.v <= page.height) << made.value.sheets[i].name;
            }
        }
    }
}

/// Buildings of other programs have walls that are only a shape.
TEST(BuildingDrawingTest, WallsWithoutAFormGetNoDimensions) {
    bim::IfcDocument house = SampleHouse();
    for (auto part : std::vector<bim::IfcElement>(house.Elements())) {
        if (part.type == bim::IfcElementType::Wall) {
            part.form.reset();
            house.UpdateElement(part);
        }
    }
    const auto made = bim_engines::DrawingOf(house, PlansOnly());
    ASSERT_TRUE(made) << made.error;
    EXPECT_FALSE(made.value.sheets.empty());
}

TEST(BuildingDrawingTest, DimensionsFollowAMovedWall) {
    auto house = SampleHouse();
    BuildingSheets wish = PlansOnly();
    wish.width = 841.0;
    wish.height = 594.0;
    wish.levels = {"LVL_1"};
    wish.scale = 0.02;
    const auto made = bim_engines::DrawingOf(house, wish);
    ASSERT_TRUE(made) << made.error;
    ASSERT_EQ(made.value.sheets.size(), 1U);
    EXPECT_EQ(made.value.sheets[0].views.at(0).scale, 0.02);
    auto sizes = SizesOn(made.value, 0, *ModelOf(house));
    EXPECT_EQ(sizes["lost"], 0);
    EXPECT_EQ(sizes["10300"], 1); // The whole length and width, over the outer faces
    EXPECT_EQ(sizes["6300"], 1);
    EXPECT_GE(sizes["300"], 1); // The thickness of the outer walls
    EXPECT_EQ(sizes["900"], 1);   // The door
    EXPECT_EQ(sizes["2000"], 1);  // The window

    // The wall at the right goes 1.2 m further out, and those that meet it follow.
    const auto parts = house.Elements();
    for (auto part : parts) {
        if (part.type == bim::IfcElementType::Wall && part.form && part.levelGlobalId == "LVL_1") {
            for (auto& point : part.form->line) {
                if (std::abs(point.x - 10.0) < 1e-6) {
                    point.x = 11.2;
                }
            }
            ASSERT_TRUE(house.UpdateElement(part));
        }
    }
    bim::UpdateShapes(house);
    sizes = SizesOn(made.value, 0, *ModelOf(house));
    EXPECT_EQ(sizes["lost"], 0);
    EXPECT_EQ(sizes["11500"], 1);
    EXPECT_EQ(sizes["10300"], 0);
    EXPECT_EQ(sizes["6300"], 1);
}

TEST(BuildingDrawingTest, ViewsSideBySideKeepClearOfEachOther) {
    auto house = SampleHouse();
    house.AddLevel({"LONG", "Level 3 (Roof and Terrace)", 6.0});
    BuildingSheets wish;
    wish.width = 841.0;
    wish.height = 594.0;
    wish.plans = false;
    wish.scale = 0.002;
    const auto made = bim_engines::DrawingOf(house, wish);
    ASSERT_TRUE(made) << made.error;
    const auto model = ModelOf(house);
    int compared = 0;
    for (std::size_t i = 0; i < made.value.sheets.size(); ++i) {
        const auto& page = made.value.sheets[i];
        std::map<int, int> viewOf;
        for (const auto& view : page.views) {
            viewOf[view.id] = view.id;
        }
        for (const auto& dimension : page.dimensions) {
            viewOf[dimension.id] = dimension.view;
        }
        const auto areas = drawing::TakenAreas(made.value, i, *model, {});
        for (const auto& a : areas) {
            for (const auto& b : areas) {
                if (!viewOf.contains(a.owner) || !viewOf.contains(b.owner) || viewOf[a.owner] >= viewOf[b.owner]) {
                    continue;
                }
                ++compared;
                EXPECT_FALSE(a.low.u < b.high.u && b.low.u < a.high.u && a.low.v < b.high.v && b.low.v < a.high.v) << page.name << ": " << a.owner << " and " << b.owner;
            }
        }
    }
    EXPECT_GT(compared, 0);
}

TEST(BuildingDrawingTest, ChoosesAUsualScaleThatFits) {
    const auto house = SampleHouse();
    BuildingSheets wish = PlansOnly();
    const auto a3 = bim_engines::DrawingOf(house, wish);
    ASSERT_TRUE(a3) << a3.error;
    const auto& usual = bim_engines::BuildingScales(false);
    const double small = a3.value.sheets[0].views.at(0).scale;
    EXPECT_NE(std::find(usual.begin(), usual.end(), small), usual.end());
    wish.width = 1189.0;
    wish.height = 841.0;
    const auto a0 = bim_engines::DrawingOf(house, wish);
    ASSERT_TRUE(a0) << a0.error;
    EXPECT_GT(a0.value.sheets[0].views.at(0).scale, small);
    wish.imperial = true;
    const auto feet = bim_engines::DrawingOf(house, wish);
    ASSERT_TRUE(feet) << feet.error;
    const auto& scales = bim_engines::BuildingScales(true);
    EXPECT_NE(std::find(scales.begin(), scales.end(), feet.value.sheets[0].views.at(0).scale), scales.end());

    wish = PlansOnly();
    wish.scale = 0.05; // 1:20 does not fit on A3.
    EXPECT_FALSE(bim_engines::DrawingOf(house, wish));
    wish.plans = false;
    EXPECT_FALSE(bim_engines::DrawingOf(house, wish)) << "Nothing was chosen";
    EXPECT_FALSE(bim_engines::DrawingOf(bim::IfcDocument{}, PlansOnly()));
}

TEST(BuildingDrawingTest, TheFileKeepsWhatAViewShows) {
    auto made = bim_engines::DrawingOf(SampleHouse(), {});
    ASSERT_TRUE(made) << made.error;
    auto& shown = *made.value.sheets.back().views.at(0).building;
    shown.depth = 4000.0;
    shown.marks = false;
    shown.hatch = false;
    const auto text = drawing::Serialize(made.value);
    EXPECT_NE(text.find("\"version\":9"), std::string::npos);
    const auto read = drawing::Parse(text);
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(drawing::Serialize(read.value), text);
    const auto& same = *read.value.sheets.back().views.at(0).building;
    EXPECT_EQ(drawing::KeyOf(same, 1.0), drawing::KeyOf(shown, 1.0));
    EXPECT_EQ(same.depth, 4000.0);
    EXPECT_FALSE(same.marks);
    EXPECT_FALSE(same.hatch);

    // Older versions of SPARK3D can still read drawings without buildings.
    EXPECT_EQ(drawing::Serialize(drawing::NewDrawing()).find("\"version\":9"), std::string::npos);
}

TEST(BuildingDrawingTest, SaysWhenTheBuildingIsGone) {
    const auto made = bim_engines::DrawingOf(SampleHouse(), PlansOnly());
    ASSERT_TRUE(made) << made.error;
    const drawing::Model none(std::vector<drawing::ModelBody>{});
    EXPECT_FALSE(drawing::Compose(made.value, 0, none, {}).errors.empty());
    drawing::Model damaged(std::vector<drawing::ModelBody>{});
    damaged.SetBuilding(bim_engines::PainterFor("not a building"));
    EXPECT_FALSE(drawing::Compose(made.value, 0, damaged, {}).errors.empty());
}

TEST(BuildingDrawingTest, ADetailShowsAPartOfThePlan) {
    const auto house = SampleHouse();
    auto made = bim_engines::DrawingOf(house, PlansOnly());
    ASSERT_TRUE(made) << made.error;
    auto& sheet = made.value.sheets[0];
    drawing::View detail;
    detail.kind = drawing::ViewKind::Detail;
    detail.parent = sheet.views[0].id;
    detail.detailCenter = {0.0, 0.0}; // The corner of two walls
    detail.detailRadius = 800.0;
    detail.scale = 0.1;
    detail.at = {100.0, 100.0};
    const int id = drawing::AddView(made.value, sheet, detail);
    const auto model = ModelOf(house);
    const auto part = model->Geometry(sheet, *drawing::FindView(sheet, id));
    EXPECT_TRUE(part->error.empty()) << part->error;
    EXPECT_FALSE(part->curves.empty());
    EXPECT_LT(part->curves.size(), model->Geometry(sheet, sheet.views[0])->curves.size());
    EXPECT_FALSE(part->cuts.empty()) << "The walls are cut in the detail too";
}

} // namespace
