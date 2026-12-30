// Views that are kept on the computer, so that a drawing which did not change opens at once
#include "spark3d/drawing/arrange.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/drawing/view_geometry.hpp"
#include "spark3d/drawing/view_store.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::drawing;
using spark3d::kernel::KernelAdapter;

ModelBody Named(const std::string& id, spark3d::kernel::Shape shape) {
    ModelBody body{id, std::move(shape), {}};
    for (std::size_t i = 0; i < KernelAdapter::EnumerateEdges(body.shape).size(); ++i) {
        body.edgeIds.push_back("edge" + std::to_string(i));
    }
    return body;
}

std::vector<double> Numbers(const Vec2& v) {
    return {v.u, v.v};
}
std::vector<double> Numbers(const std::vector<Vec2>& points) {
    std::vector<double> out;
    for (const auto& p : points) {
        out.insert(out.end(), {p.u, p.v});
    }
    return out;
}
std::vector<double> Numbers(const CutFace& face) {
    std::vector<double> out;
    for (const auto& [from, to] : face.outline) {
        out.insert(out.end(), {from.u, from.v, to.u, to.v});
    }
    return out;
}

/// A plate with a hole and a pin beside it, with three views of each
class ViewStoreTest : public ::testing::Test {
protected:
    void SetUp() override {
        // A folder of its own, because the tests also run at the same time.
        folder_ = std::filesystem::path(::testing::TempDir()) /
                  (std::string("spark3d_view_store_") + ::testing::UnitTest::GetInstance()->current_test_info()->name());
        std::filesystem::remove_all(folder_);
        KeepViewsIn(folder_);
        for (const std::string body : {"plate", "pin"}) {
            for (const auto side : {StandardView::Front, StandardView::Top, StandardView::Right}) {
                View view;
                view.frame = FrameOf(side);
                view.hiddenLines = true;
                view.bodies = {body};
                views_.push_back(AddView(drawing_, drawing_.sheets[0], view));
            }
        }
    }
    void TearDown() override {
        KeepViewsIn({});
        std::filesystem::remove_all(folder_);
    }

    /// As when the drawing is opened: the model is built anew.
    static Model Opened(double pinHeight = 30.0) {
        const auto plate = KernelAdapter::MakeBox(100.0, 60.0, 5.0, {0.0, 0.0, 0.0}).value;
        const auto drill = KernelAdapter::MakeCylinder(8.0, 20.0, {{30.0, 30.0, -5.0}}).value;
        std::vector<ModelBody> bodies{Named("plate", KernelAdapter::Boolean(plate, drill, spark3d::kernel::BooleanOp::Cut).value),
                                      Named("pin", KernelAdapter::MakeCylinder(8.0, pinHeight, {{150.0, 30.0, 0.0}}).value)};
        return Model(std::move(bodies));
    }
    std::vector<ViewGeometry> ViewsOf(const Model& model) {
        std::vector<ViewGeometry> out;
        for (const int id : views_) {
            out.push_back(*model.Geometry(drawing_.sheets[0], *FindView(drawing_.sheets[0], id)));
            EXPECT_EQ(out.back().error, "");
        }
        return out;
    }

    std::filesystem::path folder_;
    Drawing drawing_ = NewDrawing();
    std::vector<int> views_;
};

TEST_F(ViewStoreTest, AnUnchangedDrawingWorksOutNothing) {
    const auto first = ViewsOf(Opened());
    const auto before = CountViews();
    const auto again = ViewsOf(Opened());
    EXPECT_EQ(CountViews().computed, before.computed);
    EXPECT_EQ(CountViews().read, before.read + 6);

    ASSERT_EQ(again.size(), first.size());
    for (std::size_t i = 0; i < first.size(); ++i) {
        EXPECT_FALSE(first[i].curves.empty());
        ASSERT_EQ(again[i].curves.size(), first[i].curves.size());
        for (std::size_t c = 0; c < first[i].curves.size(); ++c) {
            EXPECT_EQ(again[i].curves[c].line, first[i].curves[c].line);
            EXPECT_EQ(Numbers(again[i].curves[c].curve.points), Numbers(first[i].curves[c].curve.points));
        }
        ASSERT_EQ(again[i].edges.size(), first[i].edges.size());
        for (std::size_t e = 0; e < first[i].edges.size(); ++e) {
            EXPECT_EQ(again[i].edges[e].edge, first[i].edges[e].edge);
            EXPECT_EQ(Numbers(again[i].edges[e].start), Numbers(first[i].edges[e].start));
            EXPECT_EQ(again[i].edges[e].visible, first[i].edges[e].visible);
        }
        EXPECT_EQ(again[i].marks.size(), first[i].marks.size());
        EXPECT_EQ(again[i].centerLines.size(), first[i].centerLines.size());
        EXPECT_EQ(again[i].holes.size(), first[i].holes.size());
        EXPECT_EQ(Numbers(again[i].low), Numbers(first[i].low));
        EXPECT_EQ(Numbers(again[i].high), Numbers(first[i].high));
    }
}

TEST_F(ViewStoreTest, OnlyTheViewsOfAChangedBodyAreWorkedOut) {
    ViewsOf(Opened());
    const auto before = CountViews();
    const auto after = ViewsOf(Opened(45.0));
    EXPECT_EQ(CountViews().computed, before.computed + 3);
    EXPECT_EQ(CountViews().read, before.read + 3);
    EXPECT_NEAR(after[3].high.v - after[3].low.v, 45.0, 1.0e-6);
}

TEST_F(ViewStoreTest, ASectionIsKeptToo) {
    View cut;
    cut.kind = ViewKind::Section;
    cut.parent = views_[1];
    cut.direction = {0.0, -1.0};
    cut.cutFrom = {-10.0, 30.0};
    cut.cutTo = {110.0, 30.0};
    views_ = {AddView(drawing_, drawing_.sheets[0], cut)};
    const auto first = ViewsOf(Opened());
    const auto before = CountViews();
    const auto again = ViewsOf(Opened());
    EXPECT_EQ(CountViews().computed, before.computed);
    ASSERT_FALSE(first[0].cuts.empty());
    ASSERT_EQ(again[0].cuts.size(), first[0].cuts.size());
    EXPECT_EQ(Numbers(again[0].cuts[0]), Numbers(first[0].cuts[0]));
}

TEST_F(ViewStoreTest, ADamagedFileIsWorkedOutAgain) {
    const auto first = ViewsOf(Opened());
    for (const auto& file : std::filesystem::directory_iterator(folder_)) {
        std::filesystem::resize_file(file.path(), std::filesystem::file_size(file.path()) / 2);
    }
    const auto before = CountViews();
    const auto again = ViewsOf(Opened());
    EXPECT_EQ(CountViews().computed, before.computed + 6);
    EXPECT_EQ(again[0].curves.size(), first[0].curves.size());
    ViewsOf(Opened());
    EXPECT_EQ(CountViews().computed, before.computed + 6) << "The files are whole again";
}

TEST_F(ViewStoreTest, TheFolderStaysSmall) {
    ViewsOf(Opened());
    KeepViewsIn(folder_, 1);
    EXPECT_TRUE(std::filesystem::is_empty(folder_));
}

TEST_F(ViewStoreTest, NothingIsKeptWithoutAFolder) {
    KeepViewsIn({});
    ViewsOf(Opened());
    const auto before = CountViews();
    ViewsOf(Opened());
    EXPECT_EQ(CountViews().computed, before.computed + 6);
    EXPECT_TRUE(std::filesystem::is_empty(folder_));
}

} // namespace
