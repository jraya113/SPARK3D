// Drawings that show several files
#include "spark3d/drawing/arrange.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/template.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <thread>

namespace {

using namespace spark3d::drawing;
using spark3d::kernel::KernelAdapter;

/// A box called "body_1", as every document has one.
std::vector<ModelBody> Box(double dx, double dy, double dz) {
    ModelBody body{"body_1", KernelAdapter::MakeBox(dx, dy, dz).value, {}};
    for (std::size_t i = 0; i < KernelAdapter::EnumerateEdges(body.shape).size(); ++i) {
        body.edgeIds.push_back("edge_" + std::to_string(i));
    }
    return {body};
}

ModelSource From(int id, std::vector<ModelBody> bodies) {
    std::vector<Arrangement> none;
    std::vector<FlatSheet> flats{{"body_1", {}, {}, {}}};
    SetSource(id, bodies, none, flats);
    return {std::make_shared<Model>(std::move(bodies), std::vector<ModelAnnotation>{}, none, flats), {}};
}

class SourcesTest : public ::testing::Test {
protected:
    SourcesTest()
        : whole(Model::Of({{0, From(0, Box(60.0, 40.0, 20.0))}, {1, From(1, Box(30.0, 10.0, 5.0))}, {2, {nullptr, "lost.spark3d is gone"}}})) {
        plate = AddBase(AddSource(drawing, "/models/plate.spark3d"), {100.0, 200.0});
        bar = AddBase(AddSource(drawing, "/models/bar.spark3d"), {250.0, 200.0});
        for (int id = 0; id < 2; ++id) {
            DocumentInfo own;
            own.parts = {{{"body_1"}, id == 0 ? "P-1" : "B-1", id == 0 ? "Plate" : "Bar", "Steel"}};
            SetSource(id, own);
            info.sources[id] = {own.parts, 0.0};
        }
    }

    int AddBase(int source, spark3d::kernel::Vec2 at) {
        View view;
        view.frame = FrameOf(StandardView::Top);
        view.at = at;
        view.source = source;
        return AddView(drawing, Shown(), view);
    }
    Sheet& Shown() { return drawing.sheets[0]; }
    View& Of(int id) { return *FindView(Shown(), id); }
    double WidthOf(int id) {
        const auto geometry = model.Geometry(Shown(), Of(id));
        return geometry->high.u - geometry->low.u;
    }
    std::vector<std::string> Texts() {
        std::vector<std::string> out;
        for (const auto& label : Compose(drawing, 0, model, info).labels) {
            out.push_back(label.text);
        }
        return out;
    }
    bool Shows(const std::string& text) {
        const auto all = Texts();
        return std::find(all.begin(), all.end(), text) != all.end();
    }

    Drawing drawing = NewDrawing();
    std::shared_ptr<Model> whole;
    Model& model = *whole;
    DocumentInfo info{"Press", "Steel", "2026-01-01"};
    int plate = 0;
    int bar = 0;
};

TEST_F(SourcesTest, EachViewShowsItsOwnFile) {
    EXPECT_NEAR(WidthOf(plate), 60.0, 1.0e-6);
    EXPECT_NEAR(WidthOf(bar), 30.0, 1.0e-6);
    // A view from the side belongs to the file of the view that it comes from.
    Placement right;
    right.direction = {1.0, 0.0};
    const int side = AddView(drawing, Shown(), ProjectedFrom(Of(bar), right));
    EXPECT_EQ(SourceOf(Shown(), Of(side)), 1);
    EXPECT_NEAR(WidthOf(side), 5.0, 1.0e-6);
    EXPECT_EQ(model.Geometry(Shown(), Of(plate))->edges.front().body, "body_1");
    EXPECT_EQ(model.Geometry(Shown(), Of(bar))->edges.front().body, "@1:body_1");
    EXPECT_EQ(model.Flats(1).front().body, "@1:body_1");
    EXPECT_FALSE(model.Empty());

    const int lost = AddBase(2, {100.0, 50.0});
    EXPECT_EQ(model.Geometry(Shown(), Of(lost))->error, "lost.spark3d is gone");
    const int unknown = AddBase(7, {100.0, 50.0});
    EXPECT_FALSE(model.Geometry(Shown(), Of(unknown))->error.empty());
    EXPECT_EQ(model.Shading(Shown(), Of(unknown)), nullptr);
}

TEST_F(SourcesTest, PartsListsAndBalloonsCountEachFileAlone) {
    AddTable(drawing, Shown(), {0, TableKind::Parts, {200.0, 60.0}, bar, {}, {}});
    EXPECT_TRUE(Shows("Bar"));
    EXPECT_FALSE(Shows("Plate"));
    AddTable(drawing, Shown(), {0, TableKind::Parts, {200.0, 100.0}, 0, {}, {}});
    EXPECT_TRUE(Shows("Plate")) << "without a view it is the first file";
    EXPECT_TRUE(Parse(Serialize(drawing))) << Parse(Serialize(drawing)).error;

    for (const int id : {plate, bar}) {
        const View view = Of(id);
        EXPECT_EQ(AddBalloons(drawing, Shown(), view, *model.Geometry(Shown(), view), info), 1);
        NumberByBalloons(drawing, Shown(), view, *model.Geometry(Shown(), view), info);
    }
    EXPECT_EQ(drawing.partOrder.size(), 2U) << "the parts of the other file keep their numbers";
    const auto graphics = Compose(drawing, 0, model, info);
    EXPECT_TRUE(graphics.lost.empty());
    for (const auto& symbol : Shown().symbols) {
        const auto label = std::find_if(graphics.labels.begin(), graphics.labels.end(), [&](const Label& each) { return each.owner == symbol.id; });
        ASSERT_NE(label, graphics.labels.end());
        EXPECT_EQ(label->text, "1");
    }
}

TEST_F(SourcesTest, AListStaysWhileAViewShowsItsFile) {
    AddTable(drawing, Shown(), {0, TableKind::Parts, {200.0, 60.0}, bar, {}, {}});
    const int second = AddBase(1, {250.0, 80.0});
    Remove(Shown(), bar);
    ASSERT_EQ(Shown().tables.size(), 1U);
    EXPECT_EQ(Shown().tables[0].view, second);
    Remove(Shown(), second);
    EXPECT_TRUE(Shown().tables.empty());
}

TEST_F(SourcesTest, AViewShowsTheNameThatTheUserGaveIt) {
    Of(plate).name = "BASE PLATE";
    EXPECT_FALSE(Shows("BASE PLATE"));
    Of(plate).showLabel = true;
    EXPECT_TRUE(Shows("BASE PLATE"));
}

TEST_F(SourcesTest, TheListOfFilesIsKept) {
    EXPECT_EQ(AddSource(drawing, "/models/plate.spark3d"), 0);
    EXPECT_EQ(AddSource(drawing, "/models/lid.spark3d"), 2);
    const auto read = Parse(Serialize(drawing));
    ASSERT_TRUE(read) << read.error;
    ASSERT_EQ(read.value.sources.size(), 3U);
    EXPECT_EQ(read.value.sources[2].file, "/models/lid.spark3d");
    EXPECT_EQ(Serialize(read.value), Serialize(drawing));
    EXPECT_EQ(read.value.sheets[0].views[1].source, 1);

    DropUnusedSources(drawing);
    ASSERT_EQ(drawing.sources.size(), 2U);
    EXPECT_EQ(FindSource(drawing, 2), nullptr);
    std::erase_if(drawing.sources, [](const Source& each) { return each.id == 1; });
    EXPECT_EQ(AddSource(drawing, "/models/other.spark3d"), 2) << "a view still belongs to the number 1";

    AddTable(drawing, Shown(), {0, TableKind::Parts, {200.0, 60.0}, bar, {}, {}});
    const auto start = MakeTemplate(drawing, Shown());
    EXPECT_TRUE(start.sources.empty());
    EXPECT_EQ(start.sheets[0].tables[0].view, 0);
}

TEST_F(SourcesTest, ViewsAreWorkedOutInTheBackground) {
    Model::patience = std::chrono::milliseconds(0);
    model.WorkInBackground();
    model.Stop();
    EXPECT_TRUE(model.IsStopped());
    EXPECT_TRUE(model.Geometry(Shown(), Of(bar))->pending);
    model.Continue();
    EXPECT_FALSE(model.IsStopped());
    static_cast<void>(model.Geometry(Shown(), Of(bar)));
    static_cast<void>(model.Geometry(Shown(), Of(plate)));
    Model::patience = std::chrono::milliseconds(60000);
    while (model.Waiting() > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    EXPECT_NEAR(WidthOf(bar), 30.0, 1.0e-6);
    Model::patience = std::chrono::milliseconds(80);
}

} // namespace
