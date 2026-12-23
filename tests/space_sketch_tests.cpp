#include "sketch_model_fixture.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/space_sketch.hpp"
#include "spark3d/kernel/space_curves.hpp"
#include "spark3d/sketch/sketch_editor.hpp"
#include "spark3d/sketch/space_editor.hpp"
#include "spark3d/sketch/space_solver.hpp"

namespace {

using namespace spark3d;
using namespace spark3d::document;
using namespace spark3d::tests;

void ExpectNear(const Vec3& at, const Vec3& wanted) {
    EXPECT_NEAR(at.x, wanted.x, 1e-6);
    EXPECT_NEAR(at.y, wanted.y, 1e-6);
    EXPECT_NEAR(at.z, wanted.z, 1e-6);
}

class SpaceSketchTest : public SketchModelTest {
protected:
    void SetUp() override {
        session.SetSketchSolver(sketch::SolveConstraints, [](SpaceSketch& s) { return sketch::SolveSpaceConstraints(s); });
    }
    /// Straight lines from point to point. The points get the IDs 1, 2, 3 and so on, and then the lines.
    static SpaceSketch Lines(const std::vector<Vec3>& points) {
        SpaceSketch s;
        for (const auto& p : points) {
            s.points.push_back({s.nextId++, p});
        }
        for (std::size_t i = 1; i < points.size(); ++i) {
            s.curves.push_back({s.nextId++, SpaceCurveKind::Line, {static_cast<int>(i), static_cast<int>(i) + 1}});
        }
        return s;
    }
    static FeatureNode Of(SpaceSketch s) {
        FeatureNode f;
        f.type = FeatureType::Sketch3D;
        f.space = std::make_shared<const SpaceSketch>(std::move(s));
        return f;
    }
    static FeatureNode Of(SpaceSource kind, std::map<std::string, double> parameters) {
        FeatureNode f;
        f.type = FeatureType::Sketch3D;
        f.parameters = std::move(parameters);
        f.parameters[param::kKind] = static_cast<double>(kind);
        return f;
    }
    double LengthOf(const std::string& id) {
        const auto f = session.GetFeature(id);
        return f ? kernel::LengthOf(f->curves) : -1.0;
    }
    Vec3 PointOf(const std::string& id, int point) { return FindPoint(*session.GetFeature(id)->space, point)->at; }
    /// A round body along Z.
    std::string Rod(double radius, double height) {
        FeatureNode f = From(FeatureType::ExtrudeSketch, Sketch(Drawing().Circle({0, 0}, radius)));
        f.parameters = {{param::kDistance, height}};
        Add(f);
        return session.ListBodies().back().id;
    }
};

TEST_F(SpaceSketchTest, ABentTubeFollowsLinesInSpace) {
    auto lines = Lines({{0, 0, 0}, {0, 0, 50}, {40, 0, 50}, {40, 30, 50}});
    lines.points[1].bend = lines.points[2].bend = 10;
    const auto path = Add(Of(lines));
    const double length = 120 - 40 + 2 * kPi / 2 * 10;
    EXPECT_NEAR(LengthOf(path), length, 1e-6);

    FeatureNode tube = From(FeatureType::SweepSketch, Sketch(Drawing().Circle({0, 0}, 3)));
    tube.referenceFeatureIds = {path};
    Add(tube);
    EXPECT_NEAR(Volume(session.ListBodies().back().id), kPi * 9 * length, 0.5);
    EXPECT_TRUE(IsSketchUsed(session.ListFeatures(), path));
}

TEST_F(SpaceSketchTest, ConstraintsMoveThePoints) {
    auto s = Lines({{0, 0, 0}, {1, 2, 48}, {37, 3, 52}, {41, 28, 49}});
    s.points[0].fixed = true;
    const auto rule = [&](SpaceRule r, int a, int b = 0, double value = 0.0) { s.constraints.push_back({s.nextId++, r, a, b, value}); };
    rule(SpaceRule::AlongZ, 5);
    rule(SpaceRule::Length, 5, 0, 50);
    rule(SpaceRule::AlongX, 6);
    rule(SpaceRule::EqualLength, 5, 6);
    rule(SpaceRule::Perpendicular, 6, 7);
    rule(SpaceRule::Perpendicular, 5, 7);
    rule(SpaceRule::Length, 7, 0, 25);
    ASSERT_EQ(sketch::SolveSpaceConstraints(s), "");
    ExpectNear(s.points[1].at, {0, 0, 50});
    ExpectNear(s.points[2].at, {50, 0, 50});
    ExpectNear(s.points[3].at, {50, 25, 50});

    // The angle is the one between the lines at their corner.
    auto corner = Lines({{30, 0, 0}, {0, 0, 0}, {20, 0, 25}});
    corner.points[0].fixed = corner.points[1].fixed = true;
    corner.constraints.push_back({corner.nextId++, SpaceRule::Angle, 4, 5, 60});
    ASSERT_EQ(sketch::SolveSpaceConstraints(corner), "");
    EXPECT_NEAR(sketch::MeasuredSize(corner, corner.constraints[0]), 60, 1e-6);
    const auto& tip = corner.points[2].at;
    EXPECT_NEAR(tip.x / std::sqrt(tip.x * tip.x + tip.y * tip.y + tip.z * tip.z), 0.5, 1e-6);

    const auto before = s;
    s.constraints.push_back({s.nextId++, SpaceRule::Length, 6, 0, 10});
    EXPECT_NE(sketch::SolveSpaceConstraints(s), "");
    ExpectNear(s.points[2].at, before.points[2].at);
}

TEST_F(SpaceSketchTest, AFormulaChangesTheLengthAndUndoPutsItBack) {
    ASSERT_TRUE(session.SetGlobalParameter("Rise", "40").ok);
    auto s = Lines({{0, 0, 0}, {0, 0, 40}, {20, 0, 40}});
    s.points[0].fixed = true;
    s.constraints = {{s.nextId++, SpaceRule::AlongZ, 4}, {s.nextId++, SpaceRule::Length, 4, 0, 40, "Rise"}};
    const auto id = Add(Of(s));
    ASSERT_TRUE(session.SetGlobalParameter("Rise", "55").ok);
    EXPECT_NEAR(PointOf(id, 2).z, 55, 1e-6);
    ASSERT_TRUE(session.RenameGlobalParameter("Rise", "Height").ok);
    EXPECT_EQ(session.GetFeature(id)->space->constraints[1].formula, "Height");
    ASSERT_TRUE(session.Undo().ok);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_NEAR(PointOf(id, 2).z, 40, 1e-6);
}

TEST_F(SpaceSketchTest, PointsFollowAnEdgeOfABody) {
    const auto box = Box(40, 30, 20);
    const auto edges = session.ListEdges(box);
    const auto edge = std::find_if(edges.begin(), edges.end(), [](const auto& e) {
        return std::abs(e.info.midpoint.x - 40) < 1e-6 && std::abs(e.info.midpoint.y - 15) < 1e-6 && std::abs(e.info.midpoint.z - 20) < 1e-6;
    });
    ASSERT_NE(edge, edges.end());
    auto s = Lines({{40, 15, 20}, {40, 15, 60}});
    s.points[0].anchor = EdgeAnchor{box, edge->id, 0.5};
    s.constraints = {{s.nextId++, SpaceRule::AlongZ, 3}, {s.nextId++, SpaceRule::Length, 3, 0, 40}};
    const auto id = Add(Of(s));
    auto wide = *session.GetFeature(session.ListFeatures().front().id);
    wide.parameters[param::kDx] = 70;
    ASSERT_TRUE(session.UpdateFeature(wide).ok);
    ExpectNear(PointOf(id, 1), {70, 15, 20});
    ExpectNear(PointOf(id, 2), {70, 15, 60});
}

TEST_F(SpaceSketchTest, SplinesCanCloseAndLeaveALineSmoothly) {
    auto s = Lines({{0, 0, 0}, {0, 0, 30}});
    s.points.push_back({s.nextId++, {20, 10, 60}});
    s.points.push_back({s.nextId++, {50, 0, 60}});
    s.curves.push_back({s.nextId++, SpaceCurveKind::Spline, {2, 4, 5}});
    s.constraints.push_back({s.nextId++, SpaceRule::Tangent, 6, 3});
    const auto id = Add(Of(s));
    const auto lines = kernel::SampleEdges(session.GetFeature(id)->curves);
    ASSERT_EQ(lines.size(), 2U);
    const auto& curve = lines[1].size() > lines[0].size() ? lines[1] : lines[0];
    const bool forward = curve.front().z < curve.back().z - 1;
    const auto& from = forward ? curve[0] : curve[curve.size() - 1];
    const auto& to = forward ? curve[1] : curve[curve.size() - 2];
    EXPECT_GT((to.z - from.z) / std::hypot(to.x - from.x, to.y - from.y, to.z - from.z), 0.99);

    SpaceSketch ring;
    for (const Vec3& p : {Vec3{20, 0, 0}, Vec3{0, 20, 5}, Vec3{-20, 0, 0}, Vec3{0, -20, 5}}) {
        ring.points.push_back({ring.nextId++, p});
    }
    ring.curves.push_back({ring.nextId++, SpaceCurveKind::Spline, {1, 2, 3, 4, 1}});
    FeatureNode patch;
    patch.type = FeatureType::BoundaryPatch;
    patch.referenceFeatureId = Add(Of(ring));
    Add(patch);
    const auto area = kernel::KernelAdapter::ComputeSurfaceArea(session.GetBodyShape(session.ListBodies().back().id).value);
    EXPECT_GT(area.value, kPi * 400);
    EXPECT_LT(area.value, kPi * 400 * 1.15);
}

TEST_F(SpaceSketchTest, HelixesGoAroundAxesAndRoundFaces) {
    const auto expected = [](double radius, double pitch, double turns) { return turns * std::hypot(2 * kPi * radius, pitch); };
    const auto spring = Add(Of(SpaceSource::Helix, {{param::kRadius, 10}, {param::kPitch, 6}, {param::kTurns, 4}}));
    EXPECT_NEAR(LengthOf(spring), expected(10, 6, 4), 1e-3);
    EXPECT_NEAR(LengthOf(Add(Of(SpaceSource::Helix, {{param::kHelixBy, 1}, {param::kRadius, 10}, {param::kPitch, 6}, {param::kHeight, 30}}))),
                expected(10, 6, 5), 1e-3);
    EXPECT_NEAR(LengthOf(Add(Of(SpaceSource::Helix, {{param::kHelixBy, 2}, {param::kRadius, 10}, {param::kTurns, 3}, {param::kHeight, 30}}))),
                expected(10, 10, 3), 1e-3);
    const auto rod = Rod(8, 40);
    auto around = Of(SpaceSource::Helix, {{param::kRadius, 8}, {param::kPitch, 5}, {param::kTurns, 2}, {param::kOffset, 5}});
    around.toolBodyId = rod;
    around.toolFaceId = FaceWhere(rod, [](const auto& face) { return face.surfaceType == kernel::FaceSurfaceType::Cylinder; });
    EXPECT_NEAR(LengthOf(Add(around)), expected(8, 5, 2), 1e-3);
    EXPECT_FALSE(session.AddFeature(Of(SpaceSource::Helix, {{param::kRadius, 0}})).ok);
}

TEST_F(SpaceSketchTest, SketchesAreLaidOnFaces) {
    const auto rod = Rod(20, 60);
    // A line across the rod from x = -10 to 10 becomes an arc.
    auto flat = Drawing().Chain({{-10, 30}, {10, 30}}, false);
    const auto line = Sketch(flat, StandardPlane::XZ);
    auto f = Of(SpaceSource::Projected, {});
    f.targetBodyId = rod;
    f.targetFaceIds = {FaceWhere(rod, [](const auto& face) { return face.surfaceType == kernel::FaceSurfaceType::Cylinder; })};
    f.referenceFeatureIds = {line};
    const double arc = 20 * 2 * std::asin(0.5);
    const auto laid = Add(f);
    EXPECT_NEAR(LengthOf(laid), 2 * arc, 1e-3) << "The sketch lies inside, so it meets the face on both sides";
    f.parameters[param::kProjection] = 1;
    f.referenceFeatureIds = {Add(Of(Lines({{-10, 40, 30}, {10, 40, 30}})))};
    EXPECT_NEAR(LengthOf(Add(f)), 20 * 2 * std::atan(10.0 / 40), 1e-3);
    f.targetFaceIds = {"gone"};
    EXPECT_FALSE(session.AddFeature(f).ok);
}

TEST_F(SpaceSketchTest, CurvesWhereThingsCross) {
    const auto rod = Rod(10, 60);
    auto f = Of(SpaceSource::Crossing, {{param::kPlane, static_cast<double>(StandardPlane::XY)}, {param::kOffset, 25}});
    f.targetBodyId = rod;
    EXPECT_NEAR(LengthOf(Add(f)), 2 * kPi * 10, 1e-3);

    const auto box = Box(40, 40, 30, {-20, -20, 20});
    auto two = Of(SpaceSource::Crossing, {{param::kCrossing, static_cast<double>(CrossingOf::TwoBodies)}});
    two.targetBodyId = rod;
    two.toolBodyId = box;
    EXPECT_NEAR(LengthOf(Add(two)), 2 * 2 * kPi * 10, 1e-3);
    two.toolBodyId = rod;
    EXPECT_FALSE(session.AddFeature(two).ok);

    // Seen from above it is one line and from the front another.
    auto lines = Of(SpaceSource::Crossing, {{param::kCrossing, static_cast<double>(CrossingOf::TwoSketches)}});
    lines.referenceFeatureIds = {Sketch(Drawing().Chain({{0, 0}, {30, 10}}, false)), Sketch(Drawing().Chain({On(StandardPlane::XZ, {0, 0, 0}), On(StandardPlane::XZ, {30, 0, 20})}, false), StandardPlane::XZ)};
    EXPECT_NEAR(LengthOf(Add(lines)), std::sqrt(900 + 100 + 400), 1e-3);
}

TEST_F(SpaceSketchTest, ABridgeJoinsEdgesAndSketches) {
    const auto low = Box(40, 20, 10, {0, 0, 0});
    const auto edges = session.ListEdges(low);
    const auto along = std::find_if(edges.begin(), edges.end(), [](const auto& e) {
        return std::abs(e.info.midpoint.x - 20) < 1e-6 && std::abs(e.info.midpoint.y) < 1e-6 && e.info.midpoint.z > 9;
    });
    ASSERT_NE(along, edges.end());
    const bool forward = along->info.start.x < 1;
    auto f = Of(SpaceSource::Bridge, {{param::kAtPercent, forward ? 100.0 : 0.0}, {param::kAtPercent2, 0}});
    EXPECT_FALSE(session.AddFeature(f).ok) << "nothing to join";
    f.targetBodyId = low;
    f.targetEdgeIds = {along->id};
    f.referenceFeatureIds = {"", Add(Of(Lines({{80, 0, 30}, {120, 0, 30}})))};
    const auto bridge = Add(f);
    const double straight = std::hypot(40.0, 20.0);
    EXPECT_GT(LengthOf(bridge), straight + 0.5);
    EXPECT_LT(LengthOf(bridge), straight + 10.0);
    ASSERT_TRUE(session.SetParameter(bridge, param::kSmoothness, 0).ok);
    ASSERT_TRUE(session.SetParameter(bridge, param::kSmoothness2, 0).ok);
    EXPECT_NEAR(LengthOf(bridge), straight, 1e-6);

    // It follows the body, and a tube follows it.
    ASSERT_TRUE(session.SetParameter(bridge, param::kSmoothness, 2).ok);
    ASSERT_TRUE(session.SetParameter(bridge, param::kSmoothness2, 2).ok);
    const double before = LengthOf(bridge);
    const auto box = session.ListFeatures().front().id;
    ASSERT_TRUE(session.SetParameter(box, param::kDx, 60).ok);
    EXPECT_LT(LengthOf(bridge), before - 5.0);
    FeatureNode tube = From(FeatureType::SweepSketch, Sketch(Drawing().Circle({0, 10}, 2), StandardPlane::YZ, 60));
    tube.referenceFeatureIds = {bridge};
    Add(tube);
    EXPECT_NEAR(Volume(session.ListBodies().back().id), kPi * 4 * LengthOf(bridge), 3.0);

    const auto text = SerializeDocument(session.ExportState());
    const auto state = ParseDocument(text.value);
    ASSERT_TRUE(state) << state.error;
    DocumentSession other;
    ASSERT_TRUE(other.LoadState(state.value).ok);
    EXPECT_EQ(other.GetFeature(bridge)->referenceFeatureIds, f.referenceFeatureIds);
    EXPECT_TRUE(other.Rebuild().ok);
}

TEST_F(SpaceSketchTest, AFileKeepsTheCurves) {
    auto s = Lines({{0, 0, 0}, {0, 0, 40}, {20, 5, 40}});
    s.points[1].bend = 4;
    s.points[0].fixed = true;
    s.curves[1].construction = false;
    s.constraints = {{s.nextId++, SpaceRule::Length, 4, 0, 40}};
    const auto id = Add(Of(s));
    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto state = ParseDocument(text.value);
    ASSERT_TRUE(state) << state.error;
    DocumentSession other;
    ASSERT_TRUE(other.LoadState(state.value).ok);
    const auto f = other.GetFeature(id);
    ASSERT_TRUE(f && f->space);
    EXPECT_EQ(SerializeSpaceSketch(*f->space), SerializeSpaceSketch(*session.GetFeature(id)->space));
    EXPECT_NEAR(kernel::LengthOf(f->curves), LengthOf(id), 1e-9);
}

TEST_F(SpaceSketchTest, RemovingTakesAlongWhatDependsOnIt) {
    auto s = Lines({{0, 0, 0}, {10, 0, 0}, {10, 10, 0}});
    s.constraints = {{s.nextId++, SpaceRule::Perpendicular, 4, 5}};
    auto less = s;
    Remove(less, {5});
    EXPECT_EQ(less.points.size(), 2U);
    EXPECT_EQ(less.curves.size(), 1U);
    EXPECT_TRUE(less.constraints.empty());
    EXPECT_EQ(CheckSpaceSketch(less), "");
    Remove(s, {2});
    EXPECT_TRUE(s.curves.empty() && s.points.empty());
}

TEST_F(SpaceSketchTest, CopiesTurnAlongALineInSpace) {
    const auto path = Add(Of(Lines({{0, 0, 0}, {60, 0, 0}, {60, 0, 60}})));
    const auto box = Box(4, 4, 4);
    FeatureNode f = From(FeatureType::PatternPath, path, box);
    f.parameters = {{param::kCount, 5}};
    const auto added = session.AddFeature(f);
    ASSERT_TRUE(added.ok);
    const auto bodies = session.ListBodies();
    ASSERT_EQ(bodies.size(), 1U);
    EXPECT_NEAR(Volume(box), 5 * 64, 1e-3);
    // The last copy stands at the end, turned so that its X runs up.
    EXPECT_NEAR(kernel::KernelAdapter::ComputeBoundingBox(session.GetBodyShape(box).value).value.max.z, 64, 1e-3);
    // Parts of an assembly that follow the pattern stand the same way.
    const auto frames = session.ListFeatures().back().frames;
    ASSERT_EQ(frames.size(), 4U);
    const auto& last = frames.back();
    EXPECT_NEAR(last.origin.x, 60, 1e-6);
    EXPECT_NEAR(last.origin.z, 60, 1e-6);
    EXPECT_NEAR(last.xDir.z, 1, 1e-9);
    EXPECT_NEAR(last.normal.x, -1, 1e-9);
}

TEST_F(SpaceSketchTest, TheEditorDrawsPointByPoint) {
    sketch::SpaceEditor editor;
    EXPECT_EQ(editor.DrawTo(SpaceCurveKind::Line, {0, 0, 0}), "");
    EXPECT_TRUE(editor.Sketch().curves.empty());
    EXPECT_EQ(editor.DrawTo(SpaceCurveKind::Line, {0, 0, 30}), "");
    EXPECT_EQ(editor.DrawTo(SpaceCurveKind::Line, {25, 1, 31}), "");
    const int corner = editor.Sketch().curves[0].points[1];
    EXPECT_TRUE(editor.IsCorner(corner));
    EXPECT_EQ(editor.SetBend(corner, 5), "");
    EXPECT_NE(editor.SetBend(editor.LastPoint(), 5), "");
    const int upright = editor.Sketch().curves[0].id;
    const int across = editor.Sketch().curves[1].id;
    EXPECT_EQ(editor.AddConstraint(SpaceRule::Perpendicular, {upright, across}), "");
    EXPECT_NE(editor.AddConstraint(SpaceRule::Perpendicular, {across, upright}), "") << "It is there already";
    EXPECT_EQ(editor.AddConstraint(SpaceRule::Length, {upright}), "");
    EXPECT_EQ(editor.SetSize(editor.Sketch().constraints.back().id, 45), "");
    EXPECT_NEAR(sketch::MeasuredSize(editor.Sketch(), editor.Sketch().constraints.back()), 45, 1e-6);
    const auto before = SerializeSpaceSketch(editor.Sketch());
    EXPECT_NE(editor.AddConstraint(SpaceRule::Parallel, {upright, across}), "");
    EXPECT_EQ(SerializeSpaceSketch(editor.Sketch()), before);
    editor.Undo();
    EXPECT_NEAR(sketch::MeasuredSize(editor.Sketch(), editor.Sketch().constraints.back()), 30, 0.5);

    sketch::SpaceEditor ring;
    for (const Vec3& p : {Vec3{0, 0, 0}, Vec3{20, 0, 5}, Vec3{20, 20, 0}}) {
        EXPECT_EQ(ring.DrawTo(SpaceCurveKind::Spline, p), "");
    }
    EXPECT_EQ(ring.DrawToPoint(SpaceCurveKind::Spline, 1), "");
    ASSERT_EQ(ring.Sketch().curves.size(), 1U);
    EXPECT_EQ(ring.Sketch().curves[0].points.front(), ring.Sketch().curves[0].points.back());
    EXPECT_EQ(ring.LastPoint(), 0) << "A closed spline is finished";
}

TEST_F(SpaceSketchTest, ConstraintsMoveNoMoreThanTheyMust) {
    sketch::SpaceEditor editor;
    for (const Vec3& p : {Vec3{0, 0, 0}, Vec3{0, 0, 40}, Vec3{30, 0, 40}, Vec3{30, 2, 80}}) {
        ASSERT_EQ(editor.DrawTo(SpaceCurveKind::Line, p), "");
    }
    const auto size = [&](int i) {
        const auto& ends = editor.Sketch().curves[static_cast<std::size_t>(i)].points;
        const auto& a = FindPoint(editor.Sketch(), ends[0])->at;
        const auto& b = FindPoint(editor.Sketch(), ends[1])->at;
        return std::hypot(b.x - a.x, b.y - a.y, b.z - a.z);
    };
    const int first = editor.Sketch().curves[0].id;
    const int across = editor.Sketch().curves[1].id;
    const int last = editor.Sketch().curves[2].id;
    ASSERT_EQ(editor.AddConstraint(SpaceRule::AlongX, {across}), "");
    EXPECT_DOUBLE_EQ(size(1), 30.0) << "it lies along X already";
    ASSERT_EQ(editor.AddConstraint(SpaceRule::Parallel, {first, last}), "");
    EXPECT_NEAR(size(0), 40.0, 0.1);
    EXPECT_NEAR(size(2), 40.0, 0.1);
    EXPECT_NEAR(size(1), 30.0, 0.1);
}

} // namespace
