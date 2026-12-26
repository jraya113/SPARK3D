// Views that show only some of the bodies of a model
#include "spark3d/drawing/arrange.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/first_drawing.hpp"
#include "spark3d/drawing/view_geometry.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {

using namespace spark3d::drawing;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Shape;

ModelBody Box(const std::string& id, double dx, double dy, double dz, const Vec3& at) {
    ModelBody body{id, KernelAdapter::MakeBox(dx, dy, dz, at).value, {}};
    for (std::size_t i = 0; i < KernelAdapter::EnumerateEdges(body.shape).size(); ++i) {
        body.edgeIds.push_back("edge" + std::to_string(i));
    }
    return body;
}

/// The length of the edge between these two points, as a size of the model.
ModelDimension LengthBetween(const std::string& id, const Vec3& from, const Vec3& to) {
    ModelDimension size;
    size.id = id;
    size.size.text.kind = DimensionKind::Aligned;
    for (const auto& end : {from, to}) {
        size.size.places.push_back({ModelPlace::Kind::Point, end, {}, 0.0, {}});
    }
    size.frame = FrameOf(StandardView::Top);
    return size;
}

ModelAnnotation NoteAt(int id, const Vec3& tip) {
    ModelAnnotation note;
    note.id = id;
    note.frame = FrameOf(StandardView::Top);
    note.tip = tip;
    note.at = tip;
    note.content = std::string("NOTE ") + std::to_string(id);
    return note;
}

/// A table seen from above: a plate of 100 x 60 with two feet of 10 x 10 under it, one at each end.
class BodiesTest : public ::testing::Test {
protected:
    explicit BodiesTest(int source = 0) {
        std::vector<ModelBody> bodies{Box("plate", 100.0, 60.0, 5.0, {0.0, 0.0, 20.0}), Box("left", 10.0, 10.0, 20.0, {0.0, 0.0, 0.0}), Box("right", 10.0, 10.0, 20.0, {90.0, 0.0, 0.0})};
        std::vector<Arrangement> apart(1);
        apart[0].id = 1;
        apart[0].moved = {{"right", {50.0, 0.0, 0.0}}};
        std::vector<FlatSheet> none;
        // A bead between the plate and the left foot, and a note on it
        auto weld = NoteAt(3, {5.0, 10.0, 20.0});
        weld.weld = ModelWeld{{KernelAdapter::MakeBox(10.0, 2.0, 2.0, {0.0, 10.0, 18.0}).value}, 10.0, 40.0, {}, {}};
        std::vector<ModelAnnotation> notes{NoteAt(1, {50.0, 30.0, 25.0}), NoteAt(2, {95.0, 5.0, 0.0}), weld};
        SetSource(source, bodies, apart, none);
        model = std::make_shared<Model>(std::move(bodies), std::move(notes), std::move(apart));
        model->SetDimensions({LengthBetween("plate/1", {0.0, 0.0, 25.0}, {100.0, 0.0, 25.0}), LengthBetween("right/1", {90.0, 0.0, 0.0}, {100.0, 0.0, 0.0})});
        info.parts = {{{"plate"}, "P-1", "Plate", "Steel"}, {{"left", "right"}, "F-1", "Foot", "Steel"}};
        info.parts[1].mass = 0.6;
        info.parts[1].values = {{"totalMass", "1.2 kg"}};
        info.cuts = {{"SHS 10x10", 2, 20.0, {}, 0.6, {"left", "right"}}, {"SHS 100", 1, 100.0, {}, 1.0, {"plate"}}};
    }

    int AddTop(std::vector<std::string> bodies, int arrangement = 0) {
        View view;
        view.frame = FrameOf(StandardView::Top);
        view.at = {100.0, 150.0};
        view.hiddenLines = true;
        view.arrangement = arrangement;
        view.bodies = std::move(bodies);
        return AddView(drawing, Shown(), view);
    }
    Sheet& Shown() { return drawing.sheets[0]; }
    View& Of(int id) { return *FindView(Shown(), id); }
    const ViewGeometry& Geometry(int id) { return *model->Geometry(Shown(), Of(id)); }
    double WidthOf(int id) { return Geometry(id).high.u - Geometry(id).low.u; }
    std::set<std::string> Drawn(int id) {
        std::set<std::string> out;
        for (const auto& edge : Geometry(id).edges) {
            out.insert(edge.body);
        }
        return out;
    }
    std::multiset<std::string> Texts() {
        std::multiset<std::string> out;
        for (const auto& label : Compose(drawing, 0, *model, info).labels) {
            out.insert(label.text);
        }
        return out;
    }

    Drawing drawing = NewDrawing();
    std::shared_ptr<Model> model;
    DocumentInfo info{"Table", "Steel", "2026-01-01"};
};

TEST_F(BodiesTest, AViewShowsOnlyWhatWasChosen) {
    const int all = AddTop({});
    const int foot = AddTop({"right"});
    EXPECT_NEAR(WidthOf(all), 100.0, 1.0e-6);
    EXPECT_NEAR(WidthOf(foot), 10.0, 1.0e-6);
    EXPECT_NEAR(Geometry(foot).low.u, 90.0, 1.0e-6) << "It stays where it is in the model";
    EXPECT_EQ(Drawn(foot), std::set<std::string>{"right"});
    EXPECT_GT(Drawn(all).size(), 2U);
}

TEST_F(BodiesTest, TheViewsMadeFromItFollow) {
    const int foot = AddTop({"right"});
    Placement right;
    right.direction = {1.0, 0.0};
    const int side = AddView(drawing, Shown(), ProjectedFrom(Of(foot), right));
    View cut;
    cut.kind = ViewKind::Section;
    cut.parent = foot;
    cut.direction = {0.0, -1.0};
    cut.cutFrom = {-10.0, 5.0};
    cut.cutTo = {110.0, 5.0};
    const int section = AddView(drawing, Shown(), cut);
    View detail;
    detail.kind = ViewKind::Detail;
    detail.parent = foot;
    detail.frame = Of(foot).frame;
    detail.detailCenter = {90.0, 0.0};
    detail.detailRadius = 5.0;
    const int corner = AddView(drawing, Shown(), detail);
    for (const int id : {side, section, corner}) {
        EXPECT_EQ(BodiesOf(Shown(), Of(id)), std::vector<std::string>{"right"});
        EXPECT_EQ(Geometry(id).error, "");
        EXPECT_EQ(Drawn(id), std::set<std::string>{"right"});
    }
    EXPECT_EQ(Geometry(section).cuts.size(), 1U);
    Of(foot).bodies = {"left", "right"};
    EXPECT_EQ(Geometry(section).cuts.size(), 2U);
}

TEST_F(BodiesTest, PartsDrawnApartAreLimitedToo) {
    EXPECT_NEAR(WidthOf(AddTop({"left", "right"}, 1)), 150.0, 1.0e-6);
    EXPECT_NEAR(WidthOf(AddTop({"left"}, 1)), 10.0, 1.0e-6);
    EXPECT_NEAR(WidthOf(AddTop({"right"}, 1)), 55.0, 1.0e-6) << "with the line from where it belongs";
}

TEST_F(BodiesTest, OtherPositionsOfPartsThatAreNotShownStayAway) {
    const auto dashed = [&](int id) {
        View& view = Of(id);
        view.overlays = {{Overlay::Kind::Arrangement, 1, "", 0.0}};
        return std::any_of(Geometry(id).curves.begin(), Geometry(id).curves.end(), [](const DrawnCurve& curve) { return curve.line == LineClass::Overlay; });
    };
    EXPECT_TRUE(dashed(AddTop({"right"})));
    EXPECT_FALSE(dashed(AddTop({"left"})));
}

TEST_F(BodiesTest, SaysWhenAllOfThemAreGone) {
    EXPECT_EQ(Geometry(AddTop({"deleted"})).error, "The bodies that this view shows are gone");
    EXPECT_EQ(Geometry(AddTop({"deleted", "left"})).error, "");
}

TEST_F(BodiesTest, AWeldIsThereWithAllThatItJoins) {
    EXPECT_NEAR(Geometry(AddTop({"left"})).high.v, 10.0, 1.0e-6) << "The bead beside it would reach to 12";
    const auto lines = [&](std::vector<std::string> bodies) { return Geometry(AddTop(std::move(bodies))).curves.size(); };
    EXPECT_GT(lines({"plate", "left"}), lines({"plate", "right"})) << "The bead is only at the left foot";
}

TEST_F(BodiesTest, SizesAndAnnotationsBelongToTheirBodies) {
    const auto sizes = [&](std::vector<std::string> bodies) {
        std::set<std::string> out;
        for (const auto& size : Geometry(AddTop(std::move(bodies))).sizes) {
            out.insert(size.id);
        }
        return out;
    };
    EXPECT_EQ(sizes({}), (std::set<std::string>{"plate/1", "right/1"}));
    EXPECT_EQ(sizes({"right"}), std::set<std::string>{"right/1"});
    EXPECT_EQ(sizes({"plate"}), std::set<std::string>{"plate/1"});
    EXPECT_TRUE(sizes({"left"}).empty());

    const auto notes = [&](std::vector<std::string> bodies) {
        std::set<int> out;
        for (const auto& note : model->Annotations(Shown(), Of(AddTop(std::move(bodies))))) {
            out.insert(note.id);
        }
        return out;
    };
    EXPECT_EQ(notes({}), (std::set<int>{1, 2, 3}));
    EXPECT_EQ(notes({"right"}), std::set<int>{2});
    EXPECT_EQ(notes({"plate"}), (std::set<int>{1, 3}));
    EXPECT_EQ(notes({"left"}), std::set<int>{3});
}

TEST_F(BodiesTest, ListsCountWhatTheViewShowsAndKeepTheNumbers) {
    const int foot = AddTop({"right"});
    auto known = InfoOf(info, Shown(), Of(foot));
    ASSERT_EQ(known.parts.size(), 1U);
    EXPECT_EQ(known.parts[0].name, "Foot");
    EXPECT_EQ(ItemOf(known.parts, 0), "2") << "as in the list of everything";
    EXPECT_EQ(QuantityOf(known.parts[0]), 1);
    EXPECT_EQ(known.parts[0].values["totalMass"], MassText(0.6));
    ASSERT_EQ(known.cuts.size(), 1U);
    EXPECT_EQ(known.cuts[0].quantity, 1);

    AddTable(drawing, Shown(), {0, TableKind::Parts, {250.0, 100.0}, foot, {}, {}});
    EXPECT_EQ(Texts().count("Foot"), 1U);
    EXPECT_EQ(Texts().count("Plate"), 0U);
    const auto before = Texts().count("2");
    EXPECT_EQ(AddBalloons(drawing, Shown(), Of(foot), Geometry(foot), info), 1);
    EXPECT_TRUE(Compose(drawing, 0, *model, info).lost.empty());
    EXPECT_EQ(Texts().count("2"), before + 1) << "The balloon has the number of the whole list";

    // A component of three bodies that is there twice
    info.parts = {{{"a1", "a2", "a3", "b1", "b2", "b3"}, "", "Bracket", "", 2}};
    KeepBodies(info, {"a1", "a2", "a3"});
    EXPECT_EQ(QuantityOf(info.parts[0]), 1);
}

TEST_F(BodiesTest, AListGoesWithTheLastViewOfTheseBodies) {
    const int foot = AddTop({"right"});
    const int second = AddTop({"right"});
    AddTop({});
    AddTable(drawing, Shown(), {0, TableKind::Parts, {250.0, 100.0}, foot, {}, {}});
    Remove(Shown(), foot);
    ASSERT_EQ(Shown().tables.size(), 1U);
    EXPECT_EQ(Shown().tables[0].view, second);
    Remove(Shown(), second);
    EXPECT_TRUE(Shown().tables.empty()) << "It must not become the list of everything";
}

TEST_F(BodiesTest, AreKeptInTheFile) {
    const auto plain = Serialize(drawing);
    EXPECT_NE(plain.find("\"version\":7"), std::string::npos) << "Older versions can go on reading it";
    AddTop({"left", "right"});
    const auto text = Serialize(drawing);
    EXPECT_NE(text.find("\"version\":8"), std::string::npos);
    const auto read = Parse(text);
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.sheets[0].views[0].bodies, (std::vector<std::string>{"left", "right"}));
    EXPECT_EQ(Serialize(read.value), text);
}

TEST_F(BodiesTest, AutomaticDrawsAndMeasuresOnlyThem) {
    View base;
    base.bodies = {"right"};
    const auto one = MakeFirstDrawing(drawing, 0, *model, info, base, {});
    ASSERT_TRUE(one) << one.error;
    EXPECT_GT(one.value.dimensions, 0);
    EXPECT_TRUE(Shown().tables.empty()) << "One body needs no list";
    for (const auto& view : Shown().views) {
        EXPECT_EQ(Drawn(view.id), std::set<std::string>{"right"});
    }

    AddSheet(drawing);
    base.bodies = {"left", "right"};
    const auto two = MakeFirstDrawing(drawing, 1, *model, info, base, {});
    ASSERT_TRUE(two) << two.error;
    ASSERT_EQ(drawing.sheets[1].tables.size(), 1U);
    EXPECT_NE(drawing.sheets[1].tables[0].view, 0);
    EXPECT_EQ(two.value.balloons, 1) << "Both feet are the same part";
    EXPECT_TRUE(Parse(Serialize(drawing))) << Parse(Serialize(drawing)).error;
}

TEST_F(BodiesTest, WhatStandsForAnUnfinishedViewHasItsSize) {
    const auto usual = Model::patience;
    Model::patience = std::chrono::milliseconds(0);
    model->WorkInBackground();
    model->Stop();
    EXPECT_EQ(model->Guesses(), 0);
    const auto waiting = model->Geometry(Shown(), Of(AddTop({"right"})));
    Model::patience = usual;
    EXPECT_TRUE(waiting->pending);
    EXPECT_EQ(model->Guesses(), 1);
    EXPECT_NEAR(waiting->high.u - waiting->low.u, 10.0, 0.01);
}

class BodiesOfSecondFileTest : public BodiesTest {
protected:
    BodiesOfSecondFileTest() : BodiesTest(1) {}
};

TEST_F(BodiesOfSecondFileTest, HaveThePrefixOfTheirFile) {
    const auto all = Model::Of({{1, {model, {}}}});
    SetSource(1, info);
    EXPECT_EQ(info.cuts[0].bodies.front(), "@1:left");
    View& view = Of(AddTop({"@1:right"}));
    view.source = AddSource(drawing, "/models/table.SPARK");
    view.source = 1;
    const auto geometry = all->Geometry(Shown(), view);
    EXPECT_NEAR(geometry->high.u - geometry->low.u, 10.0, 1.0e-6);
    EXPECT_EQ(all->Annotations(Shown(), view).size(), 1U);
}

} // namespace
