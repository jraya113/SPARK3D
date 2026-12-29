// The edits of a sketch as steps in the history of the document

#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/sketch/sketch_editor.hpp"
#include "spark3d/sketch/sketch_steps.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

using namespace spark3d;
using document::FeatureNode;
using document::FeatureType;
using document::SketchConstraintKind;
using document::SketchData;
using kernel::Vec2;
using sketch::ChangeBetween;
using sketch::EditError;
using sketch::SketchChange;
using sketch::SketchEditor;

constexpr sketch::StepLimits kPatient{50, 1000.0}; // So that a slow computer changes nothing

class SketchStepsTest : public ::testing::Test {
protected:
    document::DocumentSession session_;

    static void DrawRect(SketchEditor& editor, Vec2 low, Vec2 high) {
        ASSERT_EQ(editor.Edit([&]() -> EditError {
            const int p[] = {editor.AddPoint(low), editor.AddPoint({high.u, low.v}), editor.AddPoint(high), editor.AddPoint({low.u, high.v})};
            for (int i = 0; i < 4; ++i) {
                const int side = editor.AddLine(p[i], p[(i + 1) % 4]);
                editor.TryConstrain({0, i % 2 == 0 ? SketchConstraintKind::Horizontal : SketchConstraintKind::Vertical, {}, {side}});
            }
            return {};
        }), "");
    }

    static void DrawCircle(SketchEditor& editor, Vec2 center, double radius) {
        ASSERT_EQ(editor.Edit([&]() -> EditError {
            editor.AddCircle(editor.AddPoint(center), radius);
            return {};
        }), "");
    }

    static void Dimension(SketchEditor& editor, std::size_t line, double value) {
        const auto points = editor.Data().curves[line].points;
        ASSERT_EQ(editor.Constrain({0, SketchConstraintKind::Distance, points, {}, value}), "");
    }

    static void Set(SketchEditor& editor, double value) {
        ASSERT_EQ(editor.SetDimension(editor.Data().constraints.back().id, value), "");
    }

    /// As when the user finishes a sketch: first in one step, then with its steps.
    int Finish(const SketchEditor& editor, FeatureNode& node, const sketch::StepLimits& limits = kPatient) {
        node.sketch = std::make_shared<const SketchData>(editor.Data());
        const bool isNew = node.id.empty();
        const auto done = isNew ? session_.AddFeature(node) : session_.UpdateFeature(node);
        EXPECT_TRUE(done.ok) << done.error;
        if (isNew) {
            node.id = session_.ListFeatures().back().id;
        }
        const auto steps = sketch::PutStepsInHistory(session_, node.id, editor.Steps(), limits);
        EXPECT_TRUE(steps.ok) << steps.error;
        return steps.value;
    }

    static FeatureNode NewSketch() {
        FeatureNode node;
        node.type = FeatureType::Sketch;
        node.name = "Sketch1";
        return node;
    }

    const SketchData& Saved(const FeatureNode& node) {
        shown_ = session_.GetFeature(node.id);
        return *shown_->sketch;
    }

    static FeatureNode ExtrudeOf(const FeatureNode& sketch, double distance) {
        FeatureNode node;
        node.type = FeatureType::ExtrudeSketch;
        node.referenceFeatureId = sketch.id;
        node.parameters = {{document::param::kDistance, distance}};
        return node;
    }

    double Volume() const {
        double sum = 0.0;
        for (const auto& body : session_.ListBodies()) {
            sum += session_.GetBodyVolume(body.id).value;
        }
        return sum;
    }

    std::string Extrude(const FeatureNode& sketch, double distance) {
        const auto done = session_.AddFeature(ExtrudeOf(sketch, distance));
        EXPECT_TRUE(done.ok) << done.error;
        return session_.ListFeatures().back().id;
    }

    std::optional<FeatureNode> shown_;
};

TEST_F(SketchStepsTest, UndoTakesBackOneEditAfterTheOther) {
    SketchEditor editor;
    DrawRect(editor, {0, 0}, {40, 20});
    Dimension(editor, 0, 50);
    DrawCircle(editor, {10, 10}, 3);
    auto node = NewSketch();
    EXPECT_EQ(Finish(editor, node), 2); // Without the empty sketch and the finished one
    EXPECT_EQ(ChangeBetween(Saved(node), editor.Data()), SketchChange::None);

    ASSERT_TRUE(session_.Undo().ok);
    EXPECT_EQ(Saved(node).curves.size(), 4u);
    EXPECT_TRUE(document::IsDimension(Saved(node).constraints.back().kind));
    ASSERT_TRUE(session_.Undo().ok);
    EXPECT_FALSE(document::IsDimension(Saved(node).constraints.back().kind));
    ASSERT_TRUE(session_.Undo().ok);
    EXPECT_FALSE(session_.GetFeature(node.id));
    EXPECT_FALSE(session_.CanUndo());

    for (int i = 0; i < 3; ++i) {
        ASSERT_TRUE(session_.Redo().ok);
    }
    EXPECT_FALSE(session_.CanRedo());
    EXPECT_EQ(ChangeBetween(Saved(node), editor.Data()), SketchChange::None);
}

TEST_F(SketchStepsTest, WhatWasTakenBackInTheSketchIsNoStep) {
    SketchEditor editor;
    DrawRect(editor, {0, 0}, {40, 20});
    DrawCircle(editor, {10, 10}, 3);
    editor.Undo();
    DrawCircle(editor, {20, 10}, 4);
    auto node = NewSketch();
    EXPECT_EQ(Finish(editor, node), 1);
}

TEST_F(SketchStepsTest, TheSolidFollowsEveryStepOfASketchThatChanges) {
    SketchEditor first;
    DrawRect(first, {0, 0}, {40, 20});
    Dimension(first, 0, 40);
    auto node = NewSketch();
    Finish(first, node);
    Extrude(node, 10);
    EXPECT_NEAR(Volume(), 8000, 1e-3);

    SketchEditor again(Saved(node));
    Set(again, 50);
    Set(again, 60);
    Set(again, 70);
    EXPECT_EQ(Finish(again, node), 2);
    for (const double width : {70.0, 60.0, 50.0, 40.0}) {
        EXPECT_NEAR(Volume(), width * 200, 1e-3);
        ASSERT_TRUE(session_.Undo().ok);
    }
    for (const double width : {40.0, 50.0, 60.0, 70.0}) {
        ASSERT_TRUE(session_.Redo().ok);
        EXPECT_NEAR(Volume(), width * 200, 1e-3);
    }
}

TEST_F(SketchStepsTest, NamesOfFacesAreTheSameAsWithoutSteps) {
    const auto build = [](document::DocumentSession& session, bool withSteps) {
        SketchEditor editor;
        DrawRect(editor, {0, 0}, {40, 20});
        auto node = NewSketch();
        node.sketch = std::make_shared<const SketchData>(editor.Data());
        EXPECT_TRUE(session.AddFeature(node).ok);
        node.id = session.ListFeatures().back().id;
        EXPECT_TRUE(session.AddFeature(ExtrudeOf(node, 10)).ok);
        DrawCircle(editor, {10, 10}, 3);
        DrawCircle(editor, {30, 10}, 3);
        node.sketch = std::make_shared<const SketchData>(editor.Data());
        EXPECT_TRUE(session.UpdateFeature(node).ok);
        if (withSteps) {
            const auto steps = sketch::PutStepsInHistory(session, node.id, {editor.Steps().end() - 2, editor.Steps().end()}, kPatient);
            EXPECT_EQ(steps.value, 1);
        }
        std::vector<std::string> names;
        for (const auto& body : session.ListBodies()) {
            for (const auto& face : session.ListFaces(body.id)) {
                names.push_back(face.id);
            }
        }
        return names;
    };
    document::DocumentSession other;
    const auto plain = build(other, false);
    EXPECT_EQ(plain.size(), 8u);
    EXPECT_EQ(build(session_, true), plain);
}

TEST_F(SketchStepsTest, AStepInWhichALaterFeatureFailsIsPassedThrough) {
    SketchEditor first;
    DrawRect(first, {0, 0}, {40, 20});
    auto node = NewSketch();
    Finish(first, node);
    const auto extrude = Extrude(node, 10);

    // The profile is open for a while.
    SketchEditor again(Saved(node));
    const int side = again.Data().curves[2].id;
    ASSERT_EQ(again.Remove({{}, {side}, {}}), "");
    const int from = again.Data().curves[1].points[1];
    const int to = again.Data().curves[2].points[0];
    ASSERT_EQ(again.Edit([&]() -> EditError {
        again.AddLine(from, to);
        return {};
    }), "");
    Finish(again, node);
    EXPECT_TRUE(session_.GetFeature(extrude)->error.empty());
    EXPECT_NEAR(Volume(), 8000, 1e-3);
    while (session_.CanUndo()) {
        ASSERT_TRUE(session_.Undo().ok);
    }
    EXPECT_TRUE(session_.ListFeatures().empty());
    while (session_.CanRedo()) {
        ASSERT_TRUE(session_.Redo().ok);
    }
    EXPECT_TRUE(session_.GetFeature(extrude)->error.empty());
    EXPECT_NEAR(Volume(), 8000, 1e-3);
}

TEST_F(SketchStepsTest, OnlyTheLastStepsGoInAndOlderWorkCanStillBeUndone) {
    auto before = NewSketch();
    SketchEditor other;
    DrawCircle(other, {0, 0}, 5);
    Finish(other, before);

    SketchEditor editor;
    for (int i = 0; i < 120; ++i) {
        DrawCircle(editor, {10.0 * i, 0}, 3);
    }
    auto node = NewSketch();
    node.name = "Sketch2";
    EXPECT_EQ(Finish(editor, node, {10, 1000.0}), 10);
    for (int i = 0; i < 10; ++i) {
        ASSERT_TRUE(session_.Undo().ok);
        EXPECT_EQ(Saved(node).curves.size(), 119u - static_cast<std::size_t>(i));
    }
    ASSERT_TRUE(session_.Undo().ok);
    EXPECT_FALSE(session_.GetFeature(node.id));
    EXPECT_TRUE(session_.GetFeature(before.id));
    ASSERT_TRUE(session_.Undo().ok);
    EXPECT_FALSE(session_.CanUndo());
}

TEST_F(SketchStepsTest, AFullHistoryDropsItsOldestSteps) {
    for (int i = 0; i < 100; ++i) {
        ASSERT_TRUE(session_.SetGlobalParameter("size", std::to_string(i + 1)).ok);
    }
    SketchEditor editor;
    for (int i = 0; i < 60; ++i) {
        DrawCircle(editor, {10.0 * i, 0}, 3);
    }
    auto node = NewSketch();
    EXPECT_EQ(Finish(editor, node), 50);
    int count = 0;
    while (session_.CanUndo()) {
        ASSERT_TRUE(session_.Undo().ok);
        ++count;
    }
    EXPECT_EQ(count, 100);
    EXPECT_FALSE(session_.GetFeature(node.id));
    while (session_.CanRedo()) {
        ASSERT_TRUE(session_.Redo().ok);
    }
    EXPECT_EQ(Saved(node).curves.size(), 60u);
}

TEST_F(SketchStepsTest, ASlowModelKeepsTheOneStep) {
    SketchEditor editor;
    DrawRect(editor, {0, 0}, {40, 20});
    DrawCircle(editor, {10, 10}, 3);
    auto node = NewSketch();
    EXPECT_EQ(Finish(editor, node, {50, 0.0}), 0);
    EXPECT_EQ(Saved(node).curves.size(), 5u);
    ASSERT_TRUE(session_.Undo().ok);
    EXPECT_FALSE(session_.CanUndo());
}

TEST_F(SketchStepsTest, AStepThatIsKnownToTakeLongLeavesTheHistoryAlone) {
    SketchEditor editor;
    DrawRect(editor, {0, 0}, {40, 20});
    DrawCircle(editor, {10, 10}, 3);
    DrawCircle(editor, {20, 10}, 3);
    auto node = NewSketch();
    node.sketch = std::make_shared<const SketchData>(editor.Data());
    ASSERT_TRUE(session_.AddFeature(node).ok);
    const auto id = session_.ListFeatures().back().id;
    const auto content = session_.ContentId();
    EXPECT_EQ(sketch::PutStepsInHistory(session_, id, editor.Steps(), {50, 0.7, 2.0}).value, 0);
    EXPECT_EQ(session_.ContentId(), content);
    EXPECT_EQ(sketch::PutStepsInHistory(session_, id, editor.Steps(), {50, 0.7, 0.4}).value, 1);
}

TEST_F(SketchStepsTest, TheFileIsTheSameWithAndWithoutSteps) {
    SketchEditor editor;
    DrawRect(editor, {0, 0}, {40, 20});
    Dimension(editor, 0, 50);
    auto node = NewSketch();
    Finish(editor, node);
    const auto withSteps = session_.ListFeatures();
    document::DocumentSession other;
    auto plain = NewSketch();
    plain.sketch = std::make_shared<const SketchData>(editor.Data());
    ASSERT_TRUE(other.AddFeature(plain).ok);
    const auto without = other.ListFeatures();
    ASSERT_EQ(withSteps.size(), without.size());
    EXPECT_EQ(withSteps[0].id, without[0].id);
    EXPECT_EQ(withSteps[0].name, without[0].name);
    EXPECT_EQ(withSteps[0].error, without[0].error);
    EXPECT_EQ(ChangeBetween(*withSteps[0].sketch, *without[0].sketch), SketchChange::None);
}

TEST_F(SketchStepsTest, NothingHappensToOtherFeaturesOrWithoutVersions) {
    EXPECT_EQ(sketch::PutStepsInHistory(session_, "missing", {SketchData{}}).value, 0);
    SketchEditor editor;
    DrawCircle(editor, {0, 0}, 5);
    auto node = NewSketch();
    Finish(editor, node);
    EXPECT_EQ(sketch::PutStepsInHistory(session_, node.id, {}).value, 0);
    EXPECT_TRUE(session_.GetFeature(node.id));
}

TEST(SketchChangeTest, ItTellsWhatAnEditDid) {
    SketchEditor editor;
    const auto change = [&](const auto& edit) {
        const SketchData before = editor.Data();
        edit();
        return ChangeBetween(before, editor.Data());
    };
    int line = 0;
    EXPECT_EQ(change([&] {
        (void)editor.Edit([&]() -> EditError {
            line = editor.AddLine(editor.AddPoint({0, 0}), editor.AddPoint({10, 0}));
            return {};
        });
    }), SketchChange::AddedCurve);
    EXPECT_EQ(change([&] { (void)editor.AddSlot({20, 20}, {30, 20}, 2); }), SketchChange::AddedCurves);
    EXPECT_EQ(change([&] { (void)editor.Constrain({0, SketchConstraintKind::Horizontal, {}, {line}}); }), SketchChange::AddedConstraint);
    const auto ends = document::FindCurve(editor.Data(), line)->points;
    EXPECT_EQ(change([&] { (void)editor.Constrain({0, SketchConstraintKind::Distance, ends, {}, 10.0}); }), SketchChange::AddedDimension);
    const int size = editor.Data().constraints.back().id;
    EXPECT_EQ(change([&] { (void)editor.SetDimension(size, 15); }), SketchChange::ChangedDimension);
    EXPECT_EQ(change([&] { (void)editor.MovePoint(ends[0], {3, 4}); }), SketchChange::Moved);
    EXPECT_EQ(change([&] { (void)editor.ToggleConstruction({line}); }), SketchChange::Other);
    EXPECT_EQ(change([&] { (void)editor.Remove({{}, {}, {size}}); }), SketchChange::RemovedDimension);
    EXPECT_EQ(change([&] { (void)editor.Remove({{}, {line}, {}}); }), SketchChange::Removed);
    EXPECT_EQ(change([&] {
        (void)editor.Edit([&]() -> EditError {
            editor.AddPoint({50, 50});
            return {};
        });
    }), SketchChange::AddedPoint);
    EXPECT_EQ(change([] {}), SketchChange::None);
}

} // namespace
