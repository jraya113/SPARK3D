#pragma once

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

namespace spark3d::tests {

using namespace document;
using kernel::BooleanOp;
using kernel::Vec2;
using kernel::Vec3;
inline constexpr double kPi = std::numbers::pi;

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
        data_.curves.push_back(std::move(c)); // GCC 13 warns about the copy at -O2, wrongly.
    }
    SketchData data_;
};

class SketchModelTest : public ::testing::Test {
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

} // namespace spark3d::tests
