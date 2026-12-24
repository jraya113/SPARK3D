#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#ifdef SPARK3D_HAS_SKETCH
#include "spark3d/sketch/sketch_editor.hpp"
#endif

#include <gtest/gtest.h>

#include <map>
#include <memory>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d::document;
using spark3d::kernel::KernelAdapter;
using spark3d::kernel::Vec3;
constexpr double kPi = std::numbers::pi;

class FeatureHistoryTest : public ::testing::Test {
protected:
    std::string Add(FeatureNode f) {
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        return result.affectedFeatureIds.empty() ? std::string() : result.affectedFeatureIds.front();
    }

    std::string AddBox(double dx, double dy, double dz) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.name = "Box";
        f.parameters = {{"dx", dx}, {"dy", dy}, {"dz", dz}};
        return Add(f);
    }

    std::string TopFace() const {
        for (const auto& f : session.ListFaces("body_1")) {
            if (f.info.normal.z > 0.999) {
                return f.id;
            }
        }
        ADD_FAILURE() << "no top face";
        return {};
    }

    FeatureNode Hole(double diameter, double u = 0.0) const {
        FeatureNode f;
        f.type = FeatureType::Hole;
        f.name = "Hole";
        f.targetBodyId = "body_1";
        f.targetFaceId = TopFace();
        f.parameters = {{"diameter", diameter}, {"throughAll", 1}, {"offsetU", u}};
        return f;
    }

    /// A fillet on the rim of the newest hole, which only exists while that hole does.
    FeatureNode RimFillet(const std::string& holeId, double radius) const {
        FeatureNode f;
        f.type = FeatureType::Fillet;
        f.name = "Fillet";
        f.targetBodyId = "body_1";
        f.parameters = {{"radius", radius}};
        for (const auto& e : session.ListEdges("body_1")) {
            if (e.sourceFeatureId == holeId && e.info.closed && e.info.midpoint.z > 9.0 &&
                e.info.curveType == spark3d::kernel::EdgeCurveType::Circle) {
                f.targetEdgeIds = {e.id};
            }
        }
        EXPECT_EQ(f.targetEdgeIds.size(), 1u);
        return f;
    }

    double Volume(const std::string& body = "body_1") const { return session.GetBodyVolume(body).value; }
    FeatureNode Get(const std::string& id) const { return session.GetFeature(id).value(); }
    std::vector<std::string> Order() const {
        std::vector<std::string> ids;
        for (const auto& f : session.ListFeatures()) {
            ids.push_back(f.id);
        }
        return ids;
    }

    DocumentSession session;
};

TEST_F(FeatureHistoryTest, SuppressingTakesDependentsAlongAndBringsThemBack) {
    AddBox(40, 40, 10);
    const auto hole = Add(Hole(8));
    const auto fillet = Add(RimFillet(hole, 1));
    const auto other = Add(Hole(4, 15));
    const double whole = Volume();

    const auto result = session.SetSuppressed(hole, true);
    ASSERT_TRUE(result.ok) << result.error;
    EXPECT_EQ(result.affectedFeatureIds, (std::vector<std::string>{hole, fillet}));
    EXPECT_NEAR(Volume(), 16000.0 - kPi * 4.0 * 10.0, 1.0e-6);
    EXPECT_TRUE(Get(fillet).suppressed);
    EXPECT_EQ(Get(fillet).suppressedWith, hole);
    EXPECT_FALSE(Get(other).suppressed);
    EXPECT_FALSE(session.SetSuppressed(hole, true).ok);
    EXPECT_FALSE(session.SetSuppressed(fillet, false).ok) << "its edge is not there";

    ASSERT_TRUE(session.SetSuppressed(hole, false).ok);
    EXPECT_NEAR(Volume(), whole, 1.0e-6);
    EXPECT_FALSE(Get(fillet).suppressed);
}

/// Where the holes through the top of the box are along X, in the order of their size.
std::vector<double> HolesAlongX(const DocumentSession& session) {
    std::map<double, double> bySize;
    for (const auto& e : session.ListEdges("body_1")) {
        if (e.info.closed && e.info.curveType == spark3d::kernel::EdgeCurveType::Circle && e.info.center.z > 7.0) {
            bySize[e.info.radius] = e.info.center.x;
        }
    }
    std::vector<double> places;
    for (const auto& [radius, x] : bySize) {
        places.push_back(x);
    }
    return places;
}

TEST_F(FeatureHistoryTest, HolesKeepTheirSpacingWhenThePartChangesSize) {
    AddBox(80, 50, 8);
    for (const auto& [diameter, v] : {std::pair{9.0, -14.0}, std::pair{10.0, 16.0}, std::pair{11.0, 28.0}}) {
        auto hole = Hole(diameter);
        hole.parameters["offsetV"] = v;
        Add(hole);
    }
    for (const double length : {80.0, 120.0, 100.0, 80.0}) {
        auto box = Get("feat_1");
        box.parameters["dx"] = length;
        ASSERT_TRUE(session.UpdateFeature(box).ok);
        const auto at = HolesAlongX(session);
        ASSERT_EQ(at.size(), 3u);
        EXPECT_NEAR(at[0], 0.5 * length - 14.0, 1.0e-6) << length;
        EXPECT_NEAR(at[1], 0.5 * length + 16.0, 1.0e-6) << length;
        EXPECT_NEAR(at[2], 0.5 * length + 28.0, 1.0e-6) << length;
    }
}

TEST_F(FeatureHistoryTest, ASlotKeepsItsDistanceFromAHoleWhenThePartChangesSize) {
    AddBox(80, 50, 8);
    auto hole = Hole(12);
    hole.parameters["offsetV"] = -20.0;
    Add(hole);
    auto slot = Hole(0);
    slot.type = FeatureType::Slot;
    slot.name = "Slot";
    slot.parameters = {{"length", 10}, {"width", 6}, {"throughAll", 1}, {"offsetV", 15}};
    Add(slot);
    for (const double length : {80.0, 120.0}) {
        auto box = Get("feat_1");
        box.parameters["dx"] = length;
        ASSERT_TRUE(session.UpdateFeature(box).ok);
        int ends = 0;
        for (const auto& e : session.ListEdges("body_1")) {
            if (!e.info.closed && e.info.curveType == spark3d::kernel::EdgeCurveType::Circle && e.info.center.z > 7.0) {
                ++ends;
                EXPECT_NEAR(e.info.center.x, 0.5 * length + 15.0, 1.0e-6) << length;
            }
        }
        EXPECT_EQ(ends, 2);
    }
}

TEST_F(FeatureHistoryTest, HolesOfOlderDocumentsStayWhereTheyWere) {
    AddBox(80, 50, 8);
    for (const auto& [diameter, v] : {std::pair{9.0, -14.0}, std::pair{10.0, 20.0}}) {
        auto hole = Hole(diameter);
        hole.parameters["offsetV"] = v;
        Add(hole);
    }
    auto text = SerializeDocument(session.ExportState()).value;
    const std::string now = "\"version\": 2";
    ASSERT_NE(text.find(now), std::string::npos);
    text.replace(text.find(now), now.size(), "\"version\": 1");

    // The first hole moved the center of the area that was left, and the second one counted from there.
    const double gone = kPi * 4.5 * 4.5;
    const double second = 40.0 + 14.0 * gone / (80.0 * 50.0 - gone) + 20.0;
    for (int saves = 0; saves < 2; ++saves) {
        const auto state = ParseDocument(text);
        ASSERT_TRUE(state.ok) << state.error;
        DocumentSession opened;
        ASSERT_TRUE(opened.LoadState(state.value).ok);
        const auto at = HolesAlongX(opened);
        ASSERT_EQ(at.size(), 2u);
        EXPECT_NEAR(at[0], 26.0, 1.0e-6);
        EXPECT_NEAR(at[1], second, 1.0e-6);
        text = SerializeDocument(opened.ExportState()).value;
        EXPECT_NE(text.find(now), std::string::npos);
    }
}

TEST_F(FeatureHistoryTest, RemovingCanTakeDependentsAlong) {
    AddBox(40, 40, 10);
    const auto hole = Add(Hole(8));
    const auto fillet = Add(RimFillet(hole, 1));
    const auto other = Add(Hole(4, 15));

    const auto refused = session.RemoveFeature(hole);
    EXPECT_FALSE(refused.ok);
    EXPECT_EQ(refused.failedFeatureIds, std::vector<std::string>{fillet});
    EXPECT_NE(refused.error.find("Fillet"), std::string::npos) << refused.error;

    ASSERT_TRUE(session.RemoveFeature(hole, true).ok);
    EXPECT_EQ(Order(), (std::vector<std::string>{"feat_1", other}));
    EXPECT_NEAR(Volume(), 16000.0 - kPi * 4.0 * 10.0, 1.0e-6);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(Order().size(), 4u);
}

TEST_F(FeatureHistoryTest, SuppressedDependentsCountWhenAFeatureIsRemoved) {
    AddBox(40, 40, 10);
    const auto hole = Add(Hole(8));
    const auto fillet = Add(RimFillet(hole, 1));
    ASSERT_TRUE(session.SetSuppressed(hole, true).ok);
    EXPECT_EQ(session.RemoveFeature(hole).failedFeatureIds, std::vector<std::string>{fillet});
    ASSERT_TRUE(session.RemoveFeature(hole, true).ok);
    EXPECT_EQ(Order(), std::vector<std::string>{"feat_1"});
}

TEST_F(FeatureHistoryTest, FeaturesMoveOnlyWhereTheyStillWork) {
    AddBox(40, 40, 10);
    const auto hole = Add(Hole(8));
    const auto fillet = Add(RimFillet(hole, 1));
    const auto other = Add(Hole(4, 15));
    const double whole = Volume();

    ASSERT_TRUE(session.MoveFeature(other, hole).ok);
    EXPECT_EQ(Order(), (std::vector<std::string>{"feat_1", other, hole, fillet}));
    EXPECT_NEAR(Volume(), whole, 1.0e-6);
    const auto refused = session.MoveFeature(fillet, hole);
    EXPECT_FALSE(refused.ok);
    EXPECT_NE(refused.error.find("cannot move"), std::string::npos) << refused.error;
    EXPECT_FALSE(session.MoveFeature("feat_1", "").ok);
    EXPECT_FALSE(session.MoveFeature(fillet, "").ok) << "it is there already";
    EXPECT_FALSE(session.MoveFeature(hole, fillet).ok) << "it is there already";
    EXPECT_FALSE(session.MoveFeature("nothing", "").ok);
    EXPECT_EQ(Order(), (std::vector<std::string>{"feat_1", other, hole, fillet}));
}

TEST_F(FeatureHistoryTest, NewFeaturesGoInAtTheEndOfPart) {
    AddBox(40, 40, 10);
    const auto first = Add(Hole(8));
    const auto second = Add(Hole(4, 15));

    ASSERT_TRUE(session.MoveEndOfPart(first).ok);
    EXPECT_NEAR(Volume(), 16000.0, 1.0e-6);
    EXPECT_TRUE(Get(first).rolledBack);
    EXPECT_TRUE(Get(second).rolledBack);
    const auto between = Add(Hole(2, -15));
    EXPECT_EQ(Order(), (std::vector<std::string>{"feat_1", between, first, second}));
    EXPECT_NEAR(Volume(), 16000.0 - kPi * 10.0, 1.0e-6);

    ASSERT_TRUE(session.MoveEndOfPart(second).ok);
    EXPECT_NEAR(Volume(), 16000.0 - kPi * (1.0 + 16.0) * 10.0, 1.0e-6);
    ASSERT_TRUE(session.MoveEndOfPart("").ok);
    EXPECT_NEAR(Volume(), 16000.0 - kPi * (1.0 + 16.0 + 4.0) * 10.0, 1.0e-6);
    EXPECT_FALSE(session.MoveEndOfPart("").ok);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_TRUE(Get(second).rolledBack);
}

TEST_F(FeatureHistoryTest, RollingForwardMarksWhatNoLongerFits) {
    AddBox(40, 40, 10);
    const auto hole = Add(Hole(8));
    const auto fillet = Add(RimFillet(hole, 1));
    ASSERT_TRUE(session.MoveEndOfPart(hole).ok);
    // The block gets so small that the hole swallows it.
    auto box = Get("feat_1");
    box.parameters["dx"] = 6.0;
    box.parameters["dy"] = 6.0;
    ASSERT_TRUE(session.UpdateFeature(box).ok);

    const auto forward = session.MoveEndOfPart("");
    ASSERT_TRUE(forward.ok) << forward.error;
    EXPECT_FALSE(forward.failedFeatureIds.empty());
    EXPECT_FALSE(Get(fillet).error.empty());
    EXPECT_FALSE(IsActive(Get(fillet)));

    // The document can still be saved, opened and repaired.
    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text.ok) << text.error;
    DocumentSession reopened;
    const auto loaded = reopened.LoadState(ParseDocument(text.value).value);
    ASSERT_TRUE(loaded.ok) << loaded.error;
    EXPECT_EQ(reopened.GetFeature(fillet)->error, Get(fillet).error);
    box.parameters["dx"] = 40.0;
    box.parameters["dy"] = 40.0;
    ASSERT_TRUE(reopened.UpdateFeature(box).ok);
    EXPECT_TRUE(reopened.GetFeature(fillet)->error.empty());
    EXPECT_LT(reopened.GetBodyVolume("body_1").value, 16000.0 - kPi * 16.0 * 10.0);
}

TEST_F(FeatureHistoryTest, AChangeCanBreakLaterFeaturesOnlyWhenAsked) {
    AddBox(40, 40, 10);
    const auto hole = Add(Hole(4, 15));
    auto box = Get("feat_1");
    box.parameters["dy"] = 20.0; // A hole 15 mm from the center no longer meets the block.
    const auto refused = session.UpdateFeature(box);
    EXPECT_FALSE(refused.ok);
    EXPECT_EQ(refused.failedFeatureIds, std::vector<std::string>{hole});
    EXPECT_NEAR(Volume(), 16000.0 - kPi * 4.0 * 10.0, 1.0e-6);

    const auto kept = session.UpdateFeature(box, LaterFailures::Keep);
    ASSERT_TRUE(kept.ok) << kept.error;
    EXPECT_EQ(kept.failedFeatureIds, std::vector<std::string>{hole});
    EXPECT_NEAR(Volume(), 8000.0, 1.0e-6);
    // Later commands go on, although this feature still fails.
    ASSERT_TRUE(session.SetParameter("feat_1", "dz", 20.0).ok);
    EXPECT_NEAR(Volume(), 16000.0, 1.0e-6);

    box.parameters["dx"] = -1.0;
    EXPECT_FALSE(session.UpdateFeature(box, LaterFailures::Keep).ok) << "the changed feature must work";
}

TEST_F(FeatureHistoryTest, EditingShowsTheModelBeforeTheFeature) {
    AddBox(40, 40, 10);
    const auto hole = Add(Hole(8));
    Add(Hole(4, 15));
    const double whole = Volume();
    const auto content = session.ContentId();

    ASSERT_TRUE(session.BeginFeatureEdit(hole).ok);
    EXPECT_EQ(session.EditedFeatureId(), hole);
    EXPECT_NEAR(Volume(), 16000.0, 1.0e-6);
    auto edited = Get(hole);
    edited.parameters["diameter"] = 10.0;
    const auto preview = session.PreviewFeature(edited);
    ASSERT_TRUE(preview.ok) << preview.error;
    ASSERT_EQ(preview.value.bodies.size(), 1u);
    EXPECT_EQ(preview.value.bodies.front().id, "body_1");
    EXPECT_NEAR(KernelAdapter::ComputeVolume(preview.value.bodies.front().shape).value,
                16000.0 - kPi * 25.0 * 10.0, 1.0e-6);
    EXPECT_NEAR(Volume(), 16000.0, 1.0e-6) << "a preview changes nothing";

    EXPECT_FALSE(session.CanUndo());
    EXPECT_FALSE(session.UpdateFeature(edited).ok);
    EXPECT_FALSE(session.BeginFeatureEdit("feat_1").ok);
    for (const auto& f : session.ExportState().features) {
        EXPECT_FALSE(f.rolledBack) << "saving during an edit must save the whole part";
    }

    session.EndFeatureEdit();
    EXPECT_NEAR(Volume(), whole, 1.0e-6);
    EXPECT_EQ(session.ContentId(), content);
    EXPECT_TRUE(session.CanUndo());
    ASSERT_TRUE(session.UpdateFeature(edited).ok);
    EXPECT_NEAR(Volume(), 16000.0 - kPi * (25.0 + 4.0) * 10.0, 1.0e-6);
}

TEST_F(FeatureHistoryTest, PreviewOfANewFeature) {
    AddBox(40, 40, 10);
    const auto preview = session.PreviewFeature(Hole(8));
    ASSERT_TRUE(preview.ok) << preview.error;
    EXPECT_EQ(preview.value.bodies.size(), 1u);
    EXPECT_EQ(session.ListFeatures().size(), 1u);

    FeatureNode box;
    box.type = FeatureType::Box;
    const auto added = session.PreviewFeature(box);
    ASSERT_TRUE(added.ok) << added.error;
    ASSERT_EQ(added.value.bodies.size(), 1u);
    EXPECT_EQ(added.value.bodies.front().id, "body_2");
    EXPECT_FALSE(session.PreviewFeature(Hole(8, 500)).ok);
    EXPECT_FALSE(session.PreviewFeature(Get("feat_1")).ok) << "it is not being edited";
}

TEST_F(FeatureHistoryTest, FormulasDriveFeatures) {
    ASSERT_TRUE(session.SetGlobalParameter("Width", "40").ok);
    ASSERT_TRUE(session.SetGlobalParameter("Half", "Width / 2").ok);
    FeatureNode box;
    box.type = FeatureType::Box;
    box.parameters = {{"dy", 10.0}, {"dz", 10.0}};
    box.formulas = {{"dx", "width + 2 * Half"}};
    Add(box);
    EXPECT_NEAR(Volume(), 8000.0, 1.0e-6);
    ASSERT_TRUE(session.SetGlobalParameter("Width", "50").ok);
    EXPECT_NEAR(Volume(), 10000.0, 1.0e-6);

    EXPECT_FALSE(session.RemoveGlobalParameter("Half").ok);
    ASSERT_TRUE(session.RenameGlobalParameter("Width", "Breadth").ok);
    EXPECT_EQ(Get("feat_1").formulas.at("dx"), "Breadth + 2 * Half");
    ASSERT_TRUE(session.SetGlobalParameter("Breadth", "20").ok);
    EXPECT_NEAR(Volume(), 4000.0, 1.0e-6);
    EXPECT_FALSE(session.RenameGlobalParameter("Breadth", "Half").ok);

    // A number typed over a formula takes its place.
    ASSERT_TRUE(session.SetParameter("feat_1", "dx", 5.0).ok);
    ASSERT_TRUE(session.SetGlobalParameter("Breadth", "30").ok);
    EXPECT_NEAR(Volume(), 500.0, 1.0e-6);
    EXPECT_TRUE(session.RemoveGlobalParameter("Half").ok);

    box.formulas = {{"dx", "Nothing * 2"}};
    EXPECT_FALSE(session.AddFeature(box).ok);
    EXPECT_NEAR(session.EvaluateFormula("Breadth / 4 + 0.5").value, 8.0, 1.0e-12);
    EXPECT_FALSE(session.EvaluateFormula("1 / 0").ok);
    EXPECT_FALSE(session.EvaluateFormula("").ok);
}

TEST_F(FeatureHistoryTest, HistoryStateIsSaved) {
    ASSERT_TRUE(session.SetGlobalParameter("Bore", "8").ok);
    AddBox(40, 40, 10);
    auto drilled = Hole(1);
    drilled.formulas = {{"diameter", "Bore"}};
    const auto hole = Add(drilled);
    const auto fillet = Add(RimFillet(hole, 1));
    ASSERT_TRUE(session.SetSuppressed(hole, true).ok);
    const auto last = Add(Hole(4, 15));
    ASSERT_TRUE(session.MoveEndOfPart(last).ok);

    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text.ok) << text.error;
    DocumentSession other;
    ASSERT_TRUE(other.LoadState(ParseDocument(text.value).value).ok);
    EXPECT_EQ(other.GetFeature(hole)->formulas, drilled.formulas);
    EXPECT_EQ(other.GetFeature(fillet)->suppressedWith, hole);
    EXPECT_TRUE(other.GetFeature(last)->rolledBack);
    ASSERT_TRUE(other.MoveEndOfPart("").ok);
    ASSERT_TRUE(other.SetSuppressed(hole, false).ok);
    ASSERT_TRUE(other.SetGlobalParameter("Bore", "6").ok);
    EXPECT_FALSE(other.GetFeature(fillet)->suppressed);
}

TEST_F(FeatureHistoryTest, AnEditCanTurnANewBodyIntoAJoin) {
    AddBox(40, 40, 10);
    SketchData square;
    square.points = {{1, {30, 30}}, {2, {50, 30}}, {3, {50, 50}}, {4, {30, 50}}};
    for (int i = 0; i < 4; ++i) {
        square.curves.push_back({5 + i, spark3d::kernel::SketchCurveKind::Line, {1 + i, 1 + (i + 1) % 4}, 0.0, false, false, {}, {}});
    }
    square.nextId = 9;
    FeatureNode sketch;
    sketch.type = FeatureType::Sketch;
    sketch.sketch = std::make_shared<const SketchData>(square);
    FeatureNode extrude;
    extrude.type = FeatureType::ExtrudeSketch;
    extrude.referenceFeatureId = Add(sketch);
    extrude.parameters = {{"distance", 10.0}};
    const auto id = Add(extrude);
    ASSERT_EQ(session.ListBodies().size(), 2u);

    auto joined = Get(id);
    joined.targetBodyId = "body_1";
    ASSERT_TRUE(session.UpdateFeature(joined).ok);
    ASSERT_EQ(session.ListBodies().size(), 1u);
    EXPECT_NEAR(Volume(), 16000.0 + 3000.0, 1.0e-6);

    auto separate = Get(id);
    separate.targetBodyId.clear();
    ASSERT_TRUE(session.UpdateFeature(separate).ok);
    ASSERT_EQ(session.ListBodies().size(), 2u);
    EXPECT_NEAR(Volume(Get(id).outputBodyId), 4000.0, 1.0e-6);
    const auto next = AddBox(1, 1, 1);
    EXPECT_NE(Get(next).outputBodyId, Get(id).outputBodyId);
}

#ifdef SPARK3D_HAS_SKETCH
TEST_F(FeatureHistoryTest, FormulasDriveSketchDimensions) {
    using spark3d::sketch::SketchEditor;
    session.SetSketchSolver(spark3d::sketch::SolveConstraints);
    SketchEditor editor;
    int bottom = 0;
    ASSERT_EQ(editor.Edit([&]() -> std::string {
        const int a = editor.AddPoint({0, 0});
        const int b = editor.AddPoint({20, 0});
        const int c = editor.AddPoint({20, 10});
        const int d = editor.AddPoint({0, 10});
        bottom = editor.AddLine(a, b);
        const int right = editor.AddLine(b, c);
        const int top = editor.AddLine(c, d);
        const int left = editor.AddLine(d, a);
        for (const int line : {bottom, top}) {
            if (auto e = editor.Constrain({0, SketchConstraintKind::Horizontal, {}, {line}}); !e.empty()) {
                return e;
            }
        }
        for (const int line : {left, right}) {
            if (auto e = editor.Constrain({0, SketchConstraintKind::Vertical, {}, {line}}); !e.empty()) {
                return e;
            }
        }
        return editor.Constrain({0, SketchConstraintKind::Distance, {a, b}, {}, 20.0});
    }), "");
    ASSERT_TRUE(session.SetGlobalParameter("Width", "20").ok);
    const int dimension = editor.Data().constraints.back().id;
    ASSERT_EQ(editor.SetDimension(dimension, 40.0, "Width * 2"), "");

    FeatureNode sketch;
    sketch.type = FeatureType::Sketch;
    sketch.sketch = std::make_shared<const SketchData>(editor.Data());
    const auto sketchId = Add(sketch);
    FeatureNode extrude;
    extrude.type = FeatureType::ExtrudeSketch;
    extrude.referenceFeatureId = sketchId;
    extrude.parameters = {{"distance", 5.0}};
    Add(extrude);
    const double before = Volume();
    ASSERT_TRUE(session.SetGlobalParameter("Width", "30").ok);
    EXPECT_NEAR(Volume(), before * 1.5, 1.0e-6);
    EXPECT_FALSE(session.RemoveGlobalParameter("Width").ok);
    EXPECT_FALSE(session.SetGlobalParameter("Width", "0").ok) << "the side would vanish";
    EXPECT_NEAR(Volume(), before * 1.5, 1.0e-6);

    const auto text = SerializeDocument(session.ExportState());
    DocumentSession other;
    other.SetSketchSolver(spark3d::sketch::SolveConstraints);
    ASSERT_TRUE(other.LoadState(ParseDocument(text.value).value).ok);
    ASSERT_TRUE(other.SetGlobalParameter("Width", "10").ok); // The solver outlives loading.
    EXPECT_NEAR(other.GetBodyVolume("body_1").value, before * 0.5, 1.0e-6);
}
#endif

} // namespace
