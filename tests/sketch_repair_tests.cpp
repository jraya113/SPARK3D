// The size of the first dimension, conflicts between constraints, and the check of a profile

#include "spark3d/sketch/profile_check.hpp"
#include "spark3d/sketch/sketch_conflict.hpp"
#include "spark3d/sketch/sketch_editor.hpp"
#include "spark3d/sketch/sketch_first_size.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

using namespace spark3d;
using document::SketchConstraint;
using document::SketchConstraintKind;
using document::SketchData;
using kernel::Vec2;
using sketch::ConflictFix;
using sketch::EditError;
using sketch::ProfileIssueKind;
using sketch::SketchEditor;

int DrawLine(SketchEditor& editor, Vec2 a, Vec2 b) {
    int id = 0;
    EXPECT_EQ(editor.Edit([&]() -> EditError {
        id = editor.AddLine(editor.AddPoint(a), editor.AddPoint(b));
        return {};
    }), "");
    return id;
}

/// Four lines that share their corners, level and upright
std::vector<int> DrawRect(SketchEditor& editor, Vec2 low, Vec2 high) {
    std::vector<int> sides;
    EXPECT_EQ(editor.Edit([&]() -> EditError {
        const int p[] = {editor.AddPoint(low), editor.AddPoint({high.u, low.v}), editor.AddPoint(high), editor.AddPoint({low.u, high.v})};
        for (int i = 0; i < 4; ++i) {
            sides.push_back(editor.AddLine(p[i], p[(i + 1) % 4]));
            editor.TryConstrain({0, i % 2 == 0 ? SketchConstraintKind::Horizontal : SketchConstraintKind::Vertical, {}, {sides.back()}});
        }
        return {};
    }), "");
    return sides;
}

const document::SketchCurve& Curve(const SketchData& sketch, int id) {
    return *document::FindCurve(sketch, id);
}

Vec2 At(const SketchData& sketch, int point) {
    return document::FindPoint(sketch, point)->at;
}

double Length(const SketchData& sketch, int line) {
    const Vec2 a = At(sketch, Curve(sketch, line).points[0]);
    const Vec2 b = At(sketch, Curve(sketch, line).points[1]);
    return std::hypot(b.u - a.u, b.v - a.v);
}

SketchConstraint LengthOf(const SketchData& sketch, int line, double value) {
    return {0, SketchConstraintKind::Distance, Curve(sketch, line).points, {}, value};
}

/// Puts the size on a line as a new dimension, without solving for it.
std::pair<SketchData, int> WithLength(const SketchData& sketch, int line, double value) {
    SketchData out = sketch;
    auto size = LengthOf(sketch, line, value);
    size.id = out.nextId++;
    out.constraints.push_back(size);
    return {out, size.id};
}

// --- The first size ---

TEST(SketchFirstSize, TheWholeSketchGrowsWithItsFirstDimension) {
    SketchEditor editor;
    const auto sides = DrawRect(editor, {10, 20}, {50, 40});
    int circle = 0;
    ASSERT_EQ(editor.Edit([&]() -> EditError {
        circle = editor.AddCircle(editor.AddPoint({30, 30}), 5);
        return {};
    }), "");
    const auto [sketch, size] = WithLength(editor.Data(), sides[0], 400);
    const auto scaled = sketch::ScaledToFirstSize(sketch, size);
    ASSERT_TRUE(scaled);
    EXPECT_NEAR(Length(*scaled, sides[0]), 400, 1e-6);
    EXPECT_NEAR(Length(*scaled, sides[1]), 200, 1e-6);
    EXPECT_NEAR(Curve(*scaled, circle).radius, 50, 1e-6);
    const Vec2 center = At(*scaled, Curve(*scaled, circle).points[0]);
    EXPECT_NEAR(center.u, 300, 1e-6); // Around the origin
    EXPECT_NEAR(center.v, 300, 1e-6);
}

TEST(SketchFirstSize, ItIsOneStepToUndo) {
    SketchEditor editor;
    const auto sides = DrawRect(editor, {0, 0}, {40, 20});
    const auto steps = editor.Steps().size();
    const auto [sketch, size] = WithLength(editor.Data(), sides[0], 10);
    ASSERT_EQ(editor.Replace(*sketch::ScaledToFirstSize(sketch, size)), "");
    EXPECT_NEAR(Length(editor.Data(), sides[1]), 5, 1e-6);
    EXPECT_EQ(editor.Steps().size(), steps + 1);
    editor.Undo();
    EXPECT_NEAR(Length(editor.Data(), sides[1]), 20, 1e-6);
    EXPECT_TRUE(std::none_of(editor.Data().constraints.begin(), editor.Data().constraints.end(),
                             [](const auto& c) { return document::IsDimension(c.kind); }));
}

TEST(SketchFirstSize, ItGrowsAroundTheOnePlaceThatIsHeld) {
    SketchEditor editor;
    const auto sides = DrawRect(editor, {10, 10}, {50, 30});
    const int corner = Curve(editor.Data(), sides[0]).points[0];
    ASSERT_EQ(editor.Constrain({0, SketchConstraintKind::Fixed, {corner}, {}}), "");
    const auto [sketch, size] = WithLength(editor.Data(), sides[0], 80);
    const auto scaled = sketch::ScaledToFirstSize(sketch, size);
    ASSERT_TRUE(scaled);
    EXPECT_NEAR(At(*scaled, corner).u, 10, 1e-6);
    EXPECT_NEAR(At(*scaled, corner).v, 10, 1e-6);
    EXPECT_NEAR(Length(*scaled, sides[1]), 40, 1e-6);
}

TEST(SketchFirstSize, NothingScalesWhenTwoPlacesAreHeld) {
    SketchEditor editor;
    const auto sides = DrawRect(editor, {10, 10}, {50, 30});
    const auto& ends = Curve(editor.Data(), sides[0]).points;
    const int other = Curve(editor.Data(), sides[2]).points[0];
    const int first = ends[0];
    ASSERT_EQ(editor.Constrain({0, SketchConstraintKind::Fixed, {first}, {}}), "");
    ASSERT_EQ(editor.Constrain({0, SketchConstraintKind::Fixed, {other}, {}}), "");
    const int free = DrawLine(editor, {0, 0}, {5, 0});
    const auto [sketch, size] = WithLength(editor.Data(), free, 80);
    EXPECT_FALSE(sketch::ScaledToFirstSize(sketch, size));
}

TEST(SketchFirstSize, OnlyTheFirstDimensionScales) {
    SketchEditor editor;
    const auto sides = DrawRect(editor, {0, 0}, {40, 20});
    ASSERT_EQ(editor.Constrain(LengthOf(editor.Data(), sides[1], 20)), "");
    const auto [second, size] = WithLength(editor.Data(), sides[0], 80);
    EXPECT_FALSE(sketch::ScaledToFirstSize(second, size));
}

TEST(SketchFirstSize, ItLeavesAnglesDrivenSizesAndTheSameSizeAlone) {
    SketchEditor editor;
    const auto sides = DrawRect(editor, {0, 0}, {40, 20});
    auto [same, size] = WithLength(editor.Data(), sides[0], 40);
    EXPECT_FALSE(sketch::ScaledToFirstSize(same, size));
    same.constraints.back().value = 80;
    same.constraints.back().driven = true;
    EXPECT_FALSE(sketch::ScaledToFirstSize(same, size));
    same.constraints.back() = {size, SketchConstraintKind::Angle, {}, {sides[0], sides[1]}, 60};
    EXPECT_FALSE(sketch::ScaledToFirstSize(same, size));
    EXPECT_FALSE(sketch::ScaledToFirstSize(same, 9999));
}

TEST(SketchFirstSize, ProjectedGeometryStaysAndHoldsWhatRefersToIt) {
    SketchEditor editor;
    const int line = DrawLine(editor, {5, 5}, {25, 5});
    const int edge = DrawLine(editor, {0, 30}, {60, 30});
    SketchData data = editor.Data();
    for (auto& c : data.curves) {
        if (c.id == edge) {
            c.fixed = true;
            for (auto& p : data.points) {
                p.fixed = p.fixed || std::find(c.points.begin(), c.points.end(), p.id) != c.points.end();
            }
        }
    }
    const auto [free, size] = WithLength(data, line, 40);
    const auto scaled = sketch::ScaledToFirstSize(free, size);
    ASSERT_TRUE(scaled);
    EXPECT_NEAR(Length(*scaled, line), 40, 1e-6);
    EXPECT_NEAR(Length(*scaled, edge), 60, 1e-12);
    EXPECT_EQ(At(*scaled, Curve(*scaled, edge).points[0]).v, 30);

    data.constraints.push_back({data.nextId++, SketchConstraintKind::Parallel, {}, {line, edge}});
    const auto [tied, tiedSize] = WithLength(data, line, 40);
    EXPECT_FALSE(sketch::ScaledToFirstSize(tied, tiedSize));
}

// --- Conflicts ---

TEST(SketchConflict, ItNamesTheSizesThatContradictEachOther) {
    SketchEditor editor;
    const auto sides = DrawRect(editor, {0, 0}, {40, 20});
    ASSERT_EQ(editor.Constrain(LengthOf(editor.Data(), sides[0], 40)), "");
    const int bottom = editor.Data().constraints.back().id;
    ASSERT_EQ(editor.Constrain(LengthOf(editor.Data(), sides[1], 20)), "");
    const int right = editor.Data().constraints.back().id;
    const auto [sketch, top] = WithLength(editor.Data(), sides[2], 50);
    const auto ids = sketch::FindConflictingConstraints(sketch, top);
    ASSERT_FALSE(ids.empty());
    EXPECT_EQ(ids.front(), top); // The newest first
    EXPECT_NE(std::find(ids.begin(), ids.end(), bottom), ids.end());
    EXPECT_EQ(std::find(ids.begin(), ids.end(), right), ids.end()); // It has no part in it.
    // Without any one of them, the others fit.
    for (const int id : ids) {
        const auto rest = sketch::AfterFix({sketch, ids, top, true}, id, ConflictFix::Remove);
        EXPECT_TRUE(sketch::FindConflictingConstraints(rest).empty()) << id;
    }
}

TEST(SketchConflict, NothingIsWrongWithASketchThatFits) {
    SketchEditor editor;
    const auto sides = DrawRect(editor, {0, 0}, {40, 20});
    ASSERT_EQ(editor.Constrain(LengthOf(editor.Data(), sides[0], 40)), "");
    EXPECT_TRUE(sketch::FindConflictingConstraints(editor.Data()).empty());
    EXPECT_FALSE(sketch::FindConflict(editor));
    EXPECT_FALSE(sketch::FindConflict(SketchEditor{}));
}

TEST(SketchConflict, TheEditorKeepsWhatItRefusedUntilTheNextEditThatWorks) {
    SketchEditor editor;
    const auto sides = DrawRect(editor, {0, 0}, {40, 20});
    ASSERT_EQ(editor.Constrain(LengthOf(editor.Data(), sides[0], 40)), "");
    const auto before = editor.Data().constraints.size();
    ASSERT_NE(editor.Constrain(LengthOf(editor.Data(), sides[2], 50)), "");
    EXPECT_EQ(editor.Data().constraints.size(), before); // The sketch itself stays as it was.
    auto conflict = sketch::FindConflict(editor);
    ASSERT_TRUE(conflict);
    EXPECT_TRUE(conflict->isNew);
    EXPECT_EQ(conflict->cause, conflict->constraints.front());

    DrawLine(editor, {100, 0}, {120, 0});
    EXPECT_FALSE(sketch::FindConflict(editor));
}

TEST(SketchConflict, MakingOneDrivenKeepsTheOtherSize) {
    SketchEditor editor;
    const auto sides = DrawRect(editor, {0, 0}, {40, 20});
    ASSERT_EQ(editor.Constrain(LengthOf(editor.Data(), sides[0], 40)), "");
    const int old = editor.Data().constraints.back().id;
    ASSERT_NE(editor.Constrain(LengthOf(editor.Data(), sides[2], 50)), "");
    const auto conflict = sketch::FindConflict(editor);
    ASSERT_TRUE(conflict);
    ASSERT_EQ(editor.Replace(sketch::AfterFix(*conflict, old, ConflictFix::MakeDriven)), "");
    EXPECT_NEAR(Length(editor.Data(), sides[0]), 50, 1e-6);
    const auto& all = editor.Data().constraints;
    const auto driven = std::find_if(all.begin(), all.end(), [&](const auto& c) { return c.id == old; });
    ASSERT_NE(driven, all.end());
    EXPECT_TRUE(driven->driven);
    EXPECT_NEAR(driven->value, 50, 1e-6); // It shows the new size.
}

TEST(SketchConflict, AChangedSizeIsTheCauseButNotNew) {
    SketchEditor editor;
    const auto sides = DrawRect(editor, {0, 0}, {40, 20});
    ASSERT_EQ(editor.Constrain({0, SketchConstraintKind::Fixed, {Curve(editor.Data(), sides[0]).points[0]}, {}}), "");
    ASSERT_EQ(editor.Constrain(LengthOf(editor.Data(), sides[0], 40)), "");
    const int size = editor.Data().constraints.back().id;
    const int end = Curve(editor.Data(), sides[0]).points[1];
    SketchData held = editor.Data();
    held.constraints.push_back({held.nextId++, SketchConstraintKind::Fixed, {end}, {}});
    SketchEditor stuck(held);
    ASSERT_NE(stuck.SetDimension(size, 60), "");
    const auto conflict = sketch::FindConflict(stuck);
    ASSERT_TRUE(conflict);
    EXPECT_EQ(conflict->cause, size);
    EXPECT_FALSE(conflict->isNew);
}

// --- The profile ---

std::vector<ProfileIssueKind> KindsOf(const std::vector<sketch::ProfileIssue>& issues) {
    std::vector<ProfileIssueKind> out;
    std::transform(issues.begin(), issues.end(), std::back_inserter(out), [](const auto& i) { return i.kind; });
    return out;
}

using Kinds = std::vector<ProfileIssueKind>;

TEST(ProfileCheck, AClosedShapeHasNothingToReport) {
    SketchEditor editor;
    DrawRect(editor, {0, 0}, {40, 20});
    ASSERT_EQ(editor.AddSlot({5, 10}, {15, 10}, 2), "");
    ASSERT_EQ(editor.Edit([&]() -> EditError {
        editor.AddCircle(editor.AddPoint({30, 10}), 5);
        return {};
    }), "");
    EXPECT_TRUE(sketch::CheckProfile(editor.Data(), 0.5).empty());
    EXPECT_TRUE(sketch::CheckProfile({}, 0.5).empty());
}

TEST(ProfileCheck, ItFindsAGapOnceAndClosesIt) {
    SketchEditor editor;
    DrawLine(editor, {0, 0}, {40, 0});
    DrawLine(editor, {40.2, 0.1}, {40, 30});
    DrawLine(editor, {40, 30}, {0, 0});
    const auto issues = sketch::CheckProfile(editor.Data(), 0.5);
    ASSERT_EQ(KindsOf(issues), Kinds{ProfileIssueKind::Gap});
    EXPECT_TRUE(issues[0].CanClose());
    EXPECT_NEAR(std::hypot(issues[0].at.u - issues[0].to.u, issues[0].at.v - issues[0].to.v), std::hypot(0.2, 0.1), 1e-9);

    const auto closed = sketch::CloseGaps(editor.Data(), 0.5);
    EXPECT_EQ(closed.closed, 1);
    EXPECT_EQ(closed.left, 0);
    EXPECT_LE(closed.moved, 0.5);
    EXPECT_GT(closed.moved, 0.0);
    EXPECT_TRUE(sketch::CheckProfile(closed.sketch, 0.5).empty());
    ASSERT_EQ(editor.Replace(closed.sketch), "");
    EXPECT_FALSE(document::ProfileOf(editor.Data()).empty());
}

TEST(ProfileCheck, AGapWiderThanTheLimitCountsAsOpenEnds) {
    SketchEditor editor;
    DrawLine(editor, {0, 0}, {40, 0});
    DrawLine(editor, {40, 2}, {0, 0});
    EXPECT_EQ(KindsOf(sketch::CheckProfile(editor.Data(), 0.5)), (Kinds{ProfileIssueKind::OpenEnd, ProfileIssueKind::OpenEnd}));
    EXPECT_EQ(sketch::CloseGaps(editor.Data(), 0.5).closed, 0);
    EXPECT_EQ(sketch::CloseGaps(editor.Data(), 3.0).closed, 1);
}

TEST(ProfileCheck, AnEndThatAlmostTouchesALineGoesOntoIt) {
    SketchEditor editor;
    const auto sides = DrawRect(editor, {0, 0}, {40, 20});
    const int line = DrawLine(editor, {20, 0}, {20, 19.8});
    const auto issues = sketch::CheckProfile(editor.Data(), 0.5);
    ASSERT_EQ(KindsOf(issues), Kinds{ProfileIssueKind::Gap});
    EXPECT_EQ(issues[0].curves, (std::vector<int>{line, sides[2]}));
    const auto closed = sketch::CloseGaps(editor.Data(), 0.5);
    EXPECT_EQ(closed.closed, 1);
    EXPECT_TRUE(sketch::CheckProfile(closed.sketch, 0.5).empty());
}

TEST(ProfileCheck, AGapThatTheConstraintsHoldOpenStays) {
    SketchEditor editor;
    const int a = DrawLine(editor, {0, 0}, {40, 0});
    const int b = DrawLine(editor, {40.2, 0}, {40, 30});
    for (const int point : {Curve(editor.Data(), a).points[1], Curve(editor.Data(), b).points[0]}) {
        ASSERT_EQ(editor.Constrain({0, SketchConstraintKind::Fixed, {point}, {}}), "");
    }
    const auto closed = sketch::CloseGaps(editor.Data(), 0.5);
    EXPECT_EQ(closed.closed, 0);
    EXPECT_EQ(closed.left, 1);
    EXPECT_EQ(closed.sketch.constraints.size(), editor.Data().constraints.size());
}

TEST(ProfileCheck, ItFindsCurvesThatLieOnEachOther) {
    SketchEditor editor;
    DrawRect(editor, {0, 0}, {40, 20});
    DrawLine(editor, {0, 0}, {40, 0}); // Once more
    EXPECT_EQ(KindsOf(sketch::CheckProfile(editor.Data(), 0.5)), Kinds{ProfileIssueKind::Overlap});

    SketchEditor circles;
    ASSERT_EQ(circles.Edit([&]() -> EditError {
        circles.AddCircle(circles.AddPoint({0, 0}), 5);
        circles.AddCircle(circles.AddPoint({0, 0}), 5);
        circles.AddCircle(circles.AddPoint({0, 0}), 7); // Around them, which is fine
        return {};
    }), "");
    EXPECT_EQ(KindsOf(sketch::CheckProfile(circles.Data(), 0.5)), Kinds{ProfileIssueKind::Overlap});
}

TEST(ProfileCheck, ItFindsCrossingsAndLeavesConstructionLinesOut) {
    SketchEditor editor;
    DrawRect(editor, {0, 0}, {40, 20});
    DrawRect(editor, {30, 10}, {60, 40});
    EXPECT_EQ(KindsOf(sketch::CheckProfile(editor.Data(), 0.5)), (Kinds{ProfileIssueKind::Crossing, ProfileIssueKind::Crossing}));

    SketchEditor helped;
    DrawRect(helped, {0, 0}, {40, 20});
    const int diagonal = DrawLine(helped, {-5, -5}, {50, 30});
    ASSERT_EQ(helped.ToggleConstruction({diagonal}), "");
    EXPECT_TRUE(sketch::CheckProfile(helped.Data(), 0.5).empty());
}

TEST(ProfileCheck, ItFindsASplineThatCrossesItself) {
    SketchEditor editor;
    ASSERT_EQ(editor.Edit([&]() -> EditError {
        const int start = editor.AddPoint({0, 0});
        editor.AddSpline({start, editor.AddPoint({30, 20}), editor.AddPoint({15, 35}), editor.AddPoint({0, 20}), editor.AddPoint({30, 0})});
        editor.AddLine(editor.AddPoint({30, 0}), start);
        return {};
    }), "");
    const auto kinds = KindsOf(sketch::CheckProfile(editor.Data(), 0.5));
    EXPECT_EQ(std::count(kinds.begin(), kinds.end(), ProfileIssueKind::SelfCrossing), 1);
}

} // namespace
