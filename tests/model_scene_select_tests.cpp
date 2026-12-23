#include "screen_select.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <gtest/gtest.h>

#include <BRep_Builder.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <vtkActor.h>
#include <vtkActorCollection.h>
#include <vtkGenericOpenGLRenderWindow.h>
#include <vtkMapper.h>
#include <vtkNew.h>
#include <vtkPolyData.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <cmath>
#include <set>
#include <string>
#include <vector>

using namespace spark3d;
using viewport::CaptureBodies;
using viewport::ModelScene;
using viewport::SelectionFilter;
using viewport::SelectionInfo;
using viewport::SelectionKind;
using viewport::StandardView;

namespace {

/// A box from 0 to 100, 60 and 40 in a window that never draws, so these tests need no graphics driver.
class SceneSelectTest : public ::testing::Test {
protected:
    SceneSelectTest() {
        window_->SetSize(800, 600);
        window_->AddRenderer(renderer_);
        AddBox("body_1", 0.0, 100.0);
    }

    void AddBox(const std::string& id, double x, double dx) {
        document::FeatureNode box;
        box.id = "feature_" + id;
        box.type = document::FeatureType::Box;
        box.outputBodyId = id;
        box.origin = {x, 0.0, 0.0};
        box.parameters = {{"dx", dx}, {"dy", 60.0}, {"dz", 40.0}};
        const auto res = session_.AddFeature(box);
        ASSERT_TRUE(res.ok) << res.error;
    }

    /// Shows the document from above, in perspective or without.
    void LookFromAbove(bool parallel) {
        scene_.Sync(CaptureBodies(session_));
        scene_.SetStandardView(StandardView::Top);
        auto camera = scene_.Camera();
        camera.parallelProjection = parallel;
        scene_.SetCamera(camera);
    }

    /// Where a point of the model is on the screen.
    std::array<double, 2> At(double x, double y, double z) {
        renderer_->SetWorldPoint(x, y, z, 1.0);
        renderer_->WorldToDisplay();
        const double* at = renderer_->GetDisplayPoint();
        return {at[0], at[1]};
    }

    /// What a window between two points of the model selects.
    std::vector<SelectionInfo> Window(const kernel::Vec3& from, const kernel::Vec3& to, bool touching, SelectionFilter filter) {
        const auto a = At(from.x, from.y, from.z);
        const auto b = At(to.x, to.y, to.z);
        return scene_.ItemsInWindow(a[0], a[1], b[0], b[1], touching, filter);
    }

    /// The face of the first box whose normal this is.
    std::string FaceId(const kernel::Vec3& normal, const std::string& bodyId = "body_1") const {
        for (const auto& face : session_.ListFaces(bodyId)) {
            const auto& n = face.info.normal;
            if (n.x * normal.x + n.y * normal.y + n.z * normal.z > 0.9) {
                return face.id;
            }
        }
        return {};
    }

    static std::set<std::string> Ids(const std::vector<SelectionInfo>& items) {
        std::set<std::string> ids;
        for (const auto& item : items) {
            ids.insert(item.subId.empty() ? item.bodyId : item.subId);
        }
        return ids;
    }

    static int Count(const std::vector<SelectionInfo>& items, SelectionKind kind) {
        return static_cast<int>(std::count_if(items.begin(), items.end(), [kind](const auto& item) { return item.kind == kind; }));
    }

    /// The corner points and the lines that the outlines of the selection and of the pointer draw.
    std::array<vtkIdType, 2> OutlinedCornersAndLines() {
        std::array<vtkIdType, 2> count{};
        auto* actors = renderer_->GetActors();
        actors->InitTraversal();
        while (auto* actor = actors->GetNextActor()) {
            auto* data = actor->GetMapper() ? vtkPolyData::SafeDownCast(actor->GetMapper()->GetInput()) : nullptr;
            if (actor->GetVisibility() && data && actor->GetProperty()->GetPointSize() > 5.0F) {
                count[0] += data->GetNumberOfVerts();
                count[1] += data->GetNumberOfLines();
            }
        }
        return count;
    }

    vtkNew<vtkGenericOpenGLRenderWindow> window_;
    vtkNew<vtkRenderer> renderer_;
    document::DocumentSession session_;
    ModelScene scene_{renderer_};
};

TEST(ScreenSelect, AWindowTouchesWhatItCrossesOrLiesIn) {
    using viewport::select::ScreenPoint;
    const viewport::select::Window window{10.0, 10.0, 20.0, 20.0};
    const std::array<ScreenPoint, 3> around{{{0.0, 0.0}, {100.0, 0.0}, {0.0, 100.0}}};
    EXPECT_TRUE(viewport::select::Touches(around.data(), 3, window)) << "the window is in the middle of the triangle";
    // The box around this triangle reaches into the window, and the triangle does not.
    const std::array<ScreenPoint, 3> beside{{{0.0, 14.0}, {14.0, 0.0}, {0.0, 0.0}}};
    EXPECT_FALSE(viewport::select::Touches(beside.data(), 3, window));
    const std::array<ScreenPoint, 2> across{{{0.0, 15.0}, {30.0, 15.0}}};
    EXPECT_TRUE(viewport::select::Touches(across.data(), 2, window));
    const std::array<ScreenPoint, 2> past{{{0.0, 25.0}, {25.0, 0.0}}};
    EXPECT_TRUE(viewport::select::Touches(past.data(), 2, window));
    const std::array<ScreenPoint, 2> missing{{{0.0, 15.0}, {15.0, 0.0}}};
    EXPECT_FALSE(viewport::select::Touches(missing.data(), 2, window));
    const ScreenPoint inside{12.0, 18.0};
    EXPECT_TRUE(viewport::select::Touches(&inside, 1, window));
}

TEST(ScreenSelect, TheSmallerTargetComesFirstAtTheSameDepth) {
    std::vector<viewport::select::Found> found;
    found.push_back({viewport::AreaItem("far face", 0), 200.0, 3});
    found.push_back({viewport::AreaItem("face", 0), 100.0, 3});
    found.push_back({viewport::AreaItem("edge", 0), 100.1, 1});
    found.push_back({viewport::AreaItem("far corner", 0), 200.2, 0});
    found.push_back({viewport::AreaItem("corner", 0), 100.15, 0});
    viewport::select::SortByDepth(found);
    std::vector<std::string> order;
    for (const auto& one : found) {
        order.push_back(one.item.bodyId);
    }
    EXPECT_EQ(order, (std::vector<std::string>{"corner", "edge", "face", "far corner", "far face"}));
}

TEST_F(SceneSelectTest, AWindowToTheRightTakesWhatIsInsideAndToTheLeftWhatItTouches) {
    for (const bool parallel : {true, false}) {
        SCOPED_TRACE(parallel ? "parallel" : "perspective");
        LookFromAbove(parallel);
        // Around everything. The sides are seen from their edge, and are inside as well.
        for (const bool touching : {false, true}) {
            EXPECT_EQ(Window({-5, -5, 40}, {105, 65, 40}, touching, SelectionFilter::Faces).size(), 6u);
            EXPECT_EQ(Window({-5, -5, 40}, {105, 65, 40}, touching, SelectionFilter::Edges).size(), 12u);
            EXPECT_EQ(Window({-5, -5, 40}, {105, 65, 40}, touching, SelectionFilter::Vertices).size(), 8u);
            EXPECT_EQ(Ids(Window({-5, -5, 40}, {105, 65, 40}, touching, SelectionFilter::Bodies)), std::set<std::string>{"body_1"});
        }
        // Around the left half
        const kernel::Vec3 from{-5, -5, 40};
        const kernel::Vec3 to{50, 65, 40};
        EXPECT_EQ(Ids(Window(from, to, false, SelectionFilter::Faces)), std::set<std::string>{FaceId({-1, 0, 0})});
        EXPECT_EQ(Ids(Window(from, to, true, SelectionFilter::Faces)),
                  (std::set<std::string>{FaceId({-1, 0, 0}), FaceId({0, 0, 1}), FaceId({0, 0, -1}), FaceId({0, 1, 0}), FaceId({0, -1, 0})}));
        EXPECT_EQ(Window(from, to, false, SelectionFilter::Edges).size(), 4u);
        EXPECT_EQ(Window(from, to, true, SelectionFilter::Edges).size(), 8u);
        EXPECT_EQ(Window(from, to, false, SelectionFilter::Vertices).size(), 4u);
        EXPECT_EQ(Window(from, to, true, SelectionFilter::Vertices).size(), 4u);
        EXPECT_TRUE(Window(from, to, false, SelectionFilter::Bodies).empty());
        EXPECT_EQ(Window(from, to, true, SelectionFilter::Bodies).size(), 1u);
        const auto mixed = Window(from, to, true, SelectionFilter::FacesAndEdges);
        EXPECT_EQ(Count(mixed, SelectionKind::Face), 5);
        EXPECT_EQ(Count(mixed, SelectionKind::Edge), 8);
        EXPECT_EQ(mixed.size(), 13u);
        EXPECT_EQ(Window(from, to, true, SelectionFilter::Everything), mixed) << "no corners";
        // From the right to the left gives the same.
        EXPECT_EQ(Window(to, from, true, SelectionFilter::FacesAndEdges), mixed);
    }
}

TEST_F(SceneSelectTest, AWindowInTheMiddleOfAFaceTouchesIt) {
    for (const bool parallel : {true, false}) {
        SCOPED_TRACE(parallel ? "parallel" : "perspective");
        LookFromAbove(parallel);
        const kernel::Vec3 from{45, 25, 40};
        const kernel::Vec3 to{55, 35, 40};
        EXPECT_TRUE(Window(from, to, false, SelectionFilter::FacesAndEdges).empty());
        // Through the model: the bottom is behind the top.
        EXPECT_EQ(Ids(Window(from, to, true, SelectionFilter::FacesAndEdges)), (std::set<std::string>{FaceId({0, 0, 1}), FaceId({0, 0, -1})}));
        EXPECT_EQ(Window(from, to, true, SelectionFilter::Bodies).size(), 1u);
        EXPECT_TRUE(Window(from, to, true, SelectionFilter::Edges).empty());
        EXPECT_TRUE(Window(from, to, true, SelectionFilter::Vertices).empty());
    }
}

TEST_F(SceneSelectTest, WhatIsBehindTheEyeIsInNoWindow) {
    scene_.Sync(CaptureBodies(session_));
    viewport::CameraState inside; // In the middle of the box, looking down
    inside.position = {50.0, 30.0, 20.0};
    inside.focalPoint = {50.0, 30.0, 0.0};
    inside.viewUp = {0.0, 1.0, 0.0};
    scene_.SetCamera(inside);
    const auto all = scene_.ItemsInWindow(-1.0e9, -1.0e9, 1.0e9, 1.0e9, true, SelectionFilter::Faces);
    // The bottom, and the lower parts of the four sides
    EXPECT_EQ(all.size(), 5u);
    EXPECT_FALSE(Ids(all).contains(FaceId({0, 0, 1})));
    EXPECT_EQ(Ids(scene_.ItemsInWindow(-1.0e9, -1.0e9, 1.0e9, 1.0e9, false, SelectionFilter::Faces)), Ids(all));
    // The bottom is larger than the view.
    EXPECT_EQ(Ids(scene_.ItemsInWindow(0.0, 0.0, 800.0, 600.0, true, SelectionFilter::Faces)), std::set<std::string>{FaceId({0, 0, -1})});
    EXPECT_TRUE(scene_.ItemsInWindow(0.0, 0.0, 800.0, 600.0, false, SelectionFilter::Faces).empty());
    EXPECT_EQ(scene_.ItemsInWindow(-1.0e9, -1.0e9, 1.0e9, 1.0e9, true, SelectionFilter::Vertices).size(), 4u);
}

TEST_F(SceneSelectTest, AWindowLeavesOutHiddenBodiesAndFindsMovedOnesWhereTheyAreDrawn) {
    AddBox("body_2", 200.0, 50.0);
    LookFromAbove(true);
    const kernel::Vec3 from{-5, -5, 40};
    const kernel::Vec3 to{255, 65, 40};
    EXPECT_EQ(Ids(Window(from, to, false, SelectionFilter::Bodies)), (std::set<std::string>{"body_1", "body_2"}));
    EXPECT_EQ(Window(from, to, false, SelectionFilter::Faces).size(), 12u);
    scene_.SetHiddenBodies({"body_2"});
    EXPECT_EQ(Ids(Window(from, to, false, SelectionFilter::Bodies)), std::set<std::string>{"body_1"});
    EXPECT_EQ(Window(from, to, true, SelectionFilter::Faces).size(), 6u);
    EXPECT_EQ(Window(from, to, true, SelectionFilter::Vertices).size(), 8u);
    scene_.SetHiddenBodies({});

    // The second box goes 300 mm to the right.
    scene_.SetBodyShifts({{"body_2", {{300.0, 0.0, 0.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}}}});
    EXPECT_EQ(Ids(Window(from, to, true, SelectionFilter::Bodies)), std::set<std::string>{"body_1"});
    EXPECT_EQ(Ids(Window({495, -5, 40}, {555, 65, 40}, false, SelectionFilter::Bodies)), std::set<std::string>{"body_2"});
    EXPECT_EQ(Window({495, -5, 40}, {555, 65, 40}, false, SelectionFilter::Edges).size(), 12u);
    const auto corners = Window({495, -5, 40}, {555, 65, 40}, false, SelectionFilter::Vertices);
    ASSERT_EQ(corners.size(), 8u);
    for (const auto& corner : corners) {
        const auto at = scene_.VertexPoint(corner);
        ASSERT_TRUE(at);
        EXPECT_GE(at->x, 500.0 - 1.0e-6) << "where it is drawn";
    }
}

TEST_F(SceneSelectTest, WhatTheSectionPlaneCutsAwayIsInNoWindow) {
    LookFromAbove(true);
    // Everything in front of y = 30 goes.
    scene_.SetSection(kernel::Plane3{{0.0, 30.0, 0.0}, {0.0, -1.0, 0.0}, {1.0, 0.0, 0.0}});
    EXPECT_TRUE(Window({-5, -5, 40}, {105, 25, 40}, true, SelectionFilter::FacesAndEdges).empty());
    EXPECT_TRUE(Window({-5, -5, 40}, {105, 25, 40}, true, SelectionFilter::Bodies).empty());
    // What is left of the top, the bottom and two sides is inside this window, and the back.
    const auto rest = Window({-5, 25, 40}, {105, 65, 40}, false, SelectionFilter::Faces);
    EXPECT_EQ(rest.size(), 5u);
    EXPECT_FALSE(Ids(rest).contains(FaceId({0, -1, 0})));
    EXPECT_EQ(Window({-5, 25, 40}, {105, 65, 40}, false, SelectionFilter::Bodies).size(), 1u);
    EXPECT_EQ(Window({-5, -5, 40}, {105, 65, 40}, true, SelectionFilter::Vertices).size(), 4u);
    EXPECT_EQ(Window({-5, -5, 40}, {105, 65, 40}, true, SelectionFilter::Edges).size(), 8u);
    scene_.SetSection(std::nullopt);
    EXPECT_EQ(Window({-5, -5, 40}, {105, 25, 40}, true, SelectionFilter::Faces).size(), 5u);
}

TEST_F(SceneSelectTest, EverythingUnderAPointComesNearestFirst) {
    AddBox("body_2", 200.0, 50.0);
    scene_.Sync(CaptureBodies(session_));
    scene_.SetStandardView(StandardView::Right); // Along X: the second box is in front of the first.
    const auto at = At(250.0, 30.0, 20.0);
    const auto faces = scene_.ItemsUnder(at[0], at[1], SelectionFilter::Faces);
    ASSERT_EQ(faces.size(), 4u);
    EXPECT_EQ(faces[0].subId, FaceId({1, 0, 0}, "body_2"));
    EXPECT_EQ(faces[1].subId, FaceId({-1, 0, 0}, "body_2"));
    EXPECT_EQ(faces[2].subId, FaceId({1, 0, 0}, "body_1"));
    EXPECT_EQ(faces[3].subId, FaceId({-1, 0, 0}, "body_1"));
    EXPECT_EQ(faces[0], scene_.Pick(at[0], at[1], SelectionFilter::Faces)) << "a click takes the first";
    const auto bodies = scene_.ItemsUnder(at[0], at[1], SelectionFilter::Bodies);
    ASSERT_EQ(bodies.size(), 2u);
    EXPECT_EQ(bodies[0].kind, SelectionKind::Body);
    EXPECT_EQ(bodies[0].bodyId, "body_2");
    EXPECT_EQ(bodies[1].bodyId, "body_1");
    EXPECT_TRUE(scene_.ItemsUnder(at[0], at[1], SelectionFilter::Edges).empty());
    EXPECT_TRUE(scene_.ItemsUnder(2.0, 2.0, SelectionFilter::Everything).empty());

    scene_.SetHiddenBodies({"body_2"});
    EXPECT_EQ(scene_.ItemsUnder(at[0], at[1], SelectionFilter::Faces).size(), 2u);
    scene_.SetHiddenBodies({});
    // Half of the first box goes, and with it the face that was its nearest.
    scene_.SetSection(kernel::Plane3{{50.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}});
    const auto cut = scene_.ItemsUnder(at[0], at[1], SelectionFilter::Faces);
    ASSERT_EQ(cut.size(), 1u);
    EXPECT_EQ(cut[0].subId, FaceId({-1, 0, 0}, "body_1"));
    scene_.SetSection(std::nullopt);
    // The second box is drawn above the line of sight.
    scene_.SetBodyShifts({{"body_2", {{0.0, 0.0, 500.0}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}}}});
    EXPECT_EQ(scene_.ItemsUnder(at[0], at[1], SelectionFilter::Bodies).size(), 1u);
    const auto above = At(250.0, 30.0, 520.0);
    const auto moved = scene_.ItemsUnder(above[0], above[1], SelectionFilter::Bodies);
    ASSERT_EQ(moved.size(), 1u);
    EXPECT_EQ(moved[0].bodyId, "body_2");
}

TEST_F(SceneSelectTest, TwoSectionPlanesLeaveOutWhatTheyCutAway) {
    LookFromAbove(false);
    const kernel::Vec3 low{-5, -5, 40};
    const kernel::Vec3 high{105, 65, 40};
    viewport::SectionView section;
    section.first = {{50.0, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}};
    section.second = kernel::Plane3{{0.0, 30.0, 0.0}, {0.0, 1.0, 0.0}, {1.0, 0.0, 0.0}};

    section.kind = viewport::SectionView::Kind::Quarter; // Only X below 50 and Y below 30 stay.
    scene_.SetSectionView(section);
    EXPECT_EQ(Window(low, high, false, SelectionFilter::Vertices).size(), 2u);
    EXPECT_EQ(Window({-5, -5, 40}, {55, 35, 40}, false, SelectionFilter::Bodies).size(), 1u);
    EXPECT_TRUE(Window({60, 5, 40}, {90, 20, 40}, true, SelectionFilter::Faces).empty());
    auto at = At(75.0, 15.0, 40.0);
    EXPECT_TRUE(scene_.ItemsUnder(at[0], at[1], SelectionFilter::Faces).empty());

    section.kind = viewport::SectionView::Kind::ThreeQuarter; // Only X above 50 with Y above 30 goes.
    scene_.SetSectionView(section);
    EXPECT_EQ(Window(low, high, false, SelectionFilter::Vertices).size(), 6u);
    EXPECT_TRUE(Window({-5, -5, 40}, {55, 35, 40}, false, SelectionFilter::Bodies).empty());
    EXPECT_EQ(Ids(Window({60, 5, 40}, {90, 20, 40}, true, SelectionFilter::Faces)).count(FaceId({0, 0, 1})), 1u);
    EXPECT_TRUE(Window({65, 45, 40}, {90, 55, 40}, true, SelectionFilter::Faces).empty());
    EXPECT_FALSE(scene_.ItemsUnder(at[0], at[1], SelectionFilter::Faces).empty());
    at = At(100.0, 60.0, 40.0);
    EXPECT_EQ(scene_.Pick(at[0] - 1.0, at[1] - 1.0, SelectionFilter::Vertices).kind, SelectionKind::None);
}

TEST_F(SceneSelectTest, SketchesThatAreNotShownAreNotSelected) {
    LookFromAbove(true);
    scene_.SetSketches({{"sketch_over", {{{10, 10, 60}, {90, 10, 60}}}}});
    const auto at = At(50.0, 10.0, 60.0);
    scene_.SetSelection(viewport::SketchItem("sketch_over"));
    viewport::ObjectVisibility kinds;
    kinds.sketches = false;
    EXPECT_TRUE(scene_.SetObjectVisibility(kinds));
    EXPECT_EQ(scene_.Selection().kind, SelectionKind::None);
    EXPECT_EQ(scene_.Pick(at[0], at[1], SelectionFilter::Sketches).kind, SelectionKind::None);
    EXPECT_FALSE(scene_.SetObjectVisibility({}));
    EXPECT_EQ(scene_.Pick(at[0], at[1], SelectionFilter::Sketches), viewport::SketchItem("sketch_over"));
}

TEST_F(SceneSelectTest, UnderAPointTheSmallerTargetComesFirst) {
    LookFromAbove(true);
    // Just inside the front edge of the top
    const auto edge = At(50.0, 0.0, 40.0);
    const auto onEdge = scene_.ItemsUnder(edge[0], edge[1] + 1.0, SelectionFilter::FacesAndEdges);
    ASSERT_EQ(onEdge.size(), 4u);
    EXPECT_EQ(onEdge[0].kind, SelectionKind::Edge);
    EXPECT_EQ(onEdge[1].subId, FaceId({0, 0, 1}));
    EXPECT_EQ(onEdge[2].kind, SelectionKind::Edge);
    EXPECT_EQ(onEdge[3].subId, FaceId({0, 0, -1}));

    // Just inside a corner of the top: the corner, its three edges, the top, and then the same below.
    const auto corner = At(0.0, 0.0, 40.0);
    const auto onCorner = scene_.ItemsUnder(corner[0] + 1.0, corner[1] + 1.0, SelectionFilter::Everything);
    std::vector<SelectionKind> kinds;
    for (const auto& item : onCorner) {
        kinds.push_back(item.kind);
    }
    const auto v = SelectionKind::Vertex;
    const auto e = SelectionKind::Edge;
    const auto f = SelectionKind::Face;
    EXPECT_EQ(kinds, (std::vector<SelectionKind>{v, e, e, e, f, v, e, e, f}));
    ASSERT_FALSE(onCorner.empty());
    EXPECT_NEAR(scene_.VertexPoint(onCorner.front())->z, 40.0, 1.0e-9);
    EXPECT_EQ(onCorner.back().subId, FaceId({0, 0, -1}));
    for (std::size_t i = 0; i < onCorner.size(); ++i) {
        EXPECT_EQ(std::count(onCorner.begin(), onCorner.end(), onCorner[i]), 1) << "every item once";
    }
    EXPECT_EQ(scene_.ItemsUnder(corner[0] + 1.0, corner[1] + 1.0, SelectionFilter::Vertices).size(), 2u);
    EXPECT_EQ(Count(scene_.ItemsUnder(corner[0] + 1.0, corner[1] + 1.0, SelectionFilter::FacesAndEdges), v), 0);
}

TEST_F(SceneSelectTest, ACornerIsPickedUnlessTheBodyHidesIt) {
    scene_.Sync(CaptureBodies(session_));
    scene_.SetStandardView(StandardView::Isometric);
    const auto front = At(100.0, 0.0, 40.0);
    const SelectionInfo corner = scene_.Pick(front[0] + 2.0, front[1] - 1.0, SelectionFilter::Vertices);
    ASSERT_EQ(corner.kind, SelectionKind::Vertex);
    EXPECT_EQ(corner.bodyId, "body_1");
    EXPECT_EQ(corner.subId, "vertex/" + std::to_string(corner.occtIndex));
    EXPECT_EQ(corner.label, corner.subId);
    EXPECT_EQ(corner, viewport::VertexItem("body_1", corner.occtIndex));
    const auto point = scene_.VertexPoint(corner);
    ASSERT_TRUE(point);
    EXPECT_NEAR(point->x, 100.0, 1.0e-9);
    EXPECT_NEAR(point->y, 0.0, 1.0e-9);
    EXPECT_NEAR(point->z, 40.0, 1.0e-9);
    EXPECT_FALSE(scene_.VertexPoint(viewport::VertexItem("body_1", 99)));
    EXPECT_FALSE(scene_.VertexPoint(viewport::VertexItem("nothing", 0)));
    EXPECT_FALSE(scene_.VertexPoint(scene_.Pick(400.0, 300.0, SelectionFilter::Faces)));

    // The smallest target wins with Everything, and the filters from before never give a corner.
    EXPECT_EQ(scene_.Pick(front[0], front[1], SelectionFilter::Everything), corner);
    EXPECT_EQ(scene_.Pick(front[0], front[1], SelectionFilter::FacesAndEdges).kind, SelectionKind::Edge);
    const auto edge = At(100.0, 0.0, 20.0);
    EXPECT_EQ(scene_.Pick(edge[0], edge[1], SelectionFilter::Everything).kind, SelectionKind::Edge);
    EXPECT_EQ(scene_.Pick(edge[0], edge[1], SelectionFilter::Vertices).kind, SelectionKind::None);
    const auto face = At(50.0, 30.0, 40.0);
    EXPECT_EQ(scene_.Pick(face[0], face[1], SelectionFilter::Everything).kind, SelectionKind::Face);
    EXPECT_EQ(scene_.Pick(face[0], face[1], SelectionFilter::Everything), scene_.Pick(face[0], face[1], SelectionFilter::FacesAndEdges));

    // The corner that is farthest from the eye is behind the box.
    const auto back = At(0.0, 60.0, 0.0);
    EXPECT_EQ(scene_.Pick(back[0], back[1], SelectionFilter::Vertices).kind, SelectionKind::None);
    EXPECT_EQ(scene_.Pick(back[0], back[1], SelectionFilter::Everything).kind, SelectionKind::Face);
    scene_.SetDisplayMode(viewport::DisplayMode::Wireframe);
    EXPECT_EQ(scene_.Pick(back[0], back[1], SelectionFilter::Vertices).kind, SelectionKind::Vertex);
    scene_.SetDisplayMode(viewport::DisplayMode::ShadedWithEdges);

    scene_.SetHiddenBodies({"body_1"});
    EXPECT_EQ(scene_.Pick(front[0], front[1], SelectionFilter::Vertices).kind, SelectionKind::None);
}

TEST_F(SceneSelectTest, ASelectedCornerIsOutlinedAndStaysUntilItsBodyChanges) {
    AddBox("body_2", 200.0, 50.0);
    scene_.Sync(CaptureBodies(session_));
    const SelectionInfo corner = viewport::VertexItem("body_1", 3);
    EXPECT_EQ(OutlinedCornersAndLines()[0], 0);
    EXPECT_TRUE(scene_.SetHover(corner));
    EXPECT_EQ(OutlinedCornersAndLines()[0], 1);
    scene_.SetSelection(corner);
    scene_.SetHover({});
    EXPECT_EQ(OutlinedCornersAndLines()[0], 1);
    // A corner of each of the two bodies
    scene_.SetSelectedItems({corner, viewport::VertexItem("body_2", 0)});
    EXPECT_EQ(OutlinedCornersAndLines()[0], 2);

    // The other body changes.
    std::string top;
    for (const auto& face : session_.ListFaces("body_2")) {
        if (face.info.normal.z > 0.9) {
            top = face.id;
        }
    }
    ASSERT_TRUE(session_.PushPullFace("body_2", top, 10.0).ok);
    auto res = scene_.Sync(CaptureBodies(session_));
    EXPECT_TRUE(res.selectionChanged);
    EXPECT_EQ(scene_.SelectedItems(), std::vector<SelectionInfo>{corner});
    // And then its own.
    ASSERT_TRUE(session_.PushPullFace("body_1", FaceId({0, 0, 1}), 10.0).ok);
    res = scene_.Sync(CaptureBodies(session_));
    EXPECT_TRUE(res.selectionChanged);
    EXPECT_TRUE(scene_.SelectedItems().empty());
    EXPECT_EQ(OutlinedCornersAndLines()[0], 0);
}

TEST_F(SceneSelectTest, ASketchIsPickedByItsLinesUnlessABodyHidesThem) {
    LookFromAbove(true);
    const std::vector<viewport::SketchGeometry> drawn{{"sketch_over", {{{10, 10, 60}, {90, 10, 60}}, {{90, 10, 60}, {90, 50, 60}}}},
                                                      {"sketch_under", {{{10, 30, -20}, {90, 30, -20}}}},
                                                      {"sketch_beside", {{{110, 10, 0}, {150, 10, 0}}}}};
    EXPECT_FALSE(scene_.SetSketches(drawn));
    const auto over = At(50.0, 10.0, 60.0);
    const SelectionInfo sketch = scene_.Pick(over[0], over[1], SelectionFilter::Sketches);
    EXPECT_EQ(sketch, viewport::SketchItem("sketch_over"));
    EXPECT_EQ(sketch.kind, SelectionKind::Sketch);
    EXPECT_EQ(sketch.bodyId, "sketch_over");
    EXPECT_EQ(sketch.label, "sketch_over");
    EXPECT_TRUE(sketch.subId.empty());
    EXPECT_EQ(sketch.occtIndex, -1);
    EXPECT_EQ(scene_.Pick(over[0], over[1], SelectionFilter::Everything), sketch) << "a line before the face behind it";
    EXPECT_EQ(scene_.Pick(over[0], over[1], SelectionFilter::FacesAndEdges).kind, SelectionKind::Face);
    EXPECT_EQ(scene_.Pick(over[0], over[1] + 30.0, SelectionFilter::Sketches).kind, SelectionKind::None);

    const auto under = At(50.0, 30.0, -20.0);
    EXPECT_EQ(scene_.Pick(under[0], under[1], SelectionFilter::Sketches).kind, SelectionKind::None);
    EXPECT_EQ(scene_.Pick(under[0], under[1], SelectionFilter::Everything).kind, SelectionKind::Face);
    const auto all = scene_.ItemsUnder(under[0], under[1], SelectionFilter::Everything);
    ASSERT_EQ(all.size(), 3u) << "the top, the bottom and the sketch below";
    EXPECT_EQ(all.back(), viewport::SketchItem("sketch_under"));
    scene_.SetDisplayMode(viewport::DisplayMode::Wireframe);
    EXPECT_EQ(scene_.Pick(under[0], under[1], SelectionFilter::Sketches), viewport::SketchItem("sketch_under"));
    scene_.SetDisplayMode(viewport::DisplayMode::ShadedWithEdges);

    const auto beside = At(130.0, 10.0, 0.0);
    EXPECT_EQ(scene_.Pick(beside[0], beside[1], SelectionFilter::Everything), viewport::SketchItem("sketch_beside"));
    scene_.SetOpenSketch("sketch_beside"); // It is drawn elsewhere.
    EXPECT_EQ(scene_.Pick(beside[0], beside[1], SelectionFilter::Everything).kind, SelectionKind::None);
    scene_.SetOpenSketch({});

    // A window takes a sketch as a whole.
    EXPECT_EQ(Ids(Window({105, 5, 0}, {155, 15, 0}, false, SelectionFilter::Sketches)), std::set<std::string>{"sketch_beside"});
    EXPECT_TRUE(Window({105, 5, 0}, {130, 15, 0}, false, SelectionFilter::Sketches).empty());
    EXPECT_EQ(Ids(Window({105, 5, 0}, {130, 15, 0}, true, SelectionFilter::Sketches)), std::set<std::string>{"sketch_beside"});
    EXPECT_EQ(Ids(Window({105, 5, 0}, {155, 15, 0}, false, SelectionFilter::Everything)), std::set<std::string>{"sketch_beside"});
    EXPECT_TRUE(Window({105, 5, 0}, {155, 15, 0}, true, SelectionFilter::FacesAndEdges).empty());
}

TEST_F(SceneSelectTest, ASelectedSketchIsOutlinedWhileItIsDrawn) {
    scene_.Sync(CaptureBodies(session_));
    const std::vector<viewport::SketchGeometry> drawn{{"one", {{{0, 0, 60}, {5, 0, 60}}, {{5, 0, 60}, {5, 5, 60}}}}, {"two", {{{0, 5, 0}, {5, 5, 0}}}}};
    scene_.SetSketches(drawn);
    const SelectionInfo one = viewport::SketchItem("one");
    const SelectionInfo two = viewport::SketchItem("two");
    EXPECT_TRUE(scene_.SetHover(one));
    EXPECT_EQ(OutlinedCornersAndLines()[1], 2);
    scene_.SetHover({});
    // Clicks with Ctrl add sketches to each other, as they add bodies.
    scene_.ToggleSelection(one);
    scene_.ToggleSelection(two);
    EXPECT_EQ(scene_.SelectedItems(), (std::vector<SelectionInfo>{one, two}));
    EXPECT_EQ(OutlinedCornersAndLines()[1], 3);

    scene_.SetOpenSketch("two"); // Its lines are drawn elsewhere now.
    EXPECT_EQ(OutlinedCornersAndLines()[1], 2);
    const auto res = scene_.Sync(CaptureBodies(session_));
    EXPECT_TRUE(res.selectionChanged);
    EXPECT_EQ(scene_.SelectedItems(), std::vector<SelectionInfo>{one});
    scene_.SetOpenSketch({});

    EXPECT_FALSE(scene_.SetSketches({drawn[0]})) << "the other one is still there";
    EXPECT_TRUE(scene_.SetSketches({drawn[1]}));
    EXPECT_TRUE(scene_.SelectedItems().empty());
    EXPECT_EQ(OutlinedCornersAndLines()[1], 0);
}

TEST_F(SceneSelectTest, APlaneOrAxisOfTheOriginIsStillPickedWithEverything) {
    LookFromAbove(true);
    scene_.SetDatums(document::ListDatums(session_));
    const auto pick = [this](double x, double y) {
        const auto at = At(x, y, 0.0);
        return scene_.PickDatum(at[0], at[1], scene_.Pick(at[0], at[1], SelectionFilter::Everything));
    };
    EXPECT_EQ(pick(-20, 0), "origin/x");
    EXPECT_EQ(pick(0, -20), "origin/y");
    EXPECT_EQ(pick(-20, -20), "");
    EXPECT_EQ(pick(50, 30), "") << "the box is in front";
}

TEST_F(SceneSelectTest, AWindowOverThousandsOfFacesIsQuick) {
    // A thousand boxes in one body: 6000 faces and 12000 edges.
    const auto box = kernel::KernelAdapter::MakeBox(8.0, 8.0, 8.0);
    ASSERT_TRUE(box) << box.error;
    BRep_Builder builder;
    TopoDS_Compound all;
    builder.MakeCompound(all);
    for (int i = 0; i < 1000; ++i) {
        gp_Trsf move;
        move.SetTranslation(gp_Vec(10.0 * (i % 10), 10.0 * ((i / 10) % 10), 10.0 * (i / 100)));
        builder.Add(all, kernel::OcctShape(box.value).Moved(TopLoc_Location(move)));
    }
    viewport::BodyGeometry body;
    body.id = "many";
    body.shape = kernel::FromOcctShape(all);
    ModelScene scene(renderer_);
    scene.Sync({body});
    scene.SetStandardView(StandardView::Isometric);

    const auto timed = [&](bool touching, SelectionFilter filter, std::size_t& count) {
        const auto start = std::chrono::steady_clock::now();
        count = scene.ItemsInWindow(150.0, 100.0, 420.0, 330.0, touching, filter).size();
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    };
    std::size_t inside = 0;
    std::size_t touched = 0;
    timed(false, SelectionFilter::Faces, inside); // The first one also copies the triangles.
    const double first = timed(false, SelectionFilter::FacesAndEdges, inside);
    const double second = timed(true, SelectionFilter::FacesAndEdges, touched);
    EXPECT_GT(inside, 100u);
    EXPECT_GT(touched, inside);
    EXPECT_LT(touched, 18000u);
    EXPECT_LT(first, 500.0) << "milliseconds";
    EXPECT_LT(second, 500.0) << "milliseconds";
    RecordProperty("inside_ms", std::to_string(first));
    RecordProperty("touching_ms", std::to_string(second));
    std::size_t under = 0;
    const auto start = std::chrono::steady_clock::now();
    under = scene.ItemsUnder(400.0, 300.0, SelectionFilter::Faces).size();
    const double third = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    EXPECT_GT(under, 2u);
    EXPECT_LT(third, 500.0) << "milliseconds";
    std::cout << "window inside " << first << " ms (" << inside << "), touching " << second << " ms (" << touched << "), under a point "
              << third << " ms (" << under << ")\n";
}

} // namespace
