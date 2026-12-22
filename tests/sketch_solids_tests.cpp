#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <gtest/gtest.h>

#include <cmath>
#include <functional>
#include <memory>
#include <numbers>
#include <string>
#include <vector>

namespace {

using namespace spark3d;
using namespace spark3d::document;
using kernel::BooleanOp;
using kernel::Vec2;
using kernel::Vec3;
constexpr double kPi = std::numbers::pi;

/// Draws plain sketches. Lines given as one chain share their points.
class Drawing {
public:
    int Point(Vec2 at) {
        data_.points.push_back({data_.nextId, at});
        return data_.nextId++;
    }
    Drawing& Mark(Vec2 at) {
        Point(at);
        return *this;
    }
    Drawing& Chain(const std::vector<Vec2>& corners, bool closed) {
        std::vector<int> ids;
        for (const auto& c : corners) {
            ids.push_back(Point(c));
        }
        for (std::size_t i = 1; i < ids.size(); ++i) {
            Curve(kernel::SketchCurveKind::Line, {ids[i - 1], ids[i]});
        }
        if (closed) {
            Curve(kernel::SketchCurveKind::Line, {ids.back(), ids.front()});
        }
        return *this;
    }
    Drawing& Rect(Vec2 a, Vec2 b) { return Chain({a, {b.u, a.v}, b, {a.u, b.v}}, true); }
    Drawing& Circle(Vec2 center, double radius) {
        Curve(kernel::SketchCurveKind::Circle, {Point(center)}, radius);
        return *this;
    }
    Drawing& Arc(Vec2 center, Vec2 start, Vec2 end) {
        const int c = Point(center);
        const int s = Point(start);
        Curve(kernel::SketchCurveKind::Arc, {c, s, Point(end)});
        return *this;
    }
    [[nodiscard]] const SketchData& Data() const { return data_; }

private:
    void Curve(kernel::SketchCurveKind kind, std::vector<int> points, double radius = 0.0) {
        SketchCurve c;
        c.id = data_.nextId++;
        c.kind = kind;
        c.points = std::move(points);
        c.radius = radius;
        data_.curves.push_back(c);
    }
    SketchData data_;
};

class SketchSolidsTest : public ::testing::Test {
protected:
    std::string Add(const FeatureNode& f) {
        const auto result = session.AddFeature(f);
        EXPECT_TRUE(result.ok) << result.error;
        return result.ok ? result.affectedFeatureIds.at(0) : std::string();
    }
    std::string Fails(const FeatureNode& f) {
        const auto result = session.AddFeature(f);
        EXPECT_FALSE(result.ok);
        return result.error;
    }
    std::string Box(double dx, double dy, double dz, Vec3 origin = {}) {
        FeatureNode f;
        f.type = FeatureType::Box;
        f.origin = origin;
        f.parameters = {{"dx", dx}, {"dy", dy}, {"dz", dz}};
        const auto id = Add(f);
        return session.GetFeature(id)->outputBodyId;
    }
    std::string Sketch(const Drawing& drawing, StandardPlane plane = StandardPlane::XY, double offset = 0.0) {
        FeatureNode f;
        f.type = FeatureType::Sketch;
        f.sketch = std::make_shared<const SketchData>(drawing.Data());
        f.parameters = {{param::kPlane, static_cast<double>(plane)}, {param::kOffset, offset}};
        return Add(f);
    }
    /// A point of the model in the coordinates of a sketch.
    Vec2 On(StandardPlane plane, Vec3 p) {
        const auto s = *session.GetFeature(Sketch(Drawing().Mark({0, 0}), plane));
        const Vec3 n = s.plane.normal;
        const Vec3 x = s.plane.xDir;
        const Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
        return {p.x * x.x + p.y * x.y + p.z * x.z, p.x * y.x + p.y * y.y + p.z * y.z};
    }
    static FeatureNode From(FeatureType type, const std::string& sketch, const std::string& body = {},
                            BooleanOp op = BooleanOp::Fuse) {
        FeatureNode f;
        f.type = type;
        f.referenceFeatureId = sketch;
        f.targetBodyId = body;
        f.booleanOp = op;
        return f;
    }
    static FeatureNode Extrude(const std::string& sketch, ExtrudeExtent extent, const std::string& body = {},
                               BooleanOp op = BooleanOp::Fuse, ExtrudeSide side = ExtrudeSide::AlongNormal) {
        FeatureNode f = From(FeatureType::ExtrudeSketch, sketch, body, op);
        f.parameters = {{param::kExtent, static_cast<double>(extent)}, {param::kSide, static_cast<double>(side)}};
        return f;
    }
    std::string FaceWhere(const std::string& body, const std::function<bool(const kernel::FaceInfo&)>& test) {
        for (const auto& f : session.ListFaces(body)) {
            if (test(f.info)) {
                return f.id;
            }
        }
        ADD_FAILURE() << "no such face";
        return {};
    }
    double Volume(const std::string& body) const { return session.GetBodyVolume(body).value; }
    std::string BodyOf(const std::string& feature) const { return session.GetFeature(feature)->outputBodyId; }

    DocumentSession session;
};

TEST_F(SketchSolidsTest, TaperLeansOuterAndInnerSides) {
    const auto sketch = Sketch(Drawing().Rect({0, 0}, {40, 40}).Circle({20, 20}, 5));
    FeatureNode f = Extrude(sketch, ExtrudeExtent::Distance);
    f.parameters[param::kDistance] = 10;
    f.parameters[param::kTaperDeg] = 10;
    const auto id = Add(f);
    const double t = 10 * std::tan(10 * kPi / 180);
    const auto cone = [](double a, double b, double h) { return h / 3 * (a + b + std::sqrt(a * b)); };
    const double outer = cone(1600, (40 - 2 * t) * (40 - 2 * t), 10);
    const double hole = cone(25 * kPi, (5 + t) * (5 + t) * kPi, 10);
    EXPECT_NEAR(Volume(BodyOf(id)), outer - hole, 1.0e-3);

    ASSERT_TRUE(session.SetParameter(id, param::kTaperDeg, -10).ok);
    EXPECT_GT(Volume(BodyOf(id)), 16000 - 250 * kPi);
    EXPECT_FALSE(session.SetParameter(id, param::kTaperDeg, 70).ok) << "the sides would meet";
}

TEST_F(SketchSolidsTest, ExtrudeWithTwoDistances) {
    FeatureNode f = Extrude(Sketch(Drawing().Rect({0, 0}, {10, 10})), ExtrudeExtent::Distance, {},
                            BooleanOp::Fuse, ExtrudeSide::TwoDistances);
    f.parameters[param::kDistance] = 7;
    f.parameters[param::kDistance2] = 3;
    const auto box = session.GetBodyBoundingBox(BodyOf(Add(f))).value;
    EXPECT_NEAR(box.max.z, 7, 1.0e-5);
    EXPECT_NEAR(box.min.z, -3, 1.0e-5);
}

TEST_F(SketchSolidsTest, ThroughAllFollowsTheBody) {
    const auto body = Box(40, 40, 10);
    const auto sketch = Sketch(Drawing().Rect({10, 10}, {20, 20}), StandardPlane::XY, 5);
    const auto up = Add(Extrude(sketch, ExtrudeExtent::ThroughAll, body, BooleanOp::Cut));
    EXPECT_NEAR(Volume(body), 15500, 1.0e-6);
    ASSERT_TRUE(session.SetParameter("feat_1", "dz", 30).ok);
    EXPECT_NEAR(Volume(body), 48000 - 2500, 1.0e-6);
    ASSERT_TRUE(session.SetParameter(up, param::kSide, static_cast<double>(ExtrudeSide::BothSides)).ok);
    EXPECT_NEAR(Volume(body), 48000 - 3000, 1.0e-6);
    const auto above = Sketch(Drawing().Rect({30, 30}, {35, 35}), StandardPlane::XY, 50);
    Fails(Extrude(above, ExtrudeExtent::ThroughAll, body, BooleanOp::Cut));
}

TEST_F(SketchSolidsTest, ExtrudeToFlatAndRoundFaces) {
    const auto body = Box(40, 40, 10, {0, 0, 20});
    const auto low = FaceWhere(body, [](const auto& f) { return f.normal.z < -0.9; });
    FeatureNode f = Extrude(Sketch(Drawing().Rect({10, 10}, {20, 20})), ExtrudeExtent::ToFace);
    f.toolBodyId = body;
    f.toolFaceId = low;
    const auto post = BodyOf(Add(f));
    EXPECT_NEAR(Volume(post), 2000, 1.0e-6);
    f.toolFaceId = FaceWhere(body, [](const auto& face) { return face.normal.x > 0.9; });
    Fails(f);
    f.toolFaceId = low;
    f.parameters[param::kSide] = static_cast<double>(ExtrudeSide::AgainstNormal);
    Fails(f);

    FeatureNode ball;
    ball.type = FeatureType::Sphere;
    ball.origin = {100, 0, 0};
    ball.parameters = {{"radius", 10}};
    const auto sphere = BodyOf(Add(ball));
    FeatureNode g = Extrude(Sketch(Drawing().Circle({100, 0}, 5), StandardPlane::XY, -30), ExtrudeExtent::ToFace);
    g.toolBodyId = sphere;
    g.toolFaceId = session.ListFaces(sphere).at(0).id;
    const double cap = 10 - std::sqrt(75.0);
    const double capVolume = kPi * cap * cap * (30 - cap) / 3;
    EXPECT_NEAR(Volume(BodyOf(Add(g))), 25 * kPi * (30 - std::sqrt(75.0)) - capVolume, 1.0e-2);
}

TEST_F(SketchSolidsTest, ExtrudeToNextStopsAtTheFirstGap) {
    // A box with a slot across it: two plates that hang together at one side.
    const auto body = Box(40, 40, 30);
    const Vec2 a = On(StandardPlane::XZ, {-1, 0, 10});
    const Vec2 b = On(StandardPlane::XZ, {30, 0, 20});
    Add(Extrude(Sketch(Drawing().Rect(a, b), StandardPlane::XZ), ExtrudeExtent::ThroughAll, body, BooleanOp::Cut));
    ASSERT_NEAR(Volume(body), 48000 - 12000, 1.0e-6);

    const auto low = Sketch(Drawing().Rect({5, 5}, {10, 10}));
    Add(Extrude(low, ExtrudeExtent::ToNext, body, BooleanOp::Cut));
    EXPECT_NEAR(Volume(body), 36000 - 250, 1.0e-6) << "only the lower plate is cut";
    const auto inSlot = Sketch(Drawing().Rect({15, 15}, {20, 20}), StandardPlane::XY, 12);
    Add(Extrude(inSlot, ExtrudeExtent::ToNext, body));
    EXPECT_NEAR(Volume(body), 36000 - 250 + 25 * 8, 1.0e-6);
    const auto above = Sketch(Drawing().Rect({15, 15}, {20, 20}), StandardPlane::XY, 40);
    Fails(Extrude(above, ExtrudeExtent::ToNext, body));
}

TEST_F(SketchSolidsTest, SweepFollowsAPathSketch) {
    const auto profile = Sketch(Drawing().Circle({0, 0}, 3).Circle({0, 0}, 2));
    const auto at = [&](double x, double z) { return On(StandardPlane::XZ, {x, 0, z}); };
    const auto path = Sketch(Drawing().Chain({at(0, 0), at(0, 30), at(40, 30)}, false), StandardPlane::XZ);
    FeatureNode f = From(FeatureType::SweepSketch, profile);
    f.referenceFeatureIds = {path};
    const auto pipe = BodyOf(Add(f));
    EXPECT_NEAR(Volume(pipe), 5 * kPi * 70, 0.05);
    const auto box = session.GetBodyBoundingBox(pipe).value;
    EXPECT_NEAR(box.max.z, 33, 0.01);
    EXPECT_NEAR(box.max.x, 40, 0.01);

    // The other direction of drawing gives the same pipe.
    const auto reversed = Sketch(Drawing().Chain({at(40, 30), at(0, 30), at(0, 0)}, false), StandardPlane::XZ);
    f.referenceFeatureIds = {reversed};
    EXPECT_NEAR(Volume(BodyOf(Add(f))), 5 * kPi * 70, 0.05);

    const auto flat = Sketch(Drawing().Chain({{0, 0}, {30, 0}}, false));
    f.referenceFeatureIds = {flat};
    Fails(f);
    const auto branched =
        Sketch(Drawing().Chain({at(0, 0), at(0, 30)}, false).Chain({at(0, 30), at(9, 40)}, false).Chain({at(0, 30), at(-9, 40)}, false), StandardPlane::XZ);
    f.referenceFeatureIds = {branched};
    Fails(f);
    EXPECT_FALSE(session.RemoveFeature(path).ok) << "the sweep needs its path";
}

TEST_F(SketchSolidsTest, SweepAlongArcAndKeepDirection) {
    const auto profile = Sketch(Drawing().Rect({-2, -2}, {2, 2}));
    const Vec2 center = On(StandardPlane::XZ, {20, 0, 0});
    const Vec2 start = On(StandardPlane::XZ, {0, 0, 0});
    const Vec2 end = On(StandardPlane::XZ, {20, 0, 20});
    // Arcs run counter-clockwise, so the order depends on how the plane is turned.
    const bool turnsLeft = (start.u - center.u) * (end.v - center.v) - (start.v - center.v) * (end.u - center.u) > 0;
    const auto path = Sketch(turnsLeft ? Drawing().Arc(center, start, end) : Drawing().Arc(center, end, start),
                             StandardPlane::XZ);
    FeatureNode f = From(FeatureType::SweepSketch, profile);
    f.referenceFeatureIds = {path};
    EXPECT_NEAR(Volume(BodyOf(Add(f))), 16 * 10 * kPi, 0.1);
    f.parameters[param::kParallel] = 1;
    EXPECT_NEAR(Volume(BodyOf(Add(f))), 16 * 20, 0.1) << "always flat, so its height counts";
}

TEST_F(SketchSolidsTest, SweepCutsAlongEdges) {
    const auto body = Box(40, 30, 10);
    std::vector<std::string> path;
    for (const auto& e : session.ListEdges(body)) {
        const auto& m = e.info.midpoint;
        if (std::abs(m.z - 10) < 1e-6 && (std::abs(m.x) < 1e-6 || std::abs(m.y - 30) < 1e-6)) {
            path.push_back(e.id);
        }
    }
    ASSERT_EQ(path.size(), 2U);
    const Vec2 a = On(StandardPlane::XZ, {-1, 0, 9});
    const Vec2 b = On(StandardPlane::XZ, {1, 0, 11});
    FeatureNode f = From(FeatureType::SweepSketch, Sketch(Drawing().Rect(a, b), StandardPlane::XZ), body, BooleanOp::Cut);
    f.toolBodyId = body;
    f.targetEdgeIds = path;
    Add(f);
    EXPECT_NEAR(Volume(body), 12000 - (30 + 39), 1.0e-3);
}

TEST_F(SketchSolidsTest, LoftJoinsSectionsPointsAndCenterline) {
    const auto low = Sketch(Drawing().Rect({-10, -10}, {10, 10}));
    const auto high = Sketch(Drawing().Rect({-5, -5}, {5, 5}), StandardPlane::XY, 30);
    FeatureNode f = From(FeatureType::LoftSketch, {});
    f.referenceFeatureIds = {low, high};
    EXPECT_NEAR(Volume(BodyOf(Add(f))), 7000, 1.0e-2);
    const auto tip = Sketch(Drawing().Mark({0, 0}), StandardPlane::XY, 60);
    f.referenceFeatureIds = {low, tip};
    f.parameters[param::kRuled] = 1;
    EXPECT_NEAR(Volume(BodyOf(Add(f))), 8000, 1.0e-2);
    f.referenceFeatureIds = {low, tip, high};
    Fails(f);
    f.referenceFeatureIds = {low};
    Fails(f);

    f.referenceFeatureIds = {low, high};
    f.referenceFeatureId =
        Sketch(Drawing().Chain({On(StandardPlane::XZ, {0, 0, 0}), On(StandardPlane::XZ, {0, 0, 30})}, false),
               StandardPlane::XZ);
    f.parameters.clear();
    EXPECT_NEAR(Volume(BodyOf(Add(f))), 7000, 5.0);
}

TEST_F(SketchSolidsTest, RibFillsACorner) {
    // An L-shaped bracket, 20 wide.
    const auto at = [&](double x, double z) { return On(StandardPlane::XZ, {x, 0, z}); };
    const auto profile = Sketch(
        Drawing().Chain({at(0, 0), at(40, 0), at(40, 5), at(5, 5), at(5, 40), at(0, 40)}, true), StandardPlane::XZ);
    FeatureNode bracket = Extrude(profile, ExtrudeExtent::Distance, {}, BooleanOp::Fuse, ExtrudeSide::BothSides);
    bracket.parameters[param::kDistance] = 20;
    const auto body = BodyOf(Add(bracket));
    const double before = Volume(body);

    // The line stops short of both walls, and the rib still reaches them.
    FeatureNode rib = From(FeatureType::RibSketch, Sketch(Drawing().Chain({at(10, 20), at(20, 10)}, false), StandardPlane::XZ), body);
    rib.parameters = {{param::kThickness, 4}, {param::kFlipped, 0}};
    auto made = session.AddFeature(rib);
    if (!made.ok) {
        rib.parameters[param::kFlipped] = 1;
        made = session.AddFeature(rib);
    } else {
        ASSERT_TRUE(session.Undo().ok);
        rib.parameters[param::kFlipped] = 1;
        Fails(rib);
        rib.parameters[param::kFlipped] = 0;
        made = session.AddFeature(rib);
    }
    ASSERT_TRUE(made.ok) << made.error;
    EXPECT_NEAR(Volume(body), before + 0.5 * 20 * 20 * 4, 1.0e-3);
}

TEST_F(SketchSolidsTest, RibCrossesAPocket) {
    const auto body = Box(40, 40, 20);
    FeatureNode pocket = Extrude(Sketch(Drawing().Rect({5, 5}, {35, 35}), StandardPlane::XY, 20),
                                 ExtrudeExtent::Distance, body, BooleanOp::Cut, ExtrudeSide::AgainstNormal);
    pocket.parameters[param::kDistance] = 15;
    Add(pocket);
    const double before = Volume(body);
    FeatureNode rib = From(FeatureType::RibSketch,
                           Sketch(Drawing().Chain({{10, 20}, {30, 20}}, false), StandardPlane::XY, 15), body);
    rib.parameters = {{param::kThickness, 2}, {param::kGrow, 1}, {param::kFlipped, 1}};
    Add(rib);
    EXPECT_NEAR(Volume(body), before + 30 * 2 * 10, 1.0e-3);
}

TEST_F(SketchSolidsTest, HolesFromPointsAndCircles) {
    const auto body = Box(40, 40, 10);
    const auto points = Sketch(Drawing().Mark({10, 10}).Mark({30, 10}).Mark({20, 30}), StandardPlane::XY, 10);
    FeatureNode f = From(FeatureType::Hole, points, body);
    f.parameters = {{param::kDiameter, 4}, {param::kDepth, 5}, {param::kPointAngleDeg, 90}};
    const auto id = Add(f);
    const double one = 4 * kPi * 5 + 4 * kPi * 2 / 3;
    EXPECT_NEAR(Volume(body), 16000 - 3 * one, 1.0e-3);
    ASSERT_TRUE(session.SetSketch(points, Drawing().Mark({10, 10}).Mark({30, 10}).Data()).ok);
    EXPECT_NEAR(Volume(body), 16000 - 2 * one, 1.0e-3);
    EXPECT_FALSE(session.SetSketch(points, Drawing().Mark({10, 10}).Mark({90, 10}).Data()).ok) << "misses the body";
    ASSERT_TRUE(session.SetSketch(points, Drawing().Circle({20, 20}, 9).Data()).ok);
    EXPECT_NEAR(Volume(body), 16000 - one, 1.0e-3);
    EXPECT_FALSE(session.SetParameter(id, param::kFlipped, 1).ok) << "would drill into the air";
}

TEST_F(SketchSolidsTest, NewFeaturesSurviveSaving) {
    const auto low = Sketch(Drawing().Rect({-10, -10}, {10, 10}));
    const auto high = Sketch(Drawing().Rect({-5, -5}, {5, 5}), StandardPlane::XY, 30);
    FeatureNode f = From(FeatureType::LoftSketch, {});
    f.referenceFeatureIds = {low, high};
    const auto id = Add(f);
    const auto text = SerializeDocument(session.ExportState());
    ASSERT_TRUE(text) << text.error;
    const auto state = ParseDocument(text.value);
    ASSERT_TRUE(state) << state.error;
    DocumentSession other;
    ASSERT_TRUE(other.LoadState(state.value).ok);
    EXPECT_EQ(other.GetFeature(id)->referenceFeatureIds, f.referenceFeatureIds);
    EXPECT_NEAR(other.GetBodyVolume(BodyOf(id)).value, 7000, 1.0e-2);
}

} // namespace
