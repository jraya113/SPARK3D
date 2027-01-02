// A drawing that is made by itself
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/feature_notes.hpp"
#include "spark3d/drawing/first_drawing.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>

namespace {

using namespace spark3d::drawing;
using spark3d::kernel::BooleanOp;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;

ModelBody Body(const std::string& id, const Shape& shape) {
    ModelBody body{id, shape, {}};
    for (std::size_t i = 0; i < KernelAdapter::EnumerateEdges(shape).size(); ++i) {
        body.edgeIds.push_back("edge" + std::to_string(i));
    }
    return body;
}

class FirstDrawingTest : public ::testing::Test {
protected:
    FirstDrawing Make(std::vector<ModelBody> bodies) {
        for (const auto& body : bodies) {
            info.parts.push_back({{body.id}, body.id, body.id, "Steel"});
        }
        model = std::make_unique<Model>(std::move(bodies));
        const auto made = MakeFirstDrawing(drawing, 0, *model, info, View{}, options);
        EXPECT_TRUE(made.ok) << made.error;
        return made.value;
    }
    const Sheet& sheet() const { return drawing.sheets[0]; }
    std::shared_ptr<const ViewGeometry> Shown(int view) const { return model->Geometry(sheet(), *FindView(sheet(), view)); }
    std::vector<double> Sizes() const {
        std::vector<double> out;
        for (const auto& d : sheet().dimensions) {
            out.push_back(Measure(*Shown(d.view), d).value_or(-1.0));
        }
        std::sort(out.begin(), out.end());
        return out;
    }
    bool Has(double size) const {
        const auto all = Sizes();
        return std::any_of(all.begin(), all.end(), [size](double each) { return std::abs(each - size) < 1.0e-6; });
    }

    Drawing drawing = NewDrawing();
    DocumentInfo info{"Part", "Steel", "2026-01-01"};
    FirstDrawingOptions options;
    std::unique_ptr<Model> model;
};

Shape Plate() {
    Shape plate = KernelAdapter::MakeBox(80.0, 50.0, 10.0).value;
    for (const double u : {10.0, 70.0}) {
        for (const double v : {10.0, 40.0}) {
            plate = KernelAdapter::Boolean(plate, KernelAdapter::MakeCylinder(3.0, 40.0, {{u, v, -10.0}, {0.0, 0.0, 1.0}}).value, BooleanOp::Cut).value;
        }
    }
    return plate;
}

TEST_F(FirstDrawingTest, APlateShowsItsHolesAndItsThickness) {
    const auto made = Make({Body("plate", Plate())});
    EXPECT_FALSE(made.isCrowded);
    ASSERT_EQ(made.views.size(), 3U) << "the front, one more side and the picture";
    EXPECT_EQ(Shown(made.views[0])->holes.size(), 4U) << "the side with the holes is the front";
    EXPECT_TRUE(FindView(sheet(), made.views[2])->pictorial);
    for (const double size : {10.0, 50.0, 80.0, 70.0, 40.0}) {
        EXPECT_TRUE(Has(size)) << size;
    }
    ASSERT_EQ(made.notes, 1) << "once for all four";
    EXPECT_EQ(TextOf(sheet().notes[0], *Shown(sheet().notes[0].view), 1.0, DimensionStandard::Asme).value_or(""), "4X Ø6 THRU");
    EXPECT_TRUE(std::none_of(sheet().dimensions.begin(), sheet().dimensions.end(), [](const auto& d) { return d.kind == DimensionKind::Diameter; }));
}

TEST_F(FirstDrawingTest, NotesThatWereThereBeforeStay) {
    Note general;
    general.text = "Break sharp edges";
    general.at = {15.0, 15.0};
    const int id = AddNote(drawing, drawing.sheets[0], general);
    const auto made = Make({Body("plate", Plate())});
    EXPECT_EQ(made.notes, 1);
    ASSERT_EQ(sheet().notes.size(), 2U);
    EXPECT_EQ(sheet().notes[0].id, id);
    EXPECT_EQ(sheet().notes[0].text, "Break sharp edges");
}

TEST_F(FirstDrawingTest, SizesStayClearOfTheGeneralNotes) {
    ASSERT_EQ(drawing.standard, DimensionStandard::Asme);
    ResizeSheet(drawing.sheets[0], 420.0, 297.0);
    const auto made = Make({Body("plate", KernelAdapter::MakeBox(90.0, 60.0, 12.0).value)});
    EXPECT_FALSE(made.isCrowded);
    const auto [low, high] = TitleBlockAndNotesArea(drawing, sheet());
    EXPECT_LT(low.u, TitleBlockArea(sheet())[0].u);
    for (const auto& d : sheet().dimensions) {
        const View& view = *FindView(sheet(), d.view);
        const auto text = ToSheet(view, d.textAt);
        const double right = ToSheet(view, Shown(d.view)->high).u;
        EXPECT_TRUE(right < low.u || text.v > high.v) << text.u << " " << text.v;
    }
}

TEST_F(FirstDrawingTest, ABossOnAPlateHasStepsButNoSizeToItsSeam) {
    const auto plate = KernelAdapter::MakeBox(100.0, 60.0, 12.0).value;
    const auto boss = KernelAdapter::MakeCylinder(14.0, 18.0, {{50.0, 30.0, 12.0}, {0.0, 0.0, 1.0}}).value;
    static_cast<void>(Make({Body("part", KernelAdapter::Boolean(plate, boss, BooleanOp::Fuse).value)}));
    for (const double size : {100.0, 60.0, 50.0, 28.0}) {
        EXPECT_TRUE(Has(size)) << size;
    }
    EXPECT_TRUE(Has(12.0) || Has(18.0)) << "how thick the plate is";
    EXPECT_FALSE(Has(64.0)) << "the line where the round face closes is no edge";
    EXPECT_FALSE(Has(36.0));
}

TEST_F(FirstDrawingTest, AShaftLiesLevel) {
    const auto thin = KernelAdapter::MakeCylinder(8.0, 60.0, {{0.0, 0.0, 0.0}, {0.0, 0.0, 1.0}}).value;
    const auto thick = KernelAdapter::MakeCylinder(15.0, 40.0, {{0.0, 0.0, 60.0}, {0.0, 0.0, 1.0}}).value;
    const auto made = Make({Body("shaft", KernelAdapter::Boolean(thin, thick, BooleanOp::Fuse).value)});
    ASSERT_EQ(made.views.size(), 3U) << "nothing new from above";
    const auto front = Shown(made.views[0]);
    EXPECT_NEAR(front->high.u - front->low.u, 100.0, 1.0e-3);
    EXPECT_NEAR(front->high.v - front->low.v, 30.0, 1.0e-3);
    EXPECT_TRUE(Has(100.0));
    EXPECT_TRUE(Has(30.0));
    EXPECT_TRUE(Has(60.0) || Has(40.0)) << "where the step is";
}

TEST_F(FirstDrawingTest, NothingLiesOnAnotherViewInEitherProjection) {
    for (const auto projection : {Projection::ThirdAngle, Projection::FirstAngle}) {
        drawing = NewDrawing();
        drawing.projection = projection;
        info.parts.clear();
        auto shape = Plate();
        shape = KernelAdapter::Boolean(shape, KernelAdapter::MakeCylinder(12.0, 40.0, {{40.0, 25.0, 5.0}, {0.0, 0.0, 1.0}}).value, BooleanOp::Fuse).value;
        const auto made = Make({Body("part", shape)});
        EXPECT_FALSE(made.isCrowded);
        const auto low = [&](int id) { return ToSheet(*FindView(sheet(), id), Shown(id)->low); };
        const auto high = [&](int id) { return ToSheet(*FindView(sheet(), id), Shown(id)->high); };
        for (std::size_t i = 0; i < made.views.size(); ++i) {
            EXPECT_GT(low(made.views[i]).u, kFrameMargin);
            EXPECT_LT(high(made.views[i]).v, sheet().height - kFrameMargin);
            for (std::size_t k = i + 1; k < made.views.size(); ++k) {
                const auto a = made.views[i];
                const auto b = made.views[k];
                EXPECT_TRUE(high(a).u < low(b).u || high(b).u < low(a).u || high(a).v < low(b).v || high(b).v < low(a).v) << i << " and " << k;
            }
        }
    }
}

Shape Round(double radius, double from, double to) { return KernelAdapter::MakeCylinder(radius, to - from, {{from, 0.0, 0.0}, {1.0, 0.0, 0.0}}).value; }
Shape Cut(const Shape& body, const Shape& tool) { return KernelAdapter::Boolean(body, tool, BooleanOp::Cut).value; }
Shape Joined(const Shape& body, const Shape& tool) { return KernelAdapter::Boolean(body, tool, BooleanOp::Fuse).value; }

TEST_F(FirstDrawingTest, ATurnedPartHasItsDiametersBesideItsLengths) {
    const auto made = Make({Body("shaft", Joined(Joined(Round(15.0, 0.0, 50.0), Round(20.0, 50.0, 110.0)), Round(12.5, 110.0, 145.0)))});
    EXPECT_FALSE(made.isCrowded);
    for (const double size : {30.0, 40.0, 25.0, 50.0, 35.0, 145.0}) {
        EXPECT_TRUE(Has(size)) << size;
    }
    int diameters = 0;
    for (const auto& d : sheet().dimensions) {
        EXPECT_NE(d.kind, DimensionKind::Diameter) << "each diameter stands once, beside the lengths";
        diameters += d.prefix == "\u00d8" ? 1 : 0;
    }
    EXPECT_EQ(diameters, 3);
}

TEST_F(FirstDrawingTest, AHoleIntoAClosedRoomHasADepth) {
    // A bottle: its neck opens into the room inside.
    const auto outside = Joined(Round(35.0, 0.0, 110.0), Round(14.0, 110.0, 130.0));
    const auto made = Make({Body("bottle", Cut(Cut(outside, Round(33.0, 2.0, 108.0)), Round(12.0, 100.0, 140.0)))});
    ASSERT_EQ(made.notes, 1);
    const auto text = TextOf(sheet().notes[0], *Shown(sheet().notes[0].view), 1.0, DimensionStandard::Asme).value_or("");
    EXPECT_EQ(text.find("THRU"), std::string::npos) << text;
    EXPECT_NE(text.find("22"), std::string::npos) << text;
}

TEST_F(FirstDrawingTest, AFlangeHasItsBoltCircle) {
    auto flange = Cut(Round(60.0, 0.0, 12.0), Round(20.0, -5.0, 20.0));
    for (const double v : {-32.0, 32.0}) {
        for (const double w : {-32.0, 32.0}) {
            flange = Cut(flange, KernelAdapter::MakeCylinder(5.0, 40.0, {{-5.0, v, w}, {1.0, 0.0, 0.0}}).value);
        }
    }
    static_cast<void>(Make({Body("flange", flange)}));
    EXPECT_TRUE(Has(64.0 * std::sqrt(2.0)));
    EXPECT_FALSE(Has(64.0)) << "no places of the single holes";
}

TEST_F(FirstDrawingTest, FinsHaveOneSizeForTheirDistances) {
    auto sink = KernelAdapter::MakeBox(100.0, 60.0, 6.0).value;
    for (int i = 0; i < 12; ++i) {
        sink = Joined(sink, KernelAdapter::MakeBox(2.0, 60.0, 30.0, {3.0 + 8.0 * i, 0.0, 6.0}).value);
    }
    const auto made = Make({Body("sink", sink)});
    EXPECT_FALSE(made.isCrowded);
    const auto pitch = std::find_if(sheet().dimensions.begin(), sheet().dimensions.end(), [](const Dimension& d) { return d.prefix == "11x "; });
    ASSERT_NE(pitch, sheet().dimensions.end());
    EXPECT_NEAR(Measure(*Shown(pitch->view), *pitch).value_or(0.0), 8.0, 1.0e-6);
    EXPECT_LT(made.dimensions, 12);
}

TEST_F(FirstDrawingTest, ABarWithRoundEndsSaysHowFarItsHolesAreApart) {
    const auto disc = [](double u, double radius) { return KernelAdapter::MakeCylinder(radius, 8.0, {{u, 8.0, 0.0}, {0.0, 0.0, 1.0}}).value; };
    auto bar = Joined(Joined(KernelAdapter::MakeBox(80.0, 16.0, 8.0).value, disc(0.0, 8.0)), disc(80.0, 8.0));
    bar = Cut(Cut(bar, disc(0.0, 4.0)), disc(80.0, 4.0));
    static_cast<void>(Make({Body("bar", bar)}));
    EXPECT_TRUE(Has(80.0));
    EXPECT_TRUE(Has(8.0));
    EXPECT_TRUE(Has(16.0));
}

TEST_F(FirstDrawingTest, AnAssemblyGetsItsListAndBalloons) {
    const auto base = KernelAdapter::MakeBox(80.0, 50.0, 10.0).value;
    const auto post = KernelAdapter::MakeCylinder(6.0, 40.0, {{40.0, 25.0, 10.0}, {0.0, 0.0, 1.0}}).value;
    const auto made = Make({Body("base", base), Body("post", post)});
    EXPECT_EQ(made.views.size(), 4U);
    EXPECT_EQ(made.balloons, 2);
    ASSERT_EQ(sheet().tables.size(), 1U);
    EXPECT_EQ(sheet().tables[0].kind, TableKind::Parts);
    EXPECT_EQ(Sizes(), (std::vector<double>{50.0, 50.0, 80.0})) << "only how large it is";
    EXPECT_NEAR(std::abs(FindView(sheet(), made.views[0])->frame.up.z), 1.0, 1.0e-9) << "an assembly stands as it was built";
}

TEST_F(FirstDrawingTest, RefusesWhatItCannotDo) {
    model = std::make_unique<Model>(std::vector<ModelBody>{});
    EXPECT_FALSE(MakeFirstDrawing(drawing, 0, *model, info, View{}, options).ok);
    static_cast<void>(Make({Body("plate", Plate())}));
    EXPECT_FALSE(MakeFirstDrawing(drawing, 0, *model, info, View{}, options).ok) << "the sheet is no longer empty";
    Drawing other = NewDrawing();
    Model huge({Body("huge", KernelAdapter::MakeBox(9.0e5, 9.0e5, 9.0e5).value)});
    EXPECT_FALSE(MakeFirstDrawing(other, 0, huge, info, View{}, options).ok);
    EXPECT_TRUE(other.sheets[0].views.empty());
}

} // namespace
