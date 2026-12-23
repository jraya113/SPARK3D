#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/sketch_profile.hpp"
#include "spark3d/sketch/sketch_editor.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

namespace {

using namespace spark3d;
using document::FeatureNode;
using document::FeatureType;
using document::SketchConstraint;
using document::SketchConstraintKind;
using document::SketchData;
using kernel::SketchCurveKind;
using kernel::Vec2;
using sketch::EditError;
using sketch::SketchEditor;
using sketch::SketchSelection;

constexpr double kPi = std::numbers::pi;
const kernel::Plane3 kXY{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}};

struct Rect {
    std::vector<int> corners;
    std::vector<int> sides; // bottom, right, top, left
};

/// Four loose lines that share their corners, without constraints.
Rect DrawRect(SketchEditor& editor, Vec2 low, Vec2 high) {
    Rect r;
    EXPECT_EQ(editor.Edit([&]() -> EditError {
        r.corners = {editor.AddPoint(low), editor.AddPoint({high.u, low.v}), editor.AddPoint(high),
                     editor.AddPoint({low.u, high.v})};
        for (int i = 0; i < 4; ++i) {
            r.sides.push_back(editor.AddLine(r.corners[static_cast<std::size_t>(i)],
                                             r.corners[static_cast<std::size_t>((i + 1) % 4)]));
        }
        return {};
    }), "");
    return r;
}

int DrawLine(SketchEditor& editor, Vec2 a, Vec2 b) {
    int id = 0;
    EXPECT_EQ(editor.Edit([&]() -> EditError {
        id = editor.AddLine(editor.AddPoint(a), editor.AddPoint(b));
        return {};
    }), "");
    return id;
}

int DrawCircle(SketchEditor& editor, Vec2 center, double radius) {
    int id = 0;
    EXPECT_EQ(editor.Edit([&]() -> EditError {
        id = editor.AddCircle(editor.AddPoint(center), radius);
        return {};
    }), "");
    return id;
}

std::vector<Vec2> PointsOf(const SketchEditor& editor, int curve) {
    return document::GeometryOf(editor.Data(), *document::FindCurve(editor.Data(), curve)).points;
}

double Length(const SketchEditor& editor, int line) {
    const auto p = PointsOf(editor, line);
    return std::hypot(p[1].u - p[0].u, p[1].v - p[0].v);
}

double Radius(const SketchEditor& editor, int circle) {
    return document::FindCurve(editor.Data(), circle)->radius;
}

double ProfileArea(const SketchData& sketch) {
    const auto faces = kernel::MakeProfileFaces(document::ProfileOf(sketch), kXY);
    EXPECT_TRUE(faces) << faces.error;
    return faces ? kernel::KernelAdapter::ComputeSurfaceArea(faces.value).value : 0.0;
}

EditError Dimension(SketchEditor& editor, const SketchSelection& selection, double value) {
    auto dimension = editor.DimensionOf(selection);
    if (!dimension) {
        return "nothing to measure";
    }
    dimension->constraint.value = value;
    return editor.Constrain(dimension->constraint);
}

TEST(SketchEditorTest, DimensionsAndConstraintsMoveTheGeometry) {
    SketchEditor editor;
    const Rect r = DrawRect(editor, {0, 0}, {33, 17});
    EXPECT_EQ(editor.Status().dof, 8);
    EXPECT_EQ(editor.ConstrainSelection(SketchConstraintKind::Horizontal, {{}, {r.sides[0], r.sides[2]}, {}}), "");
    EXPECT_EQ(editor.ConstrainSelection(SketchConstraintKind::Vertical, {{}, {r.sides[1], r.sides[3]}, {}}), "");
    EXPECT_EQ(editor.Status().dof, 4);
    EXPECT_EQ(Dimension(editor, {{}, {r.sides[0]}, {}}, 40.0), "");
    EXPECT_EQ(Dimension(editor, {{}, {r.sides[1]}, {}}, 20.0), "");
    EXPECT_NEAR(Length(editor, r.sides[2]), 40.0, 1e-6);
    EXPECT_NEAR(Length(editor, r.sides[3]), 20.0, 1e-6);
    EXPECT_NEAR(ProfileArea(editor.Data()), 800.0, 1e-4);

    // Contradicting or repeated constraints are refused and change nothing.
    const auto before = editor.Data().constraints.size();
    EXPECT_NE(Dimension(editor, {{}, {r.sides[2]}, {}}, 55.0), "");
    EXPECT_NE(editor.ConstrainSelection(SketchConstraintKind::Parallel, {{}, {r.sides[0], r.sides[2]}, {}}), "");
    EXPECT_EQ(editor.Data().constraints.size(), before);
    EXPECT_NEAR(Length(editor, r.sides[2]), 40.0, 1e-6);

    // Changing the value of a dimension later works too, and can be undone.
    const int width = editor.Data().constraints[before - 2].id;
    EXPECT_EQ(editor.SetDimension(width, 50.0), "");
    EXPECT_NEAR(Length(editor, r.sides[2]), 50.0, 1e-6);
    editor.Undo();
    EXPECT_NEAR(Length(editor, r.sides[2]), 40.0, 1e-6);
    editor.Redo();
    EXPECT_NEAR(Length(editor, r.sides[2]), 50.0, 1e-6);
}

TEST(SketchEditorTest, EveryConstraintHoldsAfterSolving) {
    SketchEditor editor;
    const int a = DrawLine(editor, {0, 0}, {30, 2});
    const int b = DrawLine(editor, {0, 10}, {28, 15});
    ASSERT_EQ(editor.ConstrainSelection(SketchConstraintKind::Parallel, {{}, {a, b}, {}}), "");
    const auto cross = [&] {
        const auto p = PointsOf(editor, a);
        const auto q = PointsOf(editor, b);
        return (p[1].u - p[0].u) * (q[1].v - q[0].v) - (p[1].v - p[0].v) * (q[1].u - q[0].u);
    };
    EXPECT_NEAR(cross(), 0.0, 1e-4);
    ASSERT_EQ(editor.ConstrainSelection(SketchConstraintKind::Equal, {{}, {a, b}, {}}), "");
    EXPECT_NEAR(Length(editor, a), Length(editor, b), 1e-5);

    const auto gap = [&] {
        const auto p = PointsOf(editor, a);
        const auto q = PointsOf(editor, b);
        return std::abs((p[1].u - p[0].u) * (q[0].v - p[0].v) - (p[1].v - p[0].v) * (q[0].u - p[0].u)) /
               Length(editor, a);
    };
    const bool above = PointsOf(editor, b)[0].v > PointsOf(editor, a)[0].v;
    ASSERT_EQ(Dimension(editor, {{}, {b, a}, {}}, 25.0), "");
    EXPECT_NEAR(gap(), 25.0, 1e-5);
    EXPECT_EQ(PointsOf(editor, b)[0].v > PointsOf(editor, a)[0].v, above) << "the line jumped to the other side";

    const int c = DrawLine(editor, {60, 0}, {70, 30});
    ASSERT_EQ(editor.ConstrainSelection(SketchConstraintKind::Perpendicular, {{}, {a, c}, {}}), "");
    const auto p = PointsOf(editor, a);
    const auto q = PointsOf(editor, c);
    EXPECT_NEAR((p[1].u - p[0].u) * (q[1].u - q[0].u) + (p[1].v - p[0].v) * (q[1].v - q[0].v), 0.0, 1e-4);

    const int d = DrawLine(editor, {100, 0}, {130, 0});
    const int e = DrawLine(editor, {100, 5}, {130, 20});
    ASSERT_EQ(Dimension(editor, {{}, {d, e}, {}}, 45.0), "");
    EXPECT_NEAR(editor.DimensionOf({{}, {d, e}, {}})->constraint.value, 45.0, 1e-5);

    const int round = DrawCircle(editor, {200, 0}, 7.0);
    const int small = DrawCircle(editor, {203, 1}, 3.0);
    ASSERT_EQ(editor.ConstrainSelection(SketchConstraintKind::Concentric, {{}, {round, small}, {}}), "");
    EXPECT_NEAR(PointsOf(editor, round)[0].u, PointsOf(editor, small)[0].u, 1e-6);
    ASSERT_EQ(Dimension(editor, {{}, {round}, {}}, 20.0), "");
    EXPECT_NEAR(Radius(editor, round), 10.0, 1e-6);
}

TEST(SketchEditorTest, TangentFollowsTheRadius) {
    SketchEditor editor;
    const int line = DrawLine(editor, {-20, 0}, {20, 0});
    const int circle = DrawCircle(editor, {0, 9}, 5.0);
    ASSERT_EQ(editor.ConstrainSelection(SketchConstraintKind::Tangent, {{}, {line, circle}, {}}), "");
    const auto gap = [&] {
        const auto p = PointsOf(editor, line);
        const Vec2 c = PointsOf(editor, circle)[0];
        return std::abs((p[1].u - p[0].u) * (c.v - p[0].v) - (p[1].v - p[0].v) * (c.u - p[0].u)) /
               Length(editor, line);
    };
    EXPECT_NEAR(gap(), Radius(editor, circle), 1e-5);
    ASSERT_EQ(Dimension(editor, {{}, {circle}, {}}, 16.0), "");
    EXPECT_NEAR(gap(), 8.0, 1e-5);

    const int other = DrawCircle(editor, {30, 9}, 6.0);
    ASSERT_EQ(editor.ConstrainSelection(SketchConstraintKind::Tangent, {{}, {circle, other}, {}}), "");
    const Vec2 a = PointsOf(editor, circle)[0];
    const Vec2 b = PointsOf(editor, other)[0];
    EXPECT_NEAR(std::hypot(a.u - b.u, a.v - b.v), Radius(editor, circle) + Radius(editor, other), 1e-5);
}

TEST(SketchEditorTest, SymmetricLinesMirrorEachOther) {
    SketchEditor editor;
    const int axis = DrawLine(editor, {0, -10}, {0, 40});
    const int left = DrawLine(editor, {-12, 0}, {-15, 20});
    const int right = DrawLine(editor, {11, 1}, {18, 22});
    ASSERT_EQ(editor.ConstrainSelection(SketchConstraintKind::Vertical, {{}, {axis}, {}}), "");
    ASSERT_EQ(editor.ConstrainSelection(SketchConstraintKind::Symmetric, {{}, {left, right, axis}, {}}), "");
    const double middle = PointsOf(editor, axis)[0].u;
    for (std::size_t i = 0; i < 2; ++i) {
        const Vec2 a = PointsOf(editor, left)[i];
        const Vec2 b = PointsOf(editor, right)[i];
        EXPECT_NEAR(middle - a.u, b.u - middle, 1e-5);
        EXPECT_NEAR(a.v, b.v, 1e-5);
    }
}

TEST(SketchEditorTest, DraggingRespectsTheConstraints) {
    SketchEditor editor;
    const int line = DrawLine(editor, {0, 0}, {10, 0});
    const auto ends = document::FindCurve(editor.Data(), line)->points;
    ASSERT_EQ(editor.ConstrainSelection(SketchConstraintKind::Horizontal, {{}, {line}, {}}), "");
    ASSERT_EQ(Dimension(editor, {{}, {line}, {}}, 10.0), "");
    EXPECT_EQ(editor.MovePoint(ends[1], {25, 5}), "");
    EXPECT_EQ(editor.MovePoint(ends[1], {30, 8}), "");
    editor.EndMove();
    EXPECT_NEAR(Length(editor, line), 10.0, 1e-6);
    EXPECT_NEAR(PointsOf(editor, line)[1].u, 30.0, 0.1);
    editor.Undo(); // One step for the whole drag
    EXPECT_NEAR(PointsOf(editor, line)[1].u, 10.0, 1e-6);
}

TEST(SketchEditorTest, TrimExtendAndSplit) {
    SketchEditor editor;
    const int line = DrawLine(editor, {0, 0}, {30, 0});
    DrawLine(editor, {10, -5}, {10, 5});
    DrawLine(editor, {20, -5}, {20, 5});
    ASSERT_EQ(editor.Trim(line, {15, 0}), "");
    EXPECT_EQ(editor.Data().curves.size(), 4U);
    EXPECT_NEAR(Length(editor, line), 10.0, 1e-6);
    ASSERT_EQ(editor.Extend(line, {9, 0}), "") << "the end moves on to the next line";
    EXPECT_NEAR(Length(editor, line), 20.0, 1e-6);
    ASSERT_EQ(editor.Split(line, {5, 0}), "");
    EXPECT_NEAR(Length(editor, line), 5.0, 1e-6);

    SketchEditor round;
    const int circle = DrawCircle(round, {0, 0}, 10.0);
    const int chord = DrawLine(round, {-20, 0}, {20, 0});
    ASSERT_EQ(round.Trim(circle, {0, -10}), "");
    EXPECT_EQ(document::FindCurve(round.Data(), circle)->kind, SketchCurveKind::Arc);
    ASSERT_EQ(round.Trim(chord, {15, 0}), "");
    ASSERT_EQ(round.Trim(chord, {-15, 0}), "");
    EXPECT_NEAR(ProfileArea(round.Data()), 50.0 * kPi, 1e-3); // The upper half disc
}

TEST(SketchEditorTest, TrimNextToASplineLeavesAClosedProfile) {
    SketchEditor editor;
    int spline = 0;
    ASSERT_EQ(editor.Edit([&]() -> EditError {
        spline = editor.AddSpline({editor.AddPoint({0, 0}), editor.AddPoint({10, 8}), editor.AddPoint({20, 0})});
        return {};
    }), "");
    const int line = DrawLine(editor, {-5, 3}, {25, 3});
    ASSERT_EQ(editor.Trim(line, {-4, 3}), "");
    ASSERT_EQ(editor.Trim(line, {24, 3}), "");
    EXPECT_GT(ProfileArea(editor.Data()), 10.0);
    EXPECT_NE(editor.Trim(spline, {1, 1}), "");
}

TEST(SketchEditorTest, OffsetGrowsAndShrinksClosedShapes) {
    SketchEditor editor;
    const Rect r = DrawRect(editor, {0, 0}, {40, 20});
    ASSERT_EQ(editor.Offset({r.sides[0]}, 5.0), "");
    EXPECT_NEAR(ProfileArea(editor.Data()), 50.0 * 30.0 - 800.0, 1e-3); // A frame
    editor.Undo();
    ASSERT_EQ(editor.Offset({r.sides[0]}, -5.0), "");
    EXPECT_NEAR(ProfileArea(editor.Data()), 800.0 - 30.0 * 10.0, 1e-3);
    editor.Undo();
    EXPECT_NE(editor.Offset({r.sides[0]}, -12.0), "") << "nothing is left at this distance";
}

TEST(SketchEditorTest, TransformPatternAndMirror) {
    SketchEditor editor;
    const int circle = DrawCircle(editor, {10, 0}, 2.0);
    const SketchSelection one{{}, {circle}, {}};
    ASSERT_EQ(editor.PatternCircular(one, {0, 0}, 6, 360.0), "");
    EXPECT_EQ(editor.Data().curves.size(), 6U);
    EXPECT_NEAR(ProfileArea(editor.Data()), 6 * 4.0 * kPi, 1e-3);
    editor.Undo();
    ASSERT_EQ(editor.PatternRectangular(one, 3, 2, 10.0, 15.0), "");
    EXPECT_EQ(editor.Data().curves.size(), 6U);
    editor.Undo();

    ASSERT_EQ(editor.Transform(one, {{5, 6}, {}, 0.0, 1.0}, false), "");
    EXPECT_NEAR(PointsOf(editor, circle)[0].u, 15.0, 1e-9);
    ASSERT_EQ(editor.Transform(one, {{}, {15, 6}, 0.0, 2.0}, false), "");
    EXPECT_NEAR(Radius(editor, circle), 4.0, 1e-9);
    ASSERT_EQ(Dimension(editor, one, 8.0), "");
    ASSERT_EQ(editor.Transform(one, {{0, 30}, {}, 0.0, 1.0}, true), "");
    EXPECT_EQ(editor.Data().curves.size(), 2U);
    EXPECT_EQ(editor.Data().constraints.size(), 2U) << "the copy keeps its diameter";

    // Half an outline that ends on the mirror line becomes one closed loop.
    SketchEditor half;
    const int axis = DrawLine(half, {0, -5}, {0, 25});
    std::vector<int> sides;
    ASSERT_EQ(half.Edit([&]() -> EditError {
        const int a = half.AddPoint({0, 0});
        const int b = half.AddPoint({15, 0});
        const int c = half.AddPoint({10, 20});
        const int d = half.AddPoint({0, 20});
        sides = {half.AddLine(a, b), half.AddLine(b, c), half.AddLine(c, d)};
        return {};
    }), "");
    ASSERT_EQ(half.ToggleConstruction({axis}), "");
    ASSERT_EQ(half.Mirror({{}, {sides[0], sides[1], sides[2], axis}, {}}), "");
    EXPECT_NEAR(ProfileArea(half.Data()), 500.0, 1e-3);
    const int corner = document::FindCurve(half.Data(), sides[0])->points[1];
    ASSERT_EQ(half.MovePoint(corner, {20, 0}), "");
    const auto& all = half.Data().constraints;
    const auto pair = std::find_if(all.begin(), all.end(), [&](const auto& c) {
        return c.kind == SketchConstraintKind::Symmetric && c.points[0] == corner;
    });
    ASSERT_NE(pair, all.end());
    const Vec2 right = document::FindPoint(half.Data(), corner)->at;
    const Vec2 left = document::FindPoint(half.Data(), pair->points[1])->at;
    const Vec2 foot = PointsOf(half, axis)[0];
    const Vec2 head = PointsOf(half, axis)[1];
    const Vec2 middle{0.5 * (left.u + right.u), 0.5 * (left.v + right.v)};
    EXPECT_GT(right.u - left.u, 32.0);
    EXPECT_NEAR((head.u - foot.u) * (middle.v - foot.v) - (head.v - foot.v) * (middle.u - foot.u), 0.0, 1e-3)
        << "the mirrored side follows";
}

TEST(SketchProfileTest, HolesIslandsAndOverlaps) {
    SketchEditor editor;
    DrawRect(editor, {0, 0}, {40, 40});
    DrawCircle(editor, {20, 20}, 10.0);
    DrawCircle(editor, {20, 20}, 5.0);
    DrawLine(editor, {60, 0}, {80, 0}); // A loose line changes nothing.
    EXPECT_NEAR(ProfileArea(editor.Data()), 1600.0 - 100.0 * kPi + 25.0 * kPi, 1e-3);

    SketchEditor overlapping;
    DrawRect(overlapping, {0, 0}, {20, 20});
    DrawRect(overlapping, {10, 10}, {30, 30});
    EXPECT_NEAR(ProfileArea(overlapping.Data()), 700.0, 1e-3);

    SketchEditor open;
    DrawLine(open, {0, 0}, {10, 0});
    DrawLine(open, {10, 0}, {10, 10});
    EXPECT_FALSE(kernel::MakeProfileFaces(document::ProfileOf(open.Data()), kXY));
}

TEST(SketchEditorTest, ShapesKeepTheirFormWhenTheyChange) {
    SketchEditor polygon;
    ASSERT_EQ(polygon.AddPolygon({5, 5}, {15, 5}, 6), "");
    EXPECT_NEAR(ProfileArea(polygon.Data()), 1.5 * std::sqrt(3.0) * 100, 1e-3);
    const int circle = polygon.Data().curves.front().id;
    ASSERT_EQ(Dimension(polygon, {{}, {circle}, {}}, 30.0), "");
    EXPECT_NEAR(ProfileArea(polygon.Data()), 1.5 * std::sqrt(3.0) * 225, 1e-2);
    EXPECT_NE(polygon.AddPolygon({0, 0}, {1, 0}, 2), "");

    SketchEditor slot;
    ASSERT_EQ(slot.AddSlot({0, 0}, {30, 10}, 4), "");
    const double length = std::hypot(30.0, 10.0);
    EXPECT_NEAR(ProfileArea(slot.Data()), 8 * length + 16 * kPi, 1e-3);
    ASSERT_EQ(Dimension(slot, {{}, {slot.Data().curves[1].id}, {}}, 3.0), ""); // An arc has a radius.
    EXPECT_NEAR(ProfileArea(slot.Data()), 6 * length + 9 * kPi, 1e-2);

    SketchEditor arc;
    ASSERT_EQ(arc.AddArcThrough({10, 0}, {0, 10}, {-10, 0}), "");
    ASSERT_EQ(arc.AddArcThrough({-10, 0}, {0, 10}, {10, 0}), "");
    for (const auto& c : arc.Data().curves) {
        const auto p = PointsOf(arc, c.id);
        EXPECT_NEAR(std::hypot(p[0].u, p[0].v), 0.0, 1e-9);
        EXPECT_NEAR(p[1].u, 10.0, 1e-9) << "both run over the top";
    }
    EXPECT_NE(arc.AddArcThrough({0, 0}, {1, 1}, {2, 2}), "");
}

TEST(SketchEditorTest, CornersAreRoundedAndCut) {
    SketchEditor editor;
    const Rect r = DrawRect(editor, {0, 0}, {40, 20});
    ASSERT_EQ(editor.FilletCorner(r.corners[0], 5), "");
    EXPECT_NEAR(ProfileArea(editor.Data()), 800 - (1 - kPi / 4) * 25, 1e-3);
    ASSERT_EQ(editor.FilletCorner(r.corners[2], 5), "");
    ASSERT_EQ(editor.ChamferCorner(r.corners[1], 4), "");
    EXPECT_NEAR(ProfileArea(editor.Data()), 800 - 2 * (1 - kPi / 4) * 25 - 8, 1e-3);
    EXPECT_NE(editor.FilletCorner(r.corners[3], 30), "");
    EXPECT_NE(editor.FilletCorner(r.corners[0], 1), "") << "that corner is gone";
}

TEST(SketchEditorTest, ACutCornerKeepsItsDimensions) {
    SketchEditor editor;
    int p[4] = {};
    ASSERT_EQ(editor.Edit([&]() -> EditError {
        const Vec2 at[4] = {{0, 0}, {40, 0}, {40, 20}, {0, 20}};
        for (int i = 0; i < 4; ++i) {
            p[i] = editor.AddPoint(at[i]);
        }
        for (int i = 0; i < 4; ++i) {
            const int line = editor.AddLine(p[i], p[(i + 1) % 4]);
            editor.TryConstrain({0, i % 2 == 0 ? SketchConstraintKind::Horizontal : SketchConstraintKind::Vertical,
                                 {}, {line}, 0.0, false});
        }
        return editor.Constrain({0, SketchConstraintKind::Distance, {p[0], p[1]}, {}, 40.0, false});
    }), "");
    ASSERT_EQ(editor.FilletCorner(p[0], 5), "");
    ASSERT_EQ(editor.ChamferCorner(p[1], 2), "");
    const auto& all = editor.Data().constraints;
    const auto width = std::find_if(all.begin(), all.end(), [](const auto& c) { return c.kind == SketchConstraintKind::Distance; });
    ASSERT_NE(width, all.end());
    EXPECT_TRUE(document::LoosePointsOf(editor.Data()).empty()); // The old corners are no places for holes.
    ASSERT_EQ(editor.SetDimension(width->id, 60), "");
    double left = 1e9;
    double right = -1e9;
    for (const auto& c : editor.Data().curves) {
        for (const auto& at : kernel::SampleCurve(document::GeometryOf(editor.Data(), c))) {
            left = std::min(left, at.u);
            right = std::max(right, at.u);
        }
    }
    EXPECT_NEAR(right - left, 60, 1e-4);
    EXPECT_TRUE(document::IsClosedProfile(editor.Data()));
}

TEST(SketchEditorTest, KnowsWhetherTheProfileIsClosed) {
    SketchEditor editor;
    EXPECT_FALSE(document::IsClosedProfile(editor.Data()));
    ASSERT_EQ(editor.AddSlot({0, 0}, {20, 0}, 5), ""); // The line through its middle is construction.
    EXPECT_TRUE(document::IsClosedProfile(editor.Data()));
    ASSERT_EQ(editor.AddArcThrough({50, 0}, {55, 5}, {60, 0}), "");
    EXPECT_FALSE(document::IsClosedProfile(editor.Data()));
    editor.Undo();
    ASSERT_EQ(editor.Edit([&]() -> EditError {
        editor.AddCircle(editor.AddPoint({50, 0}), 4);
        return {};
    }), "");
    EXPECT_TRUE(document::IsClosedProfile(editor.Data()));
}

TEST(SketchEditorTest, EllipsesAndTextsAreProfiles) {
    SketchEditor editor;
    int center = 0;
    ASSERT_EQ(editor.Edit([&]() -> EditError {
        center = editor.AddPoint({0, 0});
        editor.AddEllipse(center, editor.AddPoint({3, 4}), 8);
        return {};
    }), "");
    EXPECT_NEAR(ProfileArea(editor.Data()), kPi * 5 * 8, 1e-3);
    ASSERT_EQ(editor.MovePoint(center, {20, 0}), "");
    EXPECT_NEAR(ProfileArea(editor.Data()), kPi * 5 * 8, 1e-3);

    // A square letter with a square hole, 10 high.
    document::SketchText text;
    text.text = "o";
    text.font = "Test";
    const auto square = [&](double a, double b) {
        const std::vector<Vec2> p{{a, a}, {b, a}, {b, b}, {a, b}};
        for (std::size_t i = 0; i < 4; ++i) {
            text.outlines.push_back({kernel::SketchCurveKind::Line, {p[i], p[(i + 1) % 4]}, 0.0});
        }
    };
    square(0, 10);
    square(3, 7);
    SketchEditor letters;
    ASSERT_EQ(letters.Edit([&]() -> EditError {
        text.anchor = letters.AddPoint({100, 0});
        return letters.SetText(text);
    }), "");
    EXPECT_NEAR(ProfileArea(letters.Data()), 84, 1e-4);
    EXPECT_TRUE(document::LoosePointsOf(letters.Data()).empty());
    ASSERT_EQ(letters.Transform({{text.anchor}, {}, {}}, {{0, 5}, {100, 0}, 30, 2}, true), "");
    ASSERT_EQ(letters.Data().texts.size(), 2U);
    EXPECT_NEAR(letters.Data().texts[1].height, 20, 1e-9);
    ASSERT_EQ(letters.Remove({{text.anchor}, {}, {}}), "");
    EXPECT_NEAR(ProfileArea(letters.Data()), 4 * 84, 1e-3);
    EXPECT_EQ(document::CheckSketch(letters.Data()), "");
    ASSERT_EQ(letters.RemoveText(letters.Data().texts[0].id), "");
    EXPECT_TRUE(letters.Data().points.empty());
}

class SketchFeatureTest : public ::testing::Test {
protected:
    std::string AddSketch(const SketchData& data, const std::string& body = {}, const std::string& face = {}) {
        FeatureNode f;
        f.type = FeatureType::Sketch;
        f.targetBodyId = body;
        f.targetFaceId = face;
        f.sketch = std::make_shared<const SketchData>(data);
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        return result.ok ? result.affectedFeatureIds.at(0) : std::string();
    }

    document::CommandResult Extrude(const std::string& sketch, double distance, document::ExtrudeSide side,
                                    const std::string& body = {},
                                    kernel::BooleanOp op = kernel::BooleanOp::Fuse) {
        FeatureNode f;
        f.type = FeatureType::ExtrudeSketch;
        f.referenceFeatureId = sketch;
        f.targetBodyId = body;
        f.booleanOp = op;
        f.parameters = {{document::param::kDistance, distance},
                        {document::param::kSide, static_cast<double>(side)}};
        return session.AddFeature(f);
    }

    std::string TopFace(const std::string& body) const {
        for (const auto& f : session.ListFaces(body)) {
            if (f.info.normal.z > 0.999) {
                return f.id;
            }
        }
        return {};
    }

    static SketchData RectSketch(Vec2 low, Vec2 high) {
        SketchEditor editor;
        DrawRect(editor, low, high);
        return editor.Data();
    }

    document::DocumentSession session;
};

TEST_F(SketchFeatureTest, ExtrudeMakesJoinsAndCutsBodies) {
    const auto base = AddSketch(RectSketch({0, 0}, {40, 30}));
    const auto made = Extrude(base, 10.0, document::ExtrudeSide::AlongNormal);
    ASSERT_TRUE(made.ok) << made.error;
    const std::string body = made.affectedBodyIds.at(0);
    EXPECT_NEAR(session.GetBodyVolume(body).value, 12000.0, 1e-3);

    SketchEditor circle;
    DrawCircle(circle, {20, 15}, 5.0);
    const auto onTop = AddSketch(circle.Data(), body, TopFace(body));
    const auto wrongWay = Extrude(onTop, 5.0, document::ExtrudeSide::AlongNormal, body, kernel::BooleanOp::Cut);
    EXPECT_FALSE(wrongWay.ok) << "a cut into the air must not report success";
    const auto pocket = Extrude(onTop, 5.0, document::ExtrudeSide::AgainstNormal, body, kernel::BooleanOp::Cut);
    ASSERT_TRUE(pocket.ok) << pocket.error;
    EXPECT_NEAR(session.GetBodyVolume(body).value, 12000.0 - 125.0 * kPi, 1e-2);
    const auto boss = Extrude(AddSketch(RectSketch({0, 0}, {5, 5}), body, TopFace(body)), 4.0,
                              document::ExtrudeSide::AlongNormal, body);
    ASSERT_TRUE(boss.ok) << boss.error;
    EXPECT_NEAR(session.GetBodyVolume(body).value, 12100.0 - 125.0 * kPi, 1e-2);
    EXPECT_EQ(session.ListBodies().size(), 1U);
}

TEST_F(SketchFeatureTest, ChangingTheSketchRebuildsTheBody) {
    const auto base = AddSketch(RectSketch({0, 0}, {40, 30}));
    const auto body = Extrude(base, 10.0, document::ExtrudeSide::BothSides).affectedBodyIds.at(0);
    EXPECT_NEAR(session.GetBodyBoundingBox(body).value.min.z, -5.0, 1e-6);
    ASSERT_TRUE(session.SetSketch(base, RectSketch({0, 0}, {50, 30})).ok);
    EXPECT_NEAR(session.GetBodyVolume(body).value, 15000.0, 1e-3);

    SketchData open = RectSketch({0, 0}, {50, 30});
    open.curves.pop_back();
    EXPECT_FALSE(session.SetSketch(base, open).ok);
    EXPECT_NEAR(session.GetBodyVolume(body).value, 15000.0, 1e-3);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(session.GetBodyVolume(body).value, 12000.0, 1e-3);
}

TEST_F(SketchFeatureTest, ASketchFollowsItsFace) {
    const auto body = Extrude(AddSketch(RectSketch({0, 0}, {40, 30})), 10.0,
                              document::ExtrudeSide::AlongNormal).affectedBodyIds.at(0);
    const auto boss = AddSketch(RectSketch({5, 5}, {10, 10}), body, TopFace(body));
    ASSERT_TRUE(Extrude(boss, 4.0, document::ExtrudeSide::AlongNormal, body).ok);
    const auto features = session.ListFeatures();
    const auto first = std::find_if(features.begin(), features.end(),
                                    [](const auto& f) { return f.type == FeatureType::ExtrudeSketch; });
    ASSERT_TRUE(session.SetParameter(first->id, document::param::kDistance, 25.0).ok);
    EXPECT_NEAR(session.GetBodyBoundingBox(body).value.max.z, 29.0, 1e-6);
    EXPECT_NEAR(session.GetBodyVolume(body).value, 30000.0 + 100.0, 1e-3);
}

TEST_F(SketchFeatureTest, RevolveUsesALineOfTheSketch) {
    SketchEditor editor;
    DrawRect(editor, {10, 0}, {15, 20});
    const int axis = DrawLine(editor, {0, 0}, {0, 20});
    ASSERT_EQ(editor.ToggleConstruction({axis}), "");
    FeatureNode f;
    f.type = FeatureType::RevolveSketch;
    f.referenceFeatureId = AddSketch(editor.Data());
    f.parameters = {{document::param::kAngleDeg, 180.0}, {document::param::kAxisLine, axis}};
    const auto half = session.AddFeature(f);
    ASSERT_TRUE(half.ok) << half.error;
    EXPECT_NEAR(session.GetBodyVolume(half.affectedBodyIds.at(0)).value, 0.5 * kPi * (225.0 - 100.0) * 20.0, 1e-2);

    f.referenceFeatureId = AddSketch(RectSketch({-5, 0}, {5, 10}));
    f.parameters[document::param::kAxisLine] = document::kSketchAxisV;
    EXPECT_FALSE(session.AddFeature(f).ok) << "the axis runs through the profile";
}

TEST_F(SketchFeatureTest, SavedSketchesKeepTheirConstraints) {
    SketchEditor editor;
    const Rect r = DrawRect(editor, {0, 0}, {33, 17});
    ASSERT_EQ(editor.ConstrainSelection(SketchConstraintKind::Horizontal, {{}, {r.sides[0]}, {}}), "");
    ASSERT_EQ(Dimension(editor, {{}, {r.sides[0]}, {}}, 40.0), "");
    const auto id = AddSketch(editor.Data());
    ASSERT_TRUE(Extrude(id, 10.0, document::ExtrudeSide::AlongNormal).ok);

    const auto text = document::SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto parsed = document::ParseDocument(text.value);
    ASSERT_TRUE(parsed) << parsed.error;
    document::DocumentSession other;
    const auto loaded = other.LoadState(parsed.value);
    ASSERT_TRUE(loaded.ok) << loaded.error;
    SketchEditor again(*other.GetFeature(id)->sketch);
    EXPECT_EQ(again.Data().constraints.size(), 2U);
    EXPECT_EQ(again.Status().dof, editor.Status().dof);

    // A sketch that names a missing point is refused, not followed into nowhere.
    auto damaged = parsed.value;
    auto broken = *damaged.features[0].sketch;
    broken.curves[0].points[0] = 9999;
    damaged.features[0].sketch = std::make_shared<const SketchData>(broken);
    EXPECT_FALSE(other.LoadState(damaged).ok);
}

// The solver can meet both constraints by shrinking a line to a point, which nobody means.
TEST(SketchEditorTest, ParallelAndHorizontalKeepBothLines) {
    for (const bool horizontalFirst : {false, true}) {
        SketchEditor editor;
        int first = 0;
        int second = 0;
        ASSERT_EQ(editor.Edit([&]() -> spark3d::sketch::EditError {
            first = editor.AddLine(editor.AddPoint({-30, 0}), editor.AddPoint({-5, 15}));
            second = editor.AddLine(editor.AddPoint({5, 0}), editor.AddPoint({30, 25}));
            return {};
        }), "");
        const SketchConstraint parallel{0, SketchConstraintKind::Parallel, {}, {first, second}, 0.0, false};
        const SketchConstraint horizontal{0, SketchConstraintKind::Horizontal, {}, {first}, 0.0, false};
        EXPECT_EQ(editor.Constrain(horizontalFirst ? horizontal : parallel), "");
        EXPECT_EQ(editor.Constrain(horizontalFirst ? parallel : horizontal), "");
        EXPECT_EQ(editor.Status().dof, 6);
        for (const int line : {first, second}) {
            const auto ends = spark3d::document::GeometryOf(
                editor.Data(), *spark3d::document::FindCurve(editor.Data(), line)).points;
            EXPECT_NEAR(ends[0].v, ends[1].v, 1.0e-9);
            EXPECT_GT(std::abs(ends[1].u - ends[0].u), 5.0);
        }
    }
}

// --- Areas ---

int AreaAt(const std::vector<document::SketchArea>& areas, Vec2 point) {
    for (std::size_t i = 0; i < areas.size(); ++i) {
        if (kernel::IsInArea(areas[i].face, kXY, point)) {
            return static_cast<int>(i);
        }
    }
    ADD_FAILURE() << "no area at " << point.u << ", " << point.v;
    return 0;
}

const document::SketchArea& At(const std::vector<document::SketchArea>& areas, Vec2 point) {
    return areas.at(static_cast<std::size_t>(AreaAt(areas, point)));
}

TEST(SketchAreaTest, CirclesThatOverlapMakeThreeAreas) {
    SketchEditor editor;
    DrawCircle(editor, {0, 0}, 10);
    DrawCircle(editor, {10, 0}, 10);
    const auto areas = document::AreasOf(editor.Data(), kXY);
    ASSERT_TRUE(areas) << areas.error;
    ASSERT_EQ(areas.value.size(), 3U);
    const double lens = 200.0 * (kPi / 3.0 - std::sqrt(3.0) / 4.0);
    EXPECT_NEAR(At(areas.value, {5, 0}).size, lens, 1.0e-6);
    EXPECT_NEAR(At(areas.value, {-5, 0}).size, 100.0 * kPi - lens, 1.0e-6);
    EXPECT_NEAR(At(areas.value, {15, 0}).size, 100.0 * kPi - lens, 1.0e-6);
    // The same two circles are around each of them, so only the sides differ.
    EXPECT_NE(At(areas.value, {5, 0}).ref.border, At(areas.value, {-5, 0}).ref.border);
    EXPECT_NE(At(areas.value, {15, 0}).ref.border, At(areas.value, {-5, 0}).ref.border);
}

TEST(SketchAreaTest, AreasLieTheRightWayUpOnAnyPlane) {
    SketchEditor editor;
    DrawCircle(editor, {0, 0}, 10);
    const auto front = document::AreasOf(editor.Data(), {{3, 4, 5}, {0, -1, 0}, {1, 0, 0}});
    const auto below = document::AreasOf(editor.Data(), {{3, 4, 5}, {0, 0, -1}, {0, 1, 0}});
    ASSERT_TRUE(front && below);
    EXPECT_EQ(front.value.at(0).ref.border, below.value.at(0).ref.border);
    EXPECT_GT(front.value.at(0).ref.border.at(0), 0); // Inside a circle is on its left.
}

TEST(SketchAreaTest, ARingAndItsHoleAreChosenApart) {
    SketchEditor editor;
    DrawRect(editor, {0, 0}, {40, 20});
    DrawCircle(editor, {10, 10}, 5);
    const auto areas = document::AreasOf(editor.Data(), kXY);
    ASSERT_TRUE(areas) << areas.error;
    ASSERT_EQ(areas.value.size(), 2U);
    const auto size = [&](const std::vector<document::AreaRef>& chosen) {
        const auto faces = document::ProfileFaces(editor.Data(), kXY, chosen);
        EXPECT_TRUE(faces) << faces.error;
        return faces ? kernel::KernelAdapter::ComputeSurfaceArea(faces.value).value : 0.0;
    };
    const auto ring = At(areas.value, {30, 10}).ref;
    const auto hole = At(areas.value, {10, 10}).ref;
    EXPECT_NEAR(size({}), 800.0 - 25.0 * kPi, 1.0e-6);
    EXPECT_NEAR(size({ring}), 800.0 - 25.0 * kPi, 1.0e-6);
    EXPECT_NEAR(size({hole}), 25.0 * kPi, 1.0e-6);
    EXPECT_NEAR(size({ring, hole}), 800.0, 1.0e-6);
    EXPECT_NEAR(size({ring, ring}), 800.0 - 25.0 * kPi, 1.0e-6);
}

TEST(SketchAreaTest, AChosenAreaFollowsItsCurves) {
    SketchEditor editor;
    DrawCircle(editor, {0, 0}, 10);
    DrawCircle(editor, {10, 0}, 10);
    const auto before = document::AreasOf(editor.Data(), kXY);
    ASSERT_TRUE(before);
    const auto lens = At(before.value, {5, 0}).ref;

    // Both circles move so far that the old point lies outside of them.
    SketchData moved = editor.Data();
    for (auto& point : moved.points) {
        point.at.u += 100.0;
    }
    const auto after = document::AreasOf(moved, kXY);
    ASSERT_TRUE(after);
    EXPECT_EQ(document::FindArea(after.value, kXY, lens), AreaAt(after.value, {105, 0}));

    // A line through the area changes what is around it. Then the point decides.
    DrawLine(editor, {3, -20}, {3, 20});
    const auto cut = document::AreasOf(editor.Data(), kXY);
    ASSERT_TRUE(cut);
    EXPECT_EQ(document::FindArea(cut.value, kXY, lens), AreaAt(cut.value, lens.inside));

    EXPECT_EQ(document::FindArea(after.value, kXY, {{500, 500}, {99}}), -1);
    EXPECT_FALSE(document::ProfileFaces(moved, kXY, {{{500, 500}, {99}}}));
}

TEST(SketchAreaTest, AnExtrusionKeepsItsAreasInTheFile) {
    SketchEditor editor;
    DrawRect(editor, {0, 0}, {40, 20});
    DrawCircle(editor, {10, 10}, 5);
    document::DocumentSession session;
    FeatureNode drawn;
    drawn.type = FeatureType::Sketch;
    drawn.sketch = std::make_shared<const SketchData>(editor.Data());
    ASSERT_TRUE(session.AddFeature(drawn).ok);
    const auto areas = document::AreasOf(editor.Data(), kXY);
    ASSERT_TRUE(areas);
    FeatureNode extrude;
    extrude.type = FeatureType::ExtrudeSketch;
    extrude.referenceFeatureId = session.ListFeatures().back().id;
    extrude.parameters[document::param::kDistance] = 10.0;
    extrude.areas = {At(areas.value, {10, 10}).ref};

    const auto preview = session.PreviewFeature(extrude);
    ASSERT_TRUE(preview) << preview.error;
    ASSERT_TRUE(session.AddFeature(extrude).ok);
    const auto volume = [](const document::DocumentSession& of) {
        return kernel::KernelAdapter::ComputeVolume(of.GetBodyShape(of.ListBodies().front().id).value).value;
    };
    EXPECT_NEAR(volume(session), 250.0 * kPi, 1.0e-6);

    const auto text = document::SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto state = document::ParseDocument(text.value);
    ASSERT_TRUE(state) << state.error;
    document::DocumentSession loaded;
    ASSERT_TRUE(loaded.LoadState(state.value).ok);
    EXPECT_EQ(loaded.ListFeatures().back().areas, extrude.areas);
    EXPECT_NEAR(volume(loaded), 250.0 * kPi, 1.0e-6);
}

TEST(SketchAreaTest, APreviewTellsWhatIsAddedAndCut) {
    SketchEditor editor;
    DrawCircle(editor, {10, 10}, 5);
    document::DocumentSession session;
    FeatureNode box;
    box.type = FeatureType::Box;
    box.parameters = {{"dx", 20.0}, {"dy", 20.0}, {"dz", 20.0}};
    ASSERT_TRUE(session.AddFeature(box).ok);
    FeatureNode drawn;
    drawn.type = FeatureType::Sketch;
    drawn.sketch = std::make_shared<const SketchData>(editor.Data());
    ASSERT_TRUE(session.AddFeature(drawn).ok);
    FeatureNode extrude;
    extrude.type = FeatureType::ExtrudeSketch;
    extrude.referenceFeatureId = session.ListFeatures().back().id;
    extrude.targetBodyId = session.ListBodies().front().id;
    extrude.parameters[document::param::kDistance] = 10.0;
    extrude.booleanOp = kernel::BooleanOp::Cut;
    const auto cut = session.PreviewFeature(extrude);
    ASSERT_TRUE(cut) << cut.error;
    ASSERT_EQ(cut.value.changes.size(), 1U);
    EXPECT_EQ(cut.value.changes.front().op, kernel::BooleanOp::Cut);
    EXPECT_NEAR(kernel::KernelAdapter::ComputeVolume(cut.value.changes.front().shape).value, 250.0 * kPi, 1.0e-6);
}

/// A slot of lines and arcs without any constraint, 40 long and 10 wide.
struct FreeSlot {
    FreeSlot() {
        EXPECT_EQ(editor.Edit([&]() -> EditError {
            const std::array<Vec2, 6> at{{{0, 0}, {40, 0}, {40, 10}, {0, 10}, {40, 5}, {0, 5}}};
            for (std::size_t i = 0; i < at.size(); ++i) {
                p[i] = editor.AddPoint(at[i]);
            }
            editor.AddLine(p[0], p[1]);
            editor.AddLine(p[2], p[3]);
            editor.AddArc(p[4], p[1], p[2]);
            editor.AddArc(p[5], p[3], p[0]);
            return {};
        }), "");
    }
    [[nodiscard]] Vec2 At(int i) const { return document::FindPoint(editor.Data(), p[static_cast<std::size_t>(i)])->at; }
    SketchEditor editor;
    std::array<int, 6> p{};
};

TEST(SketchRelationsTest, ADragKeepsWhatTheDrawingShows) {
    FreeSlot slot;
    slot.editor.SetKeepRelations(true);
    const auto before = slot.editor.Data().constraints;
    for (const Vec2 to : {Vec2{45, -2}, Vec2{50, -5}}) {
        ASSERT_EQ(slot.editor.MovePoint(slot.p[1], to), "");
    }
    EXPECT_FALSE(slot.editor.Relations().empty());
    slot.editor.EndMove();
    EXPECT_NEAR(slot.At(1).u, 50, 1e-4);
    EXPECT_NEAR(slot.At(1).v, -5, 1e-4);
    EXPECT_NEAR(slot.At(0).v, slot.At(1).v, 1e-6) << "still level";
    EXPECT_NEAR(slot.At(2).v, slot.At(3).v, 1e-6);
    EXPECT_NEAR(slot.At(4).u, slot.At(1).u, 1e-6) << "still tangent";
    EXPECT_NEAR(slot.At(2).u, slot.At(1).u, 1e-6);
    EXPECT_EQ(slot.editor.Data().constraints.size(), before.size()) << "nothing is stored";
    slot.editor.Undo();
    EXPECT_NEAR(slot.At(1).u, 40, 1e-9) << "one step";
}

TEST(SketchRelationsTest, WithoutItOnlyConstraintsHold) {
    FreeSlot slot;
    ASSERT_EQ(slot.editor.MovePoint(slot.p[1], {50, -5}), "");
    EXPECT_TRUE(slot.editor.Relations().empty());
    EXPECT_GT(std::abs(slot.At(0).v - slot.At(1).v), 1.0);
}

TEST(SketchRelationsTest, ATurnedRectangleStaysOne) {
    SketchEditor editor;
    std::array<int, 4> p{};
    ASSERT_EQ(editor.Edit([&]() -> EditError {
        const std::array<Vec2, 4> at{{{0, 0}, {40, 30}, {25, 50}, {-15, 20}}};
        for (std::size_t i = 0; i < 4; ++i) {
            p[i] = editor.AddPoint(at[i]);
        }
        for (std::size_t i = 0; i < 4; ++i) {
            editor.AddLine(p[i], p[(i + 1) % 4]);
        }
        return {};
    }), "");
    editor.SetKeepRelations(true);
    ASSERT_EQ(editor.MovePoint(p[2], {40, 60}), "");
    EXPECT_EQ(editor.Relations().size(), 3U) << "four square corners need no more";
    const auto at = [&](std::size_t i) { return document::FindPoint(editor.Data(), p[i % 4])->at; };
    for (std::size_t i = 0; i < 4; ++i) {
        const Vec2 a{at(i + 1).u - at(i).u, at(i + 1).v - at(i).v};
        const Vec2 b{at(i + 2).u - at(i + 1).u, at(i + 2).v - at(i + 1).v};
        EXPECT_NEAR(a.u * b.u + a.v * b.v, 0.0, 1e-3);
    }
}

TEST(SketchRelationsTest, LooseEndsAndCirclesStayTogether) {
    SketchEditor editor;
    int end = 0;
    int start = 0;
    int center = 0;
    int other = 0;
    ASSERT_EQ(editor.Edit([&]() -> EditError {
        end = editor.AddPoint({30, 10});
        editor.AddLine(editor.AddPoint({0, 0}), end);
        start = editor.AddPoint({30, 10});
        editor.AddLine(start, editor.AddPoint({50, 45}));
        center = editor.AddPoint({100, 0});
        editor.AddCircle(center, 10);
        other = editor.AddPoint({100, 0});
        editor.AddCircle(other, 4);
        return {};
    }), "");
    editor.SetKeepRelations(true);
    const auto at = [&](int id) { return document::FindPoint(editor.Data(), id)->at; };
    ASSERT_EQ(editor.MovePoint(end, {35, 20}), "");
    editor.EndMove();
    EXPECT_NEAR(at(start).u, 35, 1e-6);
    EXPECT_NEAR(at(start).v, 20, 1e-6);
    ASSERT_EQ(editor.MovePoint(center, {110, 5}), "");
    EXPECT_NEAR(at(other).u, 110, 1e-6);
    EXPECT_NEAR(at(other).v, 5, 1e-6);
}

} // namespace
