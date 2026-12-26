#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/sketch_sizes.hpp"
#include "spark3d/sketch/sketch_editor.hpp"
#include "spark3d/sketch/sketch_freedom.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <string>
#include <vector>

// Dimensions that follow other dimensions, places that a click snaps to, and what can still move.

namespace {

using namespace spark3d;
using document::SketchConstraint;
using document::SketchConstraintKind;
using kernel::Vec2;
using sketch::EditError;
using sketch::SketchClick;
using sketch::SketchEditor;
using sketch::SketchSelection;

class SketchLinkTest : public ::testing::Test {
protected:
    int Line(Vec2 a, Vec2 b) {
        int id = 0;
        EXPECT_EQ(editor.Edit([&]() -> EditError {
            id = editor.AddLine(editor.AddPoint(a), editor.AddPoint(b));
            return {};
        }), "");
        return id;
    }

    int Circle(Vec2 center, double radius) {
        int id = 0;
        EXPECT_EQ(editor.Edit([&]() -> EditError {
            id = editor.AddCircle(editor.AddPoint(center), radius);
            return {};
        }), "");
        return id;
    }

    /// Adds the dimension that measures this curve, and gives its ID.
    int Size(int curve) {
        SketchSelection selection;
        selection.curves = {curve};
        const auto dimension = editor.DimensionOf(selection);
        EXPECT_TRUE(dimension.has_value());
        int id = 0;
        EXPECT_EQ(editor.Edit([&]() -> EditError {
            id = editor.AddDimension(dimension->constraint);
            return {};
        }), "");
        return id;
    }

    double Length(int line) const {
        const auto p = document::GeometryOf(editor.Data(), *document::FindCurve(editor.Data(), line)).points;
        return std::hypot(p[1].u - p[0].u, p[1].v - p[0].v);
    }

    const SketchConstraint& Constraint(int id) const {
        for (const auto& each : editor.Data().constraints) {
            if (each.id == id) {
                return each;
            }
        }
        ADD_FAILURE() << "there is no constraint " << id;
        return editor.Data().constraints.front();
    }

    std::string Name(int size) const { return document::SizeName(Constraint(size)); }

    SketchEditor editor;
};

TEST_F(SketchLinkTest, ADimensionFollowsAnotherOne) {
    editor.SetParameters({});
    const int width = Line({0, 0}, {40, 0});
    const int height = Line({0, 20}, {10, 20});
    const int third = Line({0, 40}, {10, 40});
    const int w = Size(width);
    const int h = Size(height);
    const int t = Size(third);
    ASSERT_EQ(editor.SetDimension(h, 40, Name(w)), "");
    EXPECT_NEAR(Length(height), 40.0, 1.0e-6);
    ASSERT_EQ(editor.SetDimension(t, 25, Name(h) + " / 2 + 5"), "");
    EXPECT_NEAR(Length(third), 25.0, 1.0e-6);

    ASSERT_EQ(editor.SetDimension(w, 60), "");
    EXPECT_NEAR(Length(width), 60.0, 1.0e-6);
    EXPECT_NEAR(Length(height), 60.0, 1.0e-6);
    EXPECT_NEAR(Length(third), 35.0, 1.0e-6);
    EXPECT_NEAR(editor.Evaluate(Name(w) + " * 2").value, 120.0, 1.0e-9);

    editor.Undo();
    EXPECT_NEAR(Length(third), 25.0, 1.0e-6) << "one step takes all of it back";
}

TEST_F(SketchLinkTest, ACircleOfDimensionsIsRefused) {
    editor.SetParameters({});
    const int a = Size(Line({0, 0}, {40, 0}));
    const int b = Size(Line({0, 20}, {10, 20}));
    ASSERT_EQ(editor.SetDimension(b, 40, Name(a)), "");
    const auto before = editor.Data();
    EXPECT_NE(editor.SetDimension(a, 40, Name(b)), "");
    EXPECT_NE(editor.SetDimension(a, 40, Name(a) + " + 1"), "");
    EXPECT_NE(editor.SetDimension(a, 40, "nobody * 2"), "");
    EXPECT_EQ(Constraint(a).formula, "");
    EXPECT_EQ(editor.Data().constraints.size(), before.constraints.size());
}

TEST_F(SketchLinkTest, ADeletedDimensionLeavesItsSizeBehind) {
    editor.SetParameters({});
    const int height = Line({0, 20}, {10, 20});
    const int a = Size(Line({0, 0}, {40, 0}));
    const int b = Size(height);
    ASSERT_EQ(editor.SetDimension(b, 20, Name(a) + " / 2"), "");
    SketchSelection gone;
    gone.constraints = {a};
    ASSERT_EQ(editor.Remove(gone), "");
    EXPECT_NEAR(Length(height), 20.0, 1.0e-6);
    EXPECT_NEAR(editor.Evaluate(Constraint(b).formula).value, 20.0, 1.0e-6) << Constraint(b).formula;
}

TEST_F(SketchLinkTest, ADrivenDimensionCanDriveAnotherOne) {
    editor.SetParameters({});
    const int width = Line({0, 0}, {40, 0});
    const int other = Line({0, 20}, {10, 20});
    const int w = Size(width);
    const int o = Size(other);
    ASSERT_EQ(editor.ToggleDriven({w}), "");
    ASSERT_EQ(editor.SetDimension(o, 40, Name(w)), "");
    EXPECT_NEAR(Length(other), 40.0, 1.0e-6);
    const int end = document::FindCurve(editor.Data(), width)->points.at(1);
    ASSERT_EQ(editor.MovePoint(end, {55, 0}), "");
    editor.EndMove();
    EXPECT_NEAR(Length(other), Length(width), 1.0e-5);
}

TEST_F(SketchLinkTest, TheDocumentFollowsParametersThroughDimensions) {
    document::DocumentSession session;
    session.SetSketchSolver(sketch::SolveConstraints);
    ASSERT_TRUE(session.SetGlobalParameter("width", "40").ok);
    document::ParameterTable parameters;
    ASSERT_TRUE(parameters.SetExpressions({{"width", "40"}}));
    editor.SetParameters(parameters);
    const int height = Line({0, 20}, {10, 20});
    const int a = Size(Line({0, 0}, {40, 0}));
    const int b = Size(height);
    ASSERT_EQ(editor.SetDimension(a, 40, "width"), "");
    ASSERT_EQ(editor.SetDimension(b, 20, Name(a) + " / 2"), "");

    document::FeatureNode feature;
    feature.type = document::FeatureType::Sketch;
    feature.name = "Sketch1";
    feature.sketch = std::make_shared<document::SketchData>(editor.Data());
    const auto added = session.AddFeature(feature);
    ASSERT_TRUE(added.ok) << added.error;
    const auto lengthNow = [&](const document::DocumentSession& in) {
        const auto& data = *in.ListFeatures().back().sketch;
        const auto p = document::GeometryOf(data, *document::FindCurve(data, height)).points;
        return std::hypot(p[1].u - p[0].u, p[1].v - p[0].v);
    };
    EXPECT_NEAR(lengthNow(session), 20.0, 1.0e-6);
    const auto wider = session.SetGlobalParameter("width", "70");
    ASSERT_TRUE(wider.ok) << wider.error;
    EXPECT_NEAR(lengthNow(session), 35.0, 1.0e-6);

    // A file keeps the link.
    document::DocumentSession again;
    again.SetSketchSolver(sketch::SolveConstraints);
    ASSERT_TRUE(again.LoadState(session.ExportState()).ok);
    ASSERT_TRUE(again.SetGlobalParameter("width", "10").ok);
    EXPECT_NEAR(lengthNow(again), 5.0, 1.0e-6);
}

TEST_F(SketchLinkTest, ClicksTieNewPointsToWhatTheySnapTo) {
    const int across = Line({-20, 0}, {20, 0});
    const int upright = Line({5, -20}, {5, 20});
    SketchClick crossing;
    crossing.at = {5, 0};
    crossing.curve = across;
    crossing.crossing = upright;
    const int circle = Circle({60, 0}, 10);
    SketchClick top;
    top.at = {60, 10};
    top.curve = circle;
    top.upright = true;
    int onBoth = 0;
    int onTop = 0;
    ASSERT_EQ(editor.Edit([&]() -> EditError {
        onBoth = editor.PointFor(crossing);
        onTop = editor.PointFor(top);
        return {};
    }), "");
    const auto at = [&](int id) { return document::FindPoint(editor.Data(), id)->at; };
    ASSERT_EQ(editor.MovePoint(document::FindCurve(editor.Data(), circle)->points.at(0), {70, 5}), "");
    editor.EndMove();
    const double radius = document::FindCurve(editor.Data(), circle)->radius;
    const Vec2 center = at(document::FindCurve(editor.Data(), circle)->points.at(0));
    EXPECT_NEAR(at(onTop).u, center.u, 1.0e-6);
    EXPECT_NEAR(std::abs(at(onTop).v - center.v), radius, 1.0e-6);
    EXPECT_NEAR(at(onBoth).u, 5.0, 1.0e-6);
    EXPECT_NEAR(at(onBoth).v, 0.0, 1.0e-6);
}

TEST_F(SketchLinkTest, AClickOnAnEdgeOfTheModelProjectsIt) {
    auto edge = std::make_shared<sketch::ProjectedEdge2D>();
    edge->bodyId = "body_1";
    edge->edgeId = "body_1:edge:3";
    edge->end = {30, 0};
    edge->valid = true;
    SketchClick click;
    click.at = {30, 0};
    click.edge = edge;
    int end = 0;
    ASSERT_EQ(editor.Edit([&]() -> EditError {
        end = editor.PointFor(click);
        editor.AddLine(end, editor.AddPoint({30, 40}));
        return {};
    }), "");
    ASSERT_EQ(editor.Data().curves.size(), 2u);
    EXPECT_TRUE(editor.Data().curves.front().fixed);
    edge->end = {50, 0};
    ASSERT_EQ(editor.Edit([&]() { return editor.Project(*edge); }), "");
    EXPECT_NEAR(document::FindPoint(editor.Data(), end)->at.u, 50.0, 1.0e-6) << "it stays on the corner";
}

TEST_F(SketchLinkTest, TellsWhatCanStillMove) {
    EXPECT_FALSE(editor.IsFullyConstrained()) << "nothing is drawn";
    const int first = Line({0, 0}, {40, 0});
    const int second = Line({0, 30}, {40, 35});
    EXPECT_TRUE(editor.Freedom().curves.contains(first));
    const auto& start = document::FindCurve(editor.Data(), first)->points;
    ASSERT_EQ(editor.Edit([&]() -> EditError {
        SketchConstraint c;
        c.kind = SketchConstraintKind::Coincident;
        c.points = {start.at(0), editor.OriginPoint()};
        return editor.Constrain(c);
    }), "");
    ASSERT_EQ(editor.Edit([&]() -> EditError {
        SketchConstraint c;
        c.kind = SketchConstraintKind::Horizontal;
        c.curves = {first};
        return editor.Constrain(c);
    }), "");
    EXPECT_TRUE(editor.Freedom().curves.contains(first)) << "its length is open";
    static_cast<void>(Size(first));
    EXPECT_FALSE(editor.Freedom().curves.contains(first));
    EXPECT_TRUE(editor.Freedom().curves.contains(second));
    EXPECT_FALSE(editor.IsFullyConstrained());

    int added = 0;
    ASSERT_EQ(editor.AutoDimension({}, {}, &added), "");
    EXPECT_GT(added, 0);
    EXPECT_TRUE(editor.IsFullyConstrained());
    EXPECT_EQ(editor.Status().dof, 0);
}

TEST_F(SketchLinkTest, FreedomAgreesWithTheSolver) {
    const int circle = Circle({10, 10}, 5);
    EXPECT_TRUE(editor.Freedom().curves.contains(circle));
    ASSERT_EQ(editor.AutoDimension({}, {}), "");
    EXPECT_EQ(editor.Status().dof == 0, editor.IsFullyConstrained());
    ASSERT_EQ(editor.AddPolygon({80, 0}, {100, 0}, 6), "");
    EXPECT_EQ(editor.Status().dof == 0, editor.IsFullyConstrained());
    EXPECT_EQ(editor.Freedom().ways, editor.Status().dof);

    // A slot repeats what one of its constraints says, which the solver counts twice.
    ASSERT_EQ(editor.AddSlot({0, 80}, {40, 80}, 8), "");
    ASSERT_EQ(editor.AutoDimension({}, {}), "");
    EXPECT_EQ(editor.WaysToMove(), 0);
    EXPECT_TRUE(editor.IsFullyConstrained());
}

} // namespace
