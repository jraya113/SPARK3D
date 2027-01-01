// Planes, axes and points of the model as references in a sketch

#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/sketch/datum_projection.hpp"
#include "spark3d/sketch/sketch_editor.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

using namespace spark3d;
using document::DocumentSession;
using document::FeatureNode;
using document::FeatureType;
using document::SketchConstraintKind;
using kernel::Plane3;
using sketch::EditError;
using sketch::ProjectedDatum;
using sketch::SketchEditor;
using Trace = ProjectedDatum::Trace;
namespace param = document::param;

FeatureNode SketchOn(int plane, const Plane3& place) {
    FeatureNode f;
    f.type = FeatureType::Sketch;
    f.name = "Sketch1";
    f.parameters = {{param::kPlane, static_cast<double>(plane)}};
    f.plane = place;
    return f;
}

const Plane3 kLevel{{0, 0, 0}, {0, 0, 1}, {1, 0, 0}};

/// A sketch on a plane that is none of the origin
FeatureNode FreeSketch(const Plane3& place) {
    return SketchOn(3, place);
}

ProjectedDatum Find(const std::vector<ProjectedDatum>& all, const std::string& id) {
    const auto found = std::find_if(all.begin(), all.end(), [&](const auto& d) { return d.id == id; });
    EXPECT_NE(found, all.end()) << id;
    return found == all.end() ? ProjectedDatum{} : *found;
}

std::string AddWork(DocumentSession& session, FeatureType type, std::map<std::string, double> parameters) {
    FeatureNode f;
    f.type = type;
    f.name = "Work" + std::to_string(session.ListFeatures().size() + 1);
    f.parameters = std::move(parameters);
    EXPECT_TRUE(session.AddFeature(f).ok);
    return session.ListFeatures().back().id;
}

void Change(DocumentSession& session, const std::string& id, std::map<std::string, double> parameters) {
    FeatureNode f = *session.GetFeature(id);
    f.parameters = std::move(parameters);
    ASSERT_TRUE(session.UpdateFeature(f).ok);
}

TEST(SketchDatums, AnUprightPlaneGivesTheLineWhereItCrosses) {
    DocumentSession session;
    const auto all = sketch::ProjectDatums(session, FreeSketch({{10, 20, 5}, {0, 0, 1}, {1, 0, 0}}));
    const auto yz = Find(all, "origin/yz");
    EXPECT_EQ(yz.trace, Trace::Line);
    EXPECT_NEAR(yz.at.u, -10.0, 1e-9);
    EXPECT_NEAR(yz.at.v, 0.0, 1e-9);
    EXPECT_NEAR(yz.way.v, 1.0, 1e-9);
    const auto xz = Find(all, "origin/xz");
    EXPECT_NEAR(xz.at.v, -20.0, 1e-9);
    EXPECT_NEAR(xz.way.u, 1.0, 1e-9);
    const auto xy = Find(all, "origin/xy");
    EXPECT_EQ(xy.trace, Trace::None);
    EXPECT_FALSE(xy.problem.empty());
    const auto z = Find(all, "origin/z");
    EXPECT_EQ(z.trace, Trace::Point) << "it stands upright on the sketch";
    EXPECT_NEAR(z.at.u, -10.0, 1e-9);
    EXPECT_NEAR(z.at.v, -20.0, 1e-9);
    EXPECT_EQ(Find(all, "origin/x").trace, Trace::Line);
    EXPECT_EQ(Find(all, "origin/center").trace, Trace::Point);
}

TEST(SketchDatums, ATiltedPlaneCrossesWhereBothMeet) {
    DocumentSession session;
    const double s = std::sqrt(0.5);
    // Everything on this sketch has x = z. The plane z = 0 crosses it along y.
    const auto all = sketch::ProjectDatums(session, FreeSketch({{4, 0, 4}, {s, 0, -s}, {s, 0, s}}));
    const auto xy = Find(all, "origin/xy");
    ASSERT_EQ(xy.trace, Trace::Line);
    EXPECT_NEAR(xy.at.u, -4.0 / s, 1e-9);
    EXPECT_NEAR(std::abs(xy.way.v), 1.0, 1e-9);
}

TEST(SketchDatums, TheOwnAxesAndOriginAreUsedOnAPlaneOfTheOrigin) {
    DocumentSession session;
    const auto all = sketch::ProjectDatums(session, SketchOn(2, kLevel));
    SketchEditor editor;
    for (const char* id : {"origin/xz", "origin/x", "origin/yz", "origin/center", "origin/z"}) {
        const auto datum = Find(all, id);
        EXPECT_TRUE(datum.isOwn) << id;
        EXPECT_EQ(editor.Project(datum), "") << id;
    }
    ASSERT_EQ(editor.Data().curves.size(), 2u);
    EXPECT_TRUE(SketchEditor::IsAxisLine(editor.Data().curves[0]));
    EXPECT_TRUE(SketchEditor::IsAxisLine(editor.Data().curves[1]));
    EXPECT_EQ(editor.Data().points.size(), 3u) << "one origin, and the ends of both axes";
    EXPECT_NE(editor.Project(Find(all, "origin/xy")), "");
}

TEST(SketchDatums, ALineCarriesConstraintsAndFollowsItsPlane) {
    DocumentSession session;
    const auto plane = AddWork(session, FeatureType::WorkPlane, {{param::kPlane, 0.0}, {param::kOffset, 12.0}});
    const auto place = SketchOn(2, kLevel);
    SketchEditor editor;
    ASSERT_EQ(editor.Project(Find(sketch::ProjectDatums(session, place), plane)), "");
    ASSERT_EQ(editor.Data().curves.size(), 1u);
    const int line = editor.Data().curves[0].id;
    EXPECT_TRUE(SketchEditor::IsDatumLine(editor.Data().curves[0]));
    EXPECT_FALSE(SketchEditor::IsAxisLine(editor.Data().curves[0]));
    int point = 0;
    ASSERT_EQ(editor.Edit([&]() -> EditError {
        point = editor.AddPoint({3, 400}); // Far beyond the piece that is kept
        editor.TryConstrain({0, SketchConstraintKind::PointOnCurve, {point}, {line}, 0.0, false});
        return {};
    }), "");
    EXPECT_NEAR(document::FindPoint(editor.Data(), point)->at.u, 12.0, 1e-6);

    Change(session, plane, {{param::kPlane, 0.0}, {param::kOffset, 30.0}});
    EXPECT_TRUE(sketch::RefreshProjections(editor, {}, sketch::ProjectDatums(session, place)).empty());
    EXPECT_EQ(editor.Data().curves.size(), 1u) << "moved, not added";
    EXPECT_NEAR(document::FindPoint(editor.Data(), point)->at.u, 30.0, 1e-6);

    ASSERT_TRUE(session.RemoveFeature(plane).ok);
    EXPECT_EQ(sketch::RefreshProjections(editor, {}, sketch::ProjectDatums(session, place)), std::vector<std::string>{plane});
}

TEST(SketchDatums, AProjectedPointFollowsAndIsSaved) {
    DocumentSession session;
    const auto work = AddWork(session, FeatureType::WorkPoint, {{param::kDx, 5.0}, {param::kDy, 6.0}, {param::kDz, 7.0}});
    const auto place = SketchOn(2, kLevel);
    SketchEditor editor;
    ASSERT_EQ(editor.Project(Find(sketch::ProjectDatums(session, place), work)), "");
    ASSERT_EQ(editor.Data().points.size(), 1u);
    const auto read = document::ParseSketch(document::SerializeSketch(editor.Data()));
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.points[0].source, work);
    EXPECT_TRUE(read.value.points[0].fixed);

    Change(session, work, {{param::kDx, 0.0}, {param::kDy, 0.0}, {param::kDz, 7.0}});
    SketchEditor again(read.value);
    EXPECT_TRUE(sketch::RefreshProjections(again, {}, sketch::ProjectDatums(session, place)).empty());
    ASSERT_EQ(again.Data().points.size(), 1u);
    EXPECT_NEAR(again.Data().points[0].at.u, 0.0, 1e-9);
    int origin = 0;
    ASSERT_EQ(again.Edit([&]() -> EditError {
        origin = again.OriginPoint();
        return {};
    }), "");
    EXPECT_NE(origin, again.Data().points[0].id) << "the origin must not move with the work point";
}

TEST(SketchDatums, NothingSharesTheEndsOfALine) {
    DocumentSession session;
    const auto place = FreeSketch({{0, 0, 5}, {0, 0, 1}, {1, 0, 0}});
    SketchEditor editor;
    ASSERT_EQ(editor.Project(Find(sketch::ProjectDatums(session, place), "origin/xz")), "");
    sketch::ProjectedEdge2D edge;
    edge.bodyId = "body";
    edge.edgeId = "edge";
    edge.start = {1, 0};
    edge.end = {9, 9};
    edge.valid = true;
    ASSERT_EQ(editor.Project(edge), "");
    EXPECT_EQ(editor.Data().points.size(), 4u);
}

TEST(SketchDatums, WorkFeaturesAfterTheSketchAreLeftOut) {
    DocumentSession session;
    const auto earlier = AddWork(session, FeatureType::WorkPlane, {{param::kPlane, 0.0}, {param::kOffset, 1.0}});
    auto f = SketchOn(2, kLevel);
    f.sketch = std::make_shared<const document::SketchData>();
    ASSERT_TRUE(session.AddFeature(f).ok);
    const auto drawn = *session.GetFeature(session.ListFeatures().back().id);
    const auto later = AddWork(session, FeatureType::WorkPlane, {{param::kPlane, 0.0}, {param::kOffset, 2.0}});
    const auto has = [](const std::vector<ProjectedDatum>& all, const std::string& id) {
        return std::any_of(all.begin(), all.end(), [&](const auto& d) { return d.id == id; });
    };
    const auto old = sketch::ProjectDatums(session, drawn);
    EXPECT_TRUE(has(old, earlier));
    EXPECT_FALSE(has(old, later));
    EXPECT_TRUE(has(sketch::ProjectDatums(session, SketchOn(2, kLevel)), later)) << "a new sketch comes last";
}

TEST(SketchDatums, ALineExtendsToAPlaneFarAway) {
    DocumentSession session;
    const auto plane = AddWork(session, FeatureType::WorkPlane, {{param::kPlane, 0.0}, {param::kOffset, 50.0}});
    SketchEditor editor;
    ASSERT_EQ(editor.Project(Find(sketch::ProjectDatums(session, SketchOn(2, kLevel)), plane)), "");
    int line = 0;
    ASSERT_EQ(editor.Edit([&]() -> EditError {
        line = editor.AddLine(editor.AddPoint({0, 300}), editor.AddPoint({10, 300}));
        return {};
    }), "");
    ASSERT_EQ(editor.Extend(line, {9, 300}), "");
    EXPECT_NEAR(document::GeometryOf(editor.Data(), *document::FindCurve(editor.Data(), line)).points[1].u, 50.0, 1e-6);
}

} // namespace
