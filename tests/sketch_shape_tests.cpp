#include "spark3d/sketch/sketch_shapes.hpp"

#include "spark3d/document/curve_equation.hpp"
#include "spark3d/document/document_file.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::sketch {
namespace {

using document::SketchConstraintKind;
using document::SketchCurve;
using document::SketchData;
using kernel::SketchCurveKind;
using kernel::Vec2;

struct Case {
    const char* name;
    Shape shape;
    std::vector<Vec2> clicks;
    int lines;   // Without construction lines
    int circles; // Circles and arcs, without construction
    int dof;     // How many sizes and places are left to choose
    double area; // 0 for open shapes
};

/// Of the profile, by its outline.
double AreaOf(const document::SketchData& sketch) {
    double twice = 0.0;
    std::vector<std::vector<Vec2>> pieces;
    for (const auto& curve : document::ProfileOf(sketch)) {
        pieces.push_back(kernel::SampleCurve(curve, 2000));
    }
    std::vector<Vec2> outline = pieces.front();
    pieces.erase(pieces.begin());
    while (!pieces.empty()) {
        const auto near = [&](const Vec2& p) { return std::hypot(p.u - outline.back().u, p.v - outline.back().v) < 1.0e-5; };
        const auto next = std::find_if(pieces.begin(), pieces.end(),
                                       [&](const auto& piece) { return near(piece.front()) || near(piece.back()); });
        if (next == pieces.end()) {
            return -1.0; // Not closed
        }
        if (!near(next->front())) {
            std::reverse(next->begin(), next->end());
        }
        outline.insert(outline.end(), next->begin(), next->end());
        pieces.erase(next);
    }
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const Vec2& a = outline[i];
        const Vec2& b = outline[(i + 1) % outline.size()];
        twice += a.u * b.v - a.v * b.u;
    }
    return 0.5 * std::abs(twice);
}

std::vector<SketchClick> At(const std::vector<Vec2>& places) {
    std::vector<SketchClick> clicks;
    for (const auto& at : places) {
        clicks.push_back({at});
    }
    return clicks;
}

const std::vector<Case>& Cases() {
    constexpr double pi = std::numbers::pi;
    static const std::vector<Case> kCases{
        {"Line", Shape::Line, {{1, 2}, {11, 7}}, 1, 0, 4, 0},
        {"CircleCenter", Shape::CircleCenter, {{5, 5}, {8, 9}}, 0, 1, 3, 25 * pi},
        {"CircleTwoPoint", Shape::CircleTwoPoint, {{5, 5}, {11, 13}}, 0, 1, 4, 25 * pi},
        {"CircleThreePoint", Shape::CircleThreePoint, {{15, 5}, {10, 10}, {5, 5}}, 0, 1, 6, 25 * pi},
        {"Ellipse", Shape::Ellipse, {{5, 5}, {15, 5}, {7, 9}}, 0, 0, 4, 40 * pi},
        {"ArcThreePoint", Shape::ArcThreePoint, {{10, 0}, {-10, 0}, {0, 10}}, 0, 1, 5, 0},
        {"ArcCenter", Shape::ArcCenter, {{1, 1}, {11, 1}, {1, 11}}, 0, 1, 5, 0},
        {"RectTwoPoint", Shape::RectTwoPoint, {{1, 1}, {21, 11}}, 4, 0, 4, 200},
        {"RectThreePoint", Shape::RectThreePoint, {{1, 1}, {9, 7}, {3, 15}}, 4, 0, 5, 100},
        {"RectCenter", Shape::RectCenter, {{1, 1}, {11, 6}}, 4, 0, 4, 200},
        {"RectThreePointCenter", Shape::RectThreePointCenter, {{1, 1}, {9, 7}, {-2, 5}}, 4, 0, 5, 200},
        {"SlotCenters", Shape::SlotCenters, {{1, 1}, {31, 11}, {1, 5}}, 2, 2, 5, 0},
        {"SlotOverall", Shape::SlotOverall, {{1, 1}, {31, 1}, {5, 6}}, 2, 2, 4, 200 + 25 * pi},
        {"SlotCenterPoint", Shape::SlotCenterPoint, {{1, 1}, {11, 1}, {5, 6}}, 2, 2, 4, 200 + 25 * pi},
        {"SlotThreePointArc", Shape::SlotThreePointArc, {{20, 1}, {-20, 1}, {0, 21}, {0, 26}}, 0, 4, 6, 200 * pi + 25 * pi},
        {"SlotCenterArc", Shape::SlotCenterArc, {{0, 0}, {20, 0}, {0, 20}, {25, 3}}, 0, 4, 6, 0},
        {"Polygon", Shape::Polygon, {{1, 1}, {11, 3}}, 6, 0, 4, 0},
    };
    return kCases;
}

TEST(SketchShapeTest, EveryShapeKeepsItsForm) {
    for (const auto& c : Cases()) {
        SCOPED_TRACE(c.name);
        SketchEditor editor;
        ASSERT_EQ(ClicksOf(c.shape), c.clicks.size());
        ASSERT_EQ(DrawShape(editor, c.shape, At(c.clicks)), "");
        const auto& drawn = editor.Data();
        int lines = 0;
        int circles = 0;
        for (const auto& curve : drawn.curves) {
            lines += !curve.construction && curve.kind == SketchCurveKind::Line;
            circles += !curve.construction && (curve.kind == SketchCurveKind::Circle || curve.kind == SketchCurveKind::Arc);
        }
        EXPECT_EQ(lines, c.lines);
        EXPECT_EQ(circles, c.circles);
        EXPECT_EQ(editor.Status().dof, c.dof);
        EXPECT_NE(editor.Status().dofStatus, DofStatus::OverConstrained);
        EXPECT_EQ(document::CheckSketch(drawn), "");
        if (c.area > 0.0) {
            EXPECT_NEAR(AreaOf(drawn), c.area, 1.0e-3 * c.area);
        }
        editor.Undo(); // One step
        EXPECT_TRUE(editor.Data().points.empty());

        SketchEditor helper;
        ShapeOptions options;
        options.construction = true;
        ASSERT_EQ(DrawShape(helper, c.shape, At(c.clicks), options), "");
        EXPECT_TRUE(document::ProfileOf(helper.Data()).empty());
    }
}

/// Clicks the first points, and types every size of the clicks after the first one.
TEST(SketchShapeTest, TypedSizesPlaceTheClickAndStayAsDimensions) {
    for (const auto& c : Cases()) {
        SCOPED_TRACE(c.name);
        std::vector<Vec2> clicks{c.clicks[0]};
        std::vector<TypedSize> typed;
        for (std::size_t i = 1; i < c.clicks.size(); ++i) {
            const Vec2 pointer = c.clicks[i];
            std::vector<std::optional<double>> values;
            for (const auto& size : SizesOf(c.shape, clicks, pointer)) {
                const double value = size.isAngle ? size.value : 1.1 * size.value;
                typed.push_back({i, values.size(), value, {}});
                values.emplace_back(value);
            }
            const auto at = PlaceOf(c.shape, clicks, pointer, values);
            ASSERT_TRUE(at);
            const auto reached = SizesOf(c.shape, clicks, *at);
            for (std::size_t k = 0; k < values.size(); ++k) {
                EXPECT_NEAR(reached[k].value, *values[k], 1.0e-6) << i << " " << reached[k].label;
            }
            clicks.push_back(*at);
        }
        SketchEditor editor;
        ASSERT_EQ(DrawShape(editor, c.shape, At(clicks), {}, typed), "");
        SketchEditor free;
        ASSERT_EQ(DrawShape(free, c.shape, At(clicks)), "");
        if (!typed.empty() && c.shape != Shape::ArcCenter && c.shape != Shape::Ellipse && c.shape != Shape::Polygon &&
            c.shape != Shape::SlotCenterArc) {
            // Every size but the angle around a center takes away one way to move.
            const auto sizes = static_cast<int>(typed.size());
            const bool level = std::any_of(typed.begin(), typed.end(), [](const auto& t) { return t.value == 0.0; });
            EXPECT_EQ(editor.Status().dof, free.Status().dof - sizes + (level ? 1 : 0) +
                                               (c.shape == Shape::SlotThreePointArc || c.shape == Shape::ArcThreePoint ? 1 : 0));
        }
    }
}

TEST(SketchShapeTest, PlacesFollowThePointerWhereNothingIsTyped) {
    // A length keeps the direction to the pointer, and an angle its distance.
    const auto along = PlaceOf(Shape::Line, {{0, 0}}, {3, 4}, {10.0, std::nullopt});
    ASSERT_TRUE(along);
    EXPECT_NEAR(along->u, 6.0, 1.0e-9);
    EXPECT_NEAR(along->v, 8.0, 1.0e-9);
    const auto up = PlaceOf(Shape::Line, {{0, 0}}, {3, 4}, {std::nullopt, 90.0});
    ASSERT_TRUE(up);
    EXPECT_NEAR(up->u, 0.0, 1.0e-9);
    EXPECT_NEAR(up->v, 4.0, 1.0e-9);
    // A rectangle grows to the side of the pointer.
    const auto corner = PlaceOf(Shape::RectTwoPoint, {{10, 10}}, {2, 30}, {5.0, 7.0});
    ASSERT_TRUE(corner);
    EXPECT_NEAR(corner->u, 5.0, 1.0e-9);
    EXPECT_NEAR(corner->v, 17.0, 1.0e-9);
    EXPECT_FALSE(PlaceOf(Shape::Line, {{0, 0}}, {3, 4}, {-1.0}));
    EXPECT_FALSE(PlaceOf(Shape::ArcThreePoint, {{0, 0}, {20, 0}}, {10, 3}, {5.0})); // The ends are too far apart.
}

TEST(SketchShapeTest, ATypedAngleHolds) {
    SketchEditor editor;
    const auto end = PlaceOf(Shape::Line, {{5, 5}}, {20, 9}, {20.0, 30.0});
    ASSERT_TRUE(end);
    ASSERT_EQ(DrawShape(editor, Shape::Line, At({{5, 5}, *end}), {}, {{1, 0, 20.0, "width"}, {1, 1, 30.0, "tilt"}}), "");
    EXPECT_EQ(editor.Status().dof, 2);
    std::vector<std::string> formulas;
    for (const auto& c : editor.Data().constraints) {
        formulas.push_back(c.formula);
    }
    EXPECT_NE(std::find(formulas.begin(), formulas.end(), "width"), formulas.end());
    EXPECT_NE(std::find(formulas.begin(), formulas.end(), "tilt"), formulas.end());
    // The axis that the angle is measured from is neither a profile nor a place for a hole.
    EXPECT_EQ(document::ProfileOf(editor.Data()).size(), 1u);
    EXPECT_TRUE(document::LoosePointsOf(editor.Data()).empty());
}

TEST(SketchShapeTest, AShapeOnTheOriginCanBeFullyFixed) {
    SketchEditor editor;
    SketchClick origin;
    origin.origin = true;
    ASSERT_EQ(DrawShape(editor, Shape::RectCenter, {origin, {{20, 10}}}, {}, {{1, 0, 40.0, {}}, {1, 1, 20.0, {}}}), "");
    EXPECT_EQ(editor.Status().dof, 0);
    EXPECT_EQ(editor.Status().dofStatus, DofStatus::FullyConstrained);
    EXPECT_NE(editor.MovePoint(editor.OriginPoint(), {1, 1}), "");
}

TEST(SketchShapeTest, ACircleTouchesThreeLines) {
    SketchEditor editor;
    int lines[3] = {};
    ASSERT_EQ(editor.Edit([&]() -> EditError {
        const int a = editor.AddPoint({0, 0});
        const int b = editor.AddPoint({40, 0});
        const int c = editor.AddPoint({0, 30});
        lines[0] = editor.AddLine(a, b);
        lines[1] = editor.AddLine(b, c);
        lines[2] = editor.AddLine(c, a);
        return {};
    }), "");
    const std::vector<SketchClick> clicks{{{12, 0}, 0, lines[0]}, {{18, 17}, 0, lines[1]}, {{0, 9}, 0, lines[2]}};
    ASSERT_EQ(DrawShape(editor, Shape::CircleTangent, clicks), "");
    const auto circle = editor.Data().curves.back();
    EXPECT_NEAR(circle.radius, 10.0, 1.0e-6); // The circle inside a triangle of 30, 40 and 50
    EXPECT_NE(DrawShape(editor, Shape::CircleTangent, {clicks[0], clicks[1], {{5, 5}}}), "");
}

TEST(SketchShapeTest, AnArcContinuesALineWithoutACorner) {
    SketchEditor editor;
    ASSERT_EQ(DrawShape(editor, Shape::Line, At({{0, 0}, {10, 0}})), "");
    const int end = editor.Data().curves[0].points[1];
    SketchClick start{{10, 0}, end};
    ASSERT_EQ(DrawShape(editor, Shape::ArcTangent, {start, {{10, 12}}}), "");
    const auto arc = document::GeometryOf(editor.Data(), editor.Data().curves.back());
    ASSERT_EQ(arc.kind, SketchCurveKind::Arc);
    EXPECT_NEAR(arc.points[0].u, 10.0, 1.0e-6);
    EXPECT_NEAR(arc.points[0].v, 6.0, 1.0e-6);
    // And the arc continues in another one.
    const int top = editor.Data().curves.back().points[2];
    ASSERT_EQ(DrawShape(editor, Shape::ArcTangent, {{{10, 12}, top}, {{10, 20}}}), "");
    EXPECT_NEAR(document::GeometryOf(editor.Data(), editor.Data().curves.back()).points[0].v, 16.0, 1.0e-6);
    EXPECT_NE(DrawShape(editor, Shape::ArcTangent, At({{50, 50}, {60, 60}})), "");
}

TEST(SketchShapeTest, FixCollinearAndMidpoint) {
    SketchEditor editor;
    ASSERT_EQ(DrawShape(editor, Shape::Line, At({{0, 1}, {10, 2}})), "");
    ASSERT_EQ(DrawShape(editor, Shape::Line, At({{20, 5}, {30, 9}})), "");
    const auto first = editor.Data().curves[0];
    const auto second = editor.Data().curves[1];
    ASSERT_EQ(editor.ConstrainSelection(SketchConstraintKind::Fixed, {{}, {first.id}, {}}), "");
    EXPECT_EQ(editor.Status().dof, 4);
    EXPECT_NE(editor.ConstrainSelection(SketchConstraintKind::Fixed, {{}, {first.id}, {}}), "");
    EXPECT_NE(editor.MovePoint(first.points[0], {5, 5}), "");
    ASSERT_EQ(editor.MakeCollinear({{}, {first.id, second.id}, {}}), "");
    EXPECT_EQ(editor.Status().dof, 2);
    for (const int id : second.points) {
        const Vec2 at = document::FindPoint(editor.Data(), id)->at;
        EXPECT_NEAR(at.v, 1.0 + 0.1 * at.u, 1.0e-6);
    }
    SketchClick middle{{5, 1.5}, 0, first.id, true};
    ASSERT_EQ(DrawShape(editor, Shape::CircleCenter, {middle, {{5, 4}}}), "");
    EXPECT_EQ(editor.Data().constraints.back().kind, SketchConstraintKind::Midpoint);
}

TEST(SketchShapeTest, SaysWhyAShapeIsImpossible) {
    SketchEditor editor;
    EXPECT_NE(DrawShape(editor, Shape::Line, At({{1, 1}, {1, 1}})), "");
    EXPECT_NE(DrawShape(editor, Shape::Line, At({{1, 1}})), "");
    EXPECT_NE(DrawShape(editor, Shape::CircleThreePoint, At({{0, 0}, {1, 1}, {2, 2}})), "");
    EXPECT_NE(DrawShape(editor, Shape::SlotOverall, At({{0, 0}, {10, 0}, {0, 6}})), "");
    EXPECT_NE(DrawShape(editor, Shape::SlotCenterArc, At({{0, 0}, {10, 0}, {0, 10}, {25, 0}})), "");
    EXPECT_TRUE(editor.Data().points.empty());

    // While the pointer moves, a shape is drawn without solving anything.
    auto preview = SketchEditor::Preview();
    ShapeOptions many;
    many.sides = 120;
    ASSERT_EQ(DrawShape(preview, Shape::Polygon, At({{0, 0}, {50, 0}}), many), "");
    EXPECT_TRUE(preview.Data().constraints.empty());
    ASSERT_EQ(DrawShape(editor, Shape::Polygon, At({{0, 0}, {50, 0}}), many), "");
    EXPECT_EQ(editor.Status().dof, 4);
    editor.Undo();

    ShapeOptions outside;
    outside.sides = 4;
    outside.circumscribed = true;
    ASSERT_EQ(DrawShape(editor, Shape::Polygon, At({{0, 0}, {5, 0}}), outside), "");
    EXPECT_NEAR(AreaOf(editor.Data()), 100.0, 1.0e-6); // A square around a circle of 10
}

TEST(SketchDimensionTest, SizesAlongTheAxesKeepTheirSide) {
    SketchEditor editor;
    int a = 0;
    int b = 0;
    ASSERT_EQ(editor.Edit([&]() -> std::string {
        a = editor.AddPoint({10, 10});
        b = editor.AddPoint({-5, 2});
        editor.AddLine(a, b);
        return {};
    }), "");
    ASSERT_NE(editor.AddDimension({0, SketchConstraintKind::HorizontalDistance, {a, b}, {}, 20.0, false}), 0);
    ASSERT_NE(editor.AddDimension({0, SketchConstraintKind::VerticalDistance, {a, b}, {}, 6.0, false}), 0);
    const auto at = [&](int id) { return spark3d::document::FindPoint(editor.Data(), id)->at; };
    EXPECT_NEAR(at(a).u - at(b).u, 20.0, 1.0e-6);
    EXPECT_NEAR(at(a).v - at(b).v, 6.0, 1.0e-6);
    EXPECT_EQ(editor.Status().dof, 2); // Where the line is

    // The length follows from both, so it only shows, and changes with them.
    const int length = editor.AddDimension({0, SketchConstraintKind::Distance, {a, b}, {}, 1.0, false});
    ASSERT_NE(length, 0);
    EXPECT_TRUE(editor.Data().constraints.back().driven);
    EXPECT_NEAR(editor.Data().constraints.back().value, std::hypot(20.0, 6.0), 1.0e-6);
    EXPECT_NE(editor.SetDimension(length, 5.0), "");
    EXPECT_NE(editor.ToggleDriven({length}), "");
    const int height = editor.Data().constraints[1].id;
    ASSERT_EQ(editor.ToggleDriven({height}), "");
    EXPECT_EQ(editor.ToggleDriven({length}), "");
    ASSERT_EQ(editor.SetDimension(length, 25.0), "");
    EXPECT_NEAR(editor.Data().constraints[1].value, 15.0, 1.0e-6);
    EXPECT_EQ(spark3d::document::CheckSketch(editor.Data()), "");
}

TEST(SketchDimensionTest, CirclesAreMeasuredFromTheirCenters) {
    SketchEditor editor;
    int circles[2] = {};
    ASSERT_EQ(editor.Edit([&]() -> std::string {
        circles[0] = editor.AddCircle(editor.AddPoint({0, 0}), 3.0);
        circles[1] = editor.AddCircle(editor.AddPoint({12, 5}), 4.0);
        return {};
    }), "");
    const auto between = editor.DimensionOf({{}, {circles[0], circles[1]}, {}});
    ASSERT_TRUE(between.has_value());
    EXPECT_EQ(between->constraint.kind, SketchConstraintKind::Distance);
    EXPECT_NEAR(between->constraint.value, 13.0, 1.0e-9);
}

TEST(SketchDimensionTest, OnlyLinesBecomeCenterlines) {
    SketchEditor editor;
    int line = 0;
    int circle = 0;
    ASSERT_EQ(editor.Edit([&]() -> std::string {
        const int a = editor.AddPoint({0, 0});
        line = editor.AddLine(a, editor.AddPoint({0, 9}));
        circle = editor.AddCircle(a, 3.0);
        return {};
    }), "");
    EXPECT_NE(editor.ToggleCenterline({circle}), "");
    ASSERT_EQ(editor.ToggleCenterline({line}), "");
    EXPECT_TRUE(editor.Data().curves[0].centerline && editor.Data().curves[0].construction);
    ASSERT_EQ(editor.ToggleConstruction({line}), "");
    EXPECT_FALSE(editor.Data().curves[0].centerline || editor.Data().curves[0].construction);
}


TEST(SketchCurveTest, AnArcLeavesALineSmoothlyOrAtARightAngle) {
    for (const bool square : {false, true}) {
        SCOPED_TRACE(square);
        SketchEditor editor;
        int end = 0;
        ASSERT_EQ(DrawShape(editor, Shape::Line, At({{0, 0}, {20, 0}}), {}, {}, &end), "");
        const auto beyond = DirectionBeyond(editor.Data(), end);
        ASSERT_TRUE(beyond);
        EXPECT_NEAR(beyond->u, 1.0, 1.0e-9);
        EXPECT_FALSE(DirectionBeyond(editor.Data(), 0));
        ShapeOptions options;
        options.square = square;
        ASSERT_EQ(DrawShape(editor, Shape::ArcTangent, {{{20, 0}, end}, {{30, 10}}}, options), "");
        const auto& drawn = editor.Data();
        const auto arc = document::GeometryOf(drawn, drawn.curves.back());
        ASSERT_EQ(arc.kind, SketchCurveKind::Arc);
        EXPECT_NEAR(arc.points[0].u, square ? 30.0 : 20.0, 1.0e-6);
        EXPECT_NEAR(arc.points[0].v, square ? 0.0 : 10.0, 1.0e-6);
        EXPECT_EQ(editor.Status().dof, 5); // 3 of the level line, and 2 of the arc
    }
}

TEST(SketchCurveTest, ControlPointsPullTheCurve) {
    SketchEditor editor;
    ASSERT_EQ(editor.Edit([&]() -> std::string {
        std::vector<int> points;
        for (const auto& at : {Vec2{0, 0}, Vec2{0, 30}, Vec2{30, 30}, Vec2{30, 0}}) {
            points.push_back(editor.AddPoint(at));
        }
        editor.AddControlSpline(points);
        editor.AddLine(points.back(), points.front());
        return {};
    }), "");
    EXPECT_EQ(document::CheckSketch(editor.Data()), "");
    EXPECT_TRUE(document::IsClosedProfile(editor.Data()));
    const auto samples = kernel::SampleCurve(document::GeometryOf(editor.Data(), editor.Data().curves[0]), 12);
    EXPECT_NEAR(samples[6].u, 15.0, 1.0e-9); // With four points it is a Bezier curve.
    EXPECT_NEAR(samples[6].v, 22.5, 1.0e-9);
    EXPECT_NEAR(AreaOf(editor.Data()), 540.0, 0.1);
    ASSERT_EQ(editor.MovePoint(editor.Data().points[1].id, {0, 60}), "");
    EXPECT_GT(AreaOf(editor.Data()), 700.0);
}

TEST(SketchCurveTest, EquationsGiveCurves) {
    using document::CurveEquation;
    document::ParameterTable parameters;
    ASSERT_TRUE(parameters.SetExpression("Radius", "20"));
    ASSERT_TRUE(parameters.SetExpression("t", "7")); // The running value hides it.
    const auto circle = document::PlacesOf({CurveEquation::Kind::Parametric, "radius * cos(t)", "Radius * sin(t)", "0", "2 * pi"}, parameters);
    ASSERT_TRUE(circle.ok) << circle.error;
    EXPECT_NEAR(circle.value.front().u, circle.value.back().u, 1.0e-9);
    for (const auto& at : kernel::SampleCurve({SketchCurveKind::Spline, circle.value, 0.0}, 500)) {
        EXPECT_NEAR(std::hypot(at.u, at.v), 20.0, 0.01);
    }
    const auto spiral = document::PlacesOf({CurveEquation::Kind::Polar, "5 + 2 * t", "360 * t", "0", "10"}, parameters);
    ASSERT_TRUE(spiral.ok) << spiral.error;
    EXPECT_NEAR(spiral.value.back().u, 25.0, 1.0e-6);
    EXPECT_GT(spiral.value.size(), circle.value.size());
    const auto parabola = document::PlacesOf({CurveEquation::Kind::Explicit, "", "x^2 / 10", "-t", "t"}, parameters);
    ASSERT_TRUE(parabola.ok) << parabola.error;
    EXPECT_NEAR(parabola.value.front().v, 4.9, 1.0e-9);
    for (const auto& bad : {CurveEquation{CurveEquation::Kind::Explicit, "", "1 / x", "0", "1"},
                            CurveEquation{CurveEquation::Kind::Explicit, "", "nothing * x", "0", "1"},
                            CurveEquation{CurveEquation::Kind::Explicit, "", "x", "1", "1"},
                            CurveEquation{CurveEquation::Kind::Parametric, "", "t", "0", "1"},
                            CurveEquation{CurveEquation::Kind::Parametric, "3", "4", "0", "1"}}) {
        const auto refused = document::PlacesOf(bad, parameters);
        EXPECT_FALSE(refused.ok);
        EXPECT_FALSE(refused.error.empty());
    }
}

TEST(SketchCurveTest, AnEquationCurveStaysInPlaceAndItsCopyIsFree) {
    SketchEditor editor;
    document::CurveEquation equation{document::CurveEquation::Kind::Explicit, "", "x^2", "0", "4"};
    const std::vector<Vec2> places{{0, 0}, {1, 1}, {2, 4}, {4, 16}};
    ASSERT_EQ(editor.SetEquation(0, equation, places), "");
    const auto curve = editor.Data().curves.back();
    EXPECT_EQ(document::HiddenPointsOf(editor.Data()).size(), 2u);
    EXPECT_EQ(editor.Status().dof, 0);
    EXPECT_NE(editor.MovePoint(curve.points.back(), {9, 9}), "");
    EXPECT_NE(editor.Transform({{}, {curve.id}, {}}, {{5, 0}}, false), "");

    // Its ends stay the same points when it gets another number of places.
    ASSERT_EQ(editor.SetEquation(curve.id, equation, {{0, 0}, {5, 25}}), "");
    EXPECT_EQ(editor.Data().curves.back().points, (std::vector<int>{curve.points.front(), curve.points.back()}));
    EXPECT_EQ(editor.Data().points.size(), 2u);
    ASSERT_EQ(editor.SetEquation(curve.id, equation, places), "");
    EXPECT_EQ(document::CheckSketch(editor.Data()), "");

    ASSERT_EQ(editor.Transform({{}, {curve.id}, {}}, {{50, 0}}, true), "");
    const auto copy = editor.Data().curves.back();
    EXPECT_TRUE(copy.equation.Empty());
    EXPECT_EQ(editor.MovePoint(copy.points.back(), {60, 20}), "");
}

TEST(SketchCurveTest, ArcsHaveARadiusAndTurnedPartsADiameter) {
    SketchData drawn;
    drawn.points = {{1, {0, 0}}, {2, {10, 0}}, {3, {0, 10}}, {4, {30, -10}}, {5, {30, 30}}, {6, {38, 0}}, {7, {38, 20}}};
    drawn.curves = {{8, SketchCurveKind::Arc, {1, 2, 3}, 0.0, false, false, {}, {}},
                    {9, SketchCurveKind::Line, {4, 5}, 0.0, true, false, {}, {}},
                    {10, SketchCurveKind::Line, {6, 7}, 0.0, false, false, {}, {}}};
    drawn.curves[1].centerline = true;
    drawn.nextId = 11;
    SketchEditor editor(drawn);
    ASSERT_EQ(editor.Constrain({0, SketchConstraintKind::Vertical, {}, {9}, 0.0, false}), "");
    ASSERT_EQ(editor.Constrain({0, SketchConstraintKind::Vertical, {}, {10}, 0.0, false}), "");

    auto radius = editor.DimensionOf({{}, {8}, {}});
    ASSERT_TRUE(radius);
    EXPECT_EQ(radius->constraint.kind, SketchConstraintKind::Radius);
    EXPECT_NEAR(radius->constraint.value, 10.0, 1.0e-9);
    radius->constraint.value = 12.0;
    ASSERT_EQ(editor.Constrain(radius->constraint), "");
    const auto arc = document::GeometryOf(editor.Data(), editor.Data().curves[0]).points;
    EXPECT_NEAR(std::hypot(arc[1].u - arc[0].u, arc[1].v - arc[0].v), 12.0, 1.0e-6);

    for (const auto& picked : {std::vector<int>{9, 10}, std::vector<int>{10, 9}}) {
        const auto across = editor.DimensionOf({{}, picked, {}});
        ASSERT_TRUE(across);
        EXPECT_EQ(across->constraint.kind, SketchConstraintKind::LineDiameter);
        EXPECT_NEAR(across->constraint.value, 16.0, 1.0e-6);
    }
    auto across = editor.DimensionOf({{}, {9, 10}, {}})->constraint;
    across.value = 50.0;
    ASSERT_EQ(editor.Constrain(across), "");
    const auto line = document::GeometryOf(editor.Data(), editor.Data().curves[1]).points;
    const auto side = document::GeometryOf(editor.Data(), editor.Data().curves[2]).points;
    EXPECT_NEAR(std::abs(side[0].u - line[0].u), 25.0, 1.0e-6);
    EXPECT_GT(side[0].u, line[0].u); // It stays on its side.

    const auto saved = document::ParseSketch(document::SerializeSketch(editor.Data()));
    ASSERT_TRUE(saved.ok) << saved.error;
    EXPECT_EQ(saved.value.constraints.back().kind, SketchConstraintKind::LineDiameter);
}

TEST(SketchCurveTest, AutoDimensionLeavesNothingFree) {
    // A plate with a rounded corner, a slanted side, a hole and a curve, as a drawing file brings it
    const std::vector<kernel::ProfileCurve> curves{
        {SketchCurveKind::Line, {{5, 3}, {45, 3}}, 0.0},
        {SketchCurveKind::Line, {{45, 3}, {45, 23}}, 0.0},
        {SketchCurveKind::Arc, {{35, 23}, {45, 23}, {35, 33}}, 0.0},
        {SketchCurveKind::Line, {{35, 33}, {15, 28}}, 0.0},
        {SketchCurveKind::Line, {{15, 28}, {5, 3}}, 0.0},
        {SketchCurveKind::Circle, {{25, 15}}, 4.0},
        {SketchCurveKind::Spline, {{60, 0}, {65, 9}, {75, 4}}, 0.0},
    };
    SketchEditor editor;
    ASSERT_EQ(editor.Insert(curves, {}), "");
    ASSERT_GT(editor.Status().dof, 10);
    const auto before = editor.Data();
    int added = 0;
    ASSERT_EQ(editor.AutoDimension({}, {}, &added), "");
    EXPECT_EQ(editor.Status().dof, 0);
    EXPECT_EQ(static_cast<std::size_t>(added), editor.Data().constraints.size());
    for (const auto& point : before.points) { // Nothing moved.
        const auto now = document::FindPoint(editor.Data(), point.id)->at;
        EXPECT_NEAR(now.u, point.at.u, 1.0e-5);
        EXPECT_NEAR(now.v, point.at.v, 1.0e-5);
    }
    const auto count = [&](SketchConstraintKind kind) {
        return std::count_if(editor.Data().constraints.begin(), editor.Data().constraints.end(), [&](const auto& c) { return c.kind == kind; });
    };
    EXPECT_EQ(count(SketchConstraintKind::Tangent), 1);
    EXPECT_EQ(count(SketchConstraintKind::Diameter), 1);
    EXPECT_NE(editor.AutoDimension({}, {}), ""); // Nothing is missing now.
    editor.Undo();
    EXPECT_TRUE(editor.Data().constraints.empty());

    // Without the place, the sketch can still be moved and only that.
    ASSERT_EQ(editor.AutoDimension({}, {true, true, false}), "");
    EXPECT_EQ(editor.Status().dof, 2);
    editor.Undo();
    ASSERT_EQ(editor.AutoDimension({{}, {editor.Data().curves[5].id}, {}}, {}), "");
    EXPECT_EQ(editor.Data().constraints.size(), 3u); // The hole: its size and its place
}

TEST(SketchCurveTest, StretchingKeepsTheRestInPlace) {
    SketchEditor editor;
    ASSERT_EQ(editor.Insert({{SketchCurveKind::Line, {{0, 0}, {40, 0}}, 0.0},
                             {SketchCurveKind::Line, {{40, 0}, {40, 20}}, 0.0},
                             {SketchCurveKind::Line, {{40, 20}, {0, 20}}, 0.0},
                             {SketchCurveKind::Line, {{0, 20}, {0, 0}}, 0.0},
                             {SketchCurveKind::Circle, {{35, 10}}, 3.0}},
                            {}),
              "");
    ASSERT_EQ(editor.AutoDimension({}, {}), "");
    const auto curves = editor.Data().curves;
    ASSERT_EQ(editor.Stretch({{}, {curves[1].id, curves[4].id}, {}}, {15, 0}), "");
    const auto bottom = document::GeometryOf(editor.Data(), curves[0]).points;
    EXPECT_NEAR(bottom[0].u, 0.0, 1.0e-6);
    EXPECT_NEAR(bottom[1].u, 55.0, 1.0e-6);
    EXPECT_NEAR(document::FindPoint(editor.Data(), curves[4].points[0])->at.u, 50.0, 1.0e-6);
    EXPECT_EQ(editor.Status().dof, 0);
    EXPECT_NE(editor.Stretch({{}, {curves[1].id}, {}}, {5, 5}), ""); // The lower side has to stay level.
    EXPECT_NE(editor.Stretch({}, {5, 0}), "");
}

TEST(SketchCurveTest, OpenEndsAreFound) {
    SketchEditor editor;
    ASSERT_EQ(editor.Insert({{SketchCurveKind::Line, {{0, 0}, {20, 0}}, 0.0},
                             {SketchCurveKind::Line, {{20, 0}, {20, 10}}, 0.0},
                             {SketchCurveKind::Line, {{10, 0}, {10, 5}}, 0.0}, // Starts on the first line
                             {SketchCurveKind::Circle, {{50, 5}}, 2.0}},
                            {}),
              "");
    ASSERT_EQ(editor.OpenEnds().size(), 3u);
    EXPECT_NEAR(editor.OpenEnds()[0].u, 0.0, 1.0e-9);
    ASSERT_EQ(editor.Insert({{SketchCurveKind::Line, {{0, 0}, {20, 10}}, 0.0}}, {}), "");
    EXPECT_EQ(editor.OpenEnds().size(), 0u); // It also runs through the end of the short line.
    ASSERT_EQ(editor.Insert({{SketchCurveKind::Line, {{100, 0}, {120, 0}}, 0.0}}, {}, true), "");
    EXPECT_TRUE(editor.OpenEnds().empty()); // Helper lines may end anywhere.
}

TEST(SketchCurveTest, InsertedDrawingsJoinWhereTheirEndsMeet) {
    SketchEditor editor;
    const std::vector<kernel::ProfileCurve> curves{
        {SketchCurveKind::Line, {{0, 0}, {20, 0}}, 0.0},
        {SketchCurveKind::Arc, {{20, 5}, {20.0002, 0}, {20, 10}}, 0.0},
        {SketchCurveKind::Line, {{20, 10}, {0, 10}}, 0.0},
        {SketchCurveKind::Line, {{0, 10}, {0, 0.0003}}, 0.0},
        {SketchCurveKind::Line, {{20, 0}, {0, 0}}, 0.0}, // The first one again
        {SketchCurveKind::Line, {{3, 3}, {3, 3}}, 0.0},
        {SketchCurveKind::Circle, {{5, 5}}, 2.0},
    };
    bool fixed = true;
    ASSERT_EQ(editor.Insert(curves, {{50, 50}}, false, &fixed), "");
    EXPECT_FALSE(fixed);
    EXPECT_EQ(editor.Data().curves.size(), 5u);
    EXPECT_TRUE(document::IsClosedProfile(editor.Data()));
    EXPECT_EQ(document::LoosePointsOf(editor.Data()).size(), 1u);
    EXPECT_EQ(document::CheckSketch(editor.Data()), "");
    EXPECT_NE(SketchEditor().Insert({}, {}), "");

    std::vector<kernel::ProfileCurve> many;
    for (int i = 0; i < 5000; ++i) {
        many.push_back({SketchCurveKind::Circle, {{i * 10.0, 0}}, 3.0});
    }
    SketchEditor large;
    ASSERT_EQ(large.Insert(many, {}, false, &fixed), "");
    EXPECT_TRUE(fixed);
    EXPECT_EQ(large.Data().curves.size(), 5000u);
}

TEST(SketchShapeTest, TheLineThatClosesAnOutlineStaysUpright) {
    SketchEditor editor;
    const std::vector<Vec2> corners{{0, 0}, {80, 0}, {80, 8}, {8, 8}, {8, 40}, {0, 40}};
    int first = 0;
    int last = 0;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        std::vector<SketchClick> clicks = At({corners[i], corners[(i + 1) % corners.size()]});
        clicks[0].point = last;
        clicks[1].point = i + 1 == corners.size() ? first : 0;
        ASSERT_EQ(DrawShape(editor, Shape::Line, clicks, {}, {}, &last), "");
        if (i == 0) {
            first = editor.Data().curves[0].points[0];
        }
    }
    int upright = 0;
    int level = 0;
    for (const auto& constraint : editor.Data().constraints) {
        upright += constraint.kind == SketchConstraintKind::Vertical;
        level += constraint.kind == SketchConstraintKind::Horizontal;
    }
    EXPECT_EQ(upright, 3);
    EXPECT_EQ(level, 3);
    EXPECT_NE(editor.Status().dofStatus, DofStatus::OverConstrained);
}

} // namespace
} // namespace spark3d::sketch
