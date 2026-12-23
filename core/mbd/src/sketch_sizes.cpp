#include "spark3d/mbd/sketch_sizes.hpp"

#include "math.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/mbd/part_features.hpp"

#include <algorithm>
#include <cmath>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace spark3d::mbd {

namespace {

using document::SketchConstraint;
using document::SketchConstraintKind;
using document::SketchData;
using drawing::ModelPlace;
using kernel::Vec2;
using math::Add;
using math::Mul;

double DistanceOf(const Vec2& a, const Vec2& b) {
    return std::hypot(b.u - a.u, b.v - a.v);
}

/// Draws the sizes of one sketch.
class SizesOf {
public:
    SizesOf(const document::FeatureNode& sketch, const document::ICommandSession& session)
        : sketch_(*sketch.sketch),
          plane_(sketch.plane),
          up_(math::Cross(plane_.normal, plane_.xDir)),
          unit_(document::MillimetersIn(document::UnitOf(session))),
          isInch_(document::UnitOf(session) == document::LengthUnit::Inch) {
        Vec2 low{1.0e300, 1.0e300};
        Vec2 high{-1.0e300, -1.0e300};
        for (const auto& point : sketch_.points) {
            low = {std::min(low.u, point.at.u), std::min(low.v, point.at.v)};
            high = {std::max(high.u, point.at.u), std::max(high.v, point.at.v)};
        }
        for (const auto& curve : sketch_.curves) {
            const auto shape = document::GeometryOf(sketch_, curve);
            if (shape.kind == kernel::SketchCurveKind::Circle && !shape.points.empty()) {
                low = {std::min(low.u, shape.points[0].u - shape.radius), std::min(low.v, shape.points[0].v - shape.radius)};
                high = {std::max(high.u, shape.points[0].u + shape.radius), std::max(high.v, shape.points[0].v + shape.radius)};
            }
        }
        low_ = low;
        height_ = sketch_.points.size() > 1 ? std::max(DistanceOf(low, high) / 30.0, 1.0e-3) : 3.5;
    }

    [[nodiscard]] std::optional<drawing::ModelAnnotation> Draw(const SketchConstraint& c, int id) const {
        drawing::ModelSize size;
        auto& text = size.text;
        text.unit = unit_;
        text.decimals = isInch_ ? 3 : 2;
        text.reference = c.driven;
        size.value = c.value;
        const auto points = PointsOf(c);
        const auto curves = CurvesOf(c);
        const double gap = 3.0 * height_;
        Vec2 middle{};
        Vec2 away{0.0, gap}; // Of the text from the middle, unless someone moved it
        switch (c.kind) {
        case SketchConstraintKind::Distance:
        case SketchConstraintKind::HorizontalDistance:
        case SketchConstraintKind::VerticalDistance: {
            if (points.size() != 2) {
                return std::nullopt;
            }
            text.kind = c.kind == SketchConstraintKind::Distance             ? drawing::DimensionKind::Aligned
                        : c.kind == SketchConstraintKind::HorizontalDistance ? drawing::DimensionKind::Horizontal
                                                                             : drawing::DimensionKind::Vertical;
            size.places = {Point(points[0]), Point(points[1])};
            middle = Between(points[0], points[1]);
            const double length = std::max(DistanceOf(points[0], points[1]), 1.0e-9);
            away = c.kind == SketchConstraintKind::VerticalDistance     ? Vec2{gap, 0.0}
                   : c.kind == SketchConstraintKind::HorizontalDistance ? Vec2{0.0, gap}
                                                                        : Vec2{gap * (points[1].v - points[0].v) / length,
                                                                               gap * (points[0].u - points[1].u) / length};
            break;
        }
        case SketchConstraintKind::PointLineDistance:
        case SketchConstraintKind::LineDiameter: {
            if (points.size() != 1 || curves.size() != 1 || curves[0].points.size() < 2) {
                return std::nullopt;
            }
            const Vec2 foot = FootOn(points[0], curves[0].points[0], curves[0].points[1]);
            const bool isDiameter = c.kind == SketchConstraintKind::LineDiameter;
            const Vec2 end = isDiameter ? Vec2{2.0 * foot.u - points[0].u, 2.0 * foot.v - points[0].v} : foot;
            text.kind = drawing::DimensionKind::Aligned;
            text.prefix = isDiameter ? "\u00d8" : "";
            size.places = {Point(points[0]), Point(end)};
            middle = Between(points[0], end);
            break;
        }
        case SketchConstraintKind::Angle: {
            if (curves.size() != 2 || curves[0].points.size() < 2 || curves[1].points.size() < 2) {
                return std::nullopt;
            }
            text.kind = drawing::DimensionKind::Angle;
            text.suffix = "\u00b0";
            text.unit = 1.0;
            size.places = {Line(curves[0].points), Line(curves[1].points)};
            const Vec2 a = Between(curves[0].points[0], curves[0].points[1]);
            const Vec2 b = Between(curves[1].points[0], curves[1].points[1]);
            middle = Crossing(curves[0].points, curves[1].points);
            const Vec2 center = Between(a, b);
            away = {center.u - middle.u, center.v - middle.v};
            break;
        }
        case SketchConstraintKind::Radius:
        case SketchConstraintKind::Diameter: {
            if (curves.size() != 1 || curves[0].points.empty()) {
                return std::nullopt;
            }
            const auto& curve = curves[0];
            const double radius = curve.points.size() > 1 ? DistanceOf(curve.points[0], curve.points[1]) : curve.radius;
            const bool isRadius = c.kind == SketchConstraintKind::Radius;
            text.kind = isRadius ? drawing::DimensionKind::Radius : drawing::DimensionKind::Diameter;
            text.prefix = isRadius ? "R" : "\u00d8";
            size.places = {{ModelPlace::Kind::Line, OnModel(curve.points[0]), plane_.normal, radius, {}}};
            middle = curve.points[0];
            const double out = 0.7 * radius + gap;
            away = {out, out};
            break;
        }
        default: return std::nullopt;
        }
        if (c.placed) {
            away = c.place;
        }
        drawing::ModelAnnotation out;
        out.id = id;
        out.frame = {plane_.xDir, up_};
        out.tip = OnModel(middle);
        out.at = OnModel({middle.u + away.u, middle.v + away.v});
        out.textHeight = height_;
        out.unit = unit_;
        out.content = std::move(size);
        return out;
    }

    /// The lower left corner around the sketch, on the model.
    [[nodiscard]] kernel::Vec3 Corner() const { return OnModel(low_); }
    [[nodiscard]] drawing::Frame FrameOnModel() const { return {plane_.xDir, up_}; }
    [[nodiscard]] const kernel::Vec3& Normal() const { return plane_.normal; }

private:
    [[nodiscard]] std::vector<Vec2> PointsOf(const SketchConstraint& c) const {
        std::vector<Vec2> out;
        for (const int id : c.points) {
            if (const auto* point = document::FindPoint(sketch_, id)) {
                out.push_back(point->at);
            }
        }
        return out;
    }
    [[nodiscard]] std::vector<kernel::ProfileCurve> CurvesOf(const SketchConstraint& c) const {
        std::vector<kernel::ProfileCurve> out;
        for (const int id : c.curves) {
            if (const auto* curve = document::FindCurve(sketch_, id)) {
                out.push_back(document::GeometryOf(sketch_, *curve));
            }
        }
        return out;
    }
    [[nodiscard]] kernel::Vec3 OnModel(const Vec2& at) const {
        return Add(plane_.origin, Add(Mul(plane_.xDir, at.u), Mul(up_, at.v)));
    }
    [[nodiscard]] ModelPlace Point(const Vec2& at) const { return {ModelPlace::Kind::Point, OnModel(at), plane_.normal, 0.0, {}}; }
    [[nodiscard]] ModelPlace Line(const std::vector<Vec2>& ends) const {
        const auto from = OnModel(ends[0]);
        const auto to = OnModel(ends[1]);
        return {ModelPlace::Kind::Line, from, math::Unit(math::Sub(to, from)), 0.0, {from, to}};
    }
    static Vec2 Between(const Vec2& a, const Vec2& b) { return {0.5 * (a.u + b.u), 0.5 * (a.v + b.v)}; }
    static Vec2 FootOn(const Vec2& at, const Vec2& from, const Vec2& to) {
        const Vec2 way{to.u - from.u, to.v - from.v};
        const double square = std::max(way.u * way.u + way.v * way.v, 1.0e-18);
        const double along = ((at.u - from.u) * way.u + (at.v - from.v) * way.v) / square;
        return {from.u + along * way.u, from.v + along * way.v};
    }
    /// Where two lines meet, or the middle between their first ends when they do not.
    static Vec2 Crossing(const std::vector<Vec2>& a, const std::vector<Vec2>& b) {
        const Vec2 p{a[1].u - a[0].u, a[1].v - a[0].v};
        const Vec2 q{b[1].u - b[0].u, b[1].v - b[0].v};
        const double across = p.u * q.v - p.v * q.u;
        if (std::abs(across) < 1.0e-9 * std::max(std::hypot(p.u, p.v) * std::hypot(q.u, q.v), 1.0e-9)) {
            return Between(a[0], b[0]);
        }
        const double along = ((b[0].u - a[0].u) * q.v - (b[0].v - a[0].v) * q.u) / across;
        return {a[0].u + along * p.u, a[0].v + along * p.v};
    }

    const SketchData& sketch_;
    kernel::Plane3 plane_;
    kernel::Vec3 up_;
    double unit_;
    bool isInch_;
    double height_ = 3.5;
    Vec2 low_{};
};

/// Collects the sizes of features.
class FeatureSizes {
public:
    explicit FeatureSizes(const document::ICommandSession& session)
        : session_(session), unit_(document::MillimetersIn(document::UnitOf(session))), decimals_(document::UnitOf(session) == document::LengthUnit::Inch ? 3 : 2) {}

    void Add(const document::FeatureNode& f) {
        namespace param = document::param;
        using document::FeatureType;
        const auto value = [&f](const char* name, double usual) {
            const auto it = f.parameters.find(name);
            return it == f.parameters.end() ? usual : it->second;
        };
        switch (f.type) {
        case FeatureType::Box: {
            const double dx = value(param::kDx, 10.0);
            const double dy = value(param::kDy, 10.0);
            const double dz = value(param::kDz, 10.0);
            Length(f, param::kDx, f.origin, math::Add(f.origin, {dx, 0.0, 0.0}));
            Length(f, param::kDy, f.origin, math::Add(f.origin, {0.0, dy, 0.0}));
            Length(f, param::kDz, f.origin, math::Add(f.origin, {0.0, 0.0, dz}));
            break;
        }
        case FeatureType::Cylinder: {
            const auto axis = math::Unit(f.direction);
            Round(f, param::kRadius, drawing::DimensionKind::Radius, {ModelPlace::Kind::Line, f.origin, axis, value(param::kRadius, 5.0), {}});
            Length(f, param::kHeight, f.origin, math::Add(f.origin, Mul(axis, value(param::kHeight, 10.0))));
            break;
        }
        case FeatureType::ExtrudeSketch: Extrusion(f, value); break;
        case FeatureType::Fillet: RoundFace(f, param::kRadius, drawing::DimensionKind::Radius, value(param::kRadius, 0.0)); break;
        case FeatureType::Hole: RoundFace(f, param::kDiameter, drawing::DimensionKind::Diameter, 0.5 * value(param::kDiameter, 0.0)); break;
        default: break;
        }
    }

    std::vector<drawing::ModelDimension> sizes;

private:
    template <class Value>
    void Extrusion(const document::FeatureNode& f, const Value& value) {
        namespace param = document::param;
        using document::ExtrudeSide;
        const auto start = static_cast<document::ExtrudeStart>(static_cast<int>(value(param::kStart, 0.0)));
        const auto sketch = session_.GetFeature(f.referenceFeatureId);
        if (static_cast<int>(value(param::kExtent, 0.0)) != static_cast<int>(document::ExtrudeExtent::Distance) || start == document::ExtrudeStart::Face || !sketch || !sketch->sketch) {
            return;
        }
        const SizesOf drawn(*sketch, session_);
        const auto along = [&](const kernel::Vec3& from, double distance) { return math::Add(from, Mul(drawn.Normal(), distance)); };
        const auto from = along(drawn.Corner(), start == document::ExtrudeStart::Offset ? value(param::kOffset, 0.0) : 0.0);
        const double distance = value(param::kDistance, 10.0);
        switch (static_cast<ExtrudeSide>(static_cast<int>(value(param::kSide, 0.0)))) {
        case ExtrudeSide::AlongNormal: Length(f, param::kDistance, from, along(from, distance)); break;
        case ExtrudeSide::AgainstNormal: Length(f, param::kDistance, from, along(from, -distance)); break;
        case ExtrudeSide::BothSides: Length(f, param::kDistance, along(from, -0.5 * distance), along(from, 0.5 * distance)); break;
        case ExtrudeSide::TwoDistances:
            Length(f, param::kDistance, from, along(from, distance));
            Length(f, param::kDistance2, from, along(from, -value(param::kDistance2, 10.0)));
            break;
        }
    }

    /// A round face that the feature made, when it still has this radius.
    void RoundFace(const document::FeatureNode& f, const char* parameter, drawing::DimensionKind kind, double radius) {
        if (radius <= 0.0 || f.targetBodyId.empty()) {
            return;
        }
        if (!part_) {
            part_.emplace(session_);
        }
        const std::string mark = "/face/" + f.id + "/";
        for (const auto& face : session_.ListFaces(f.targetBodyId)) {
            if (face.id.find(mark) == std::string::npos) {
                continue;
            }
            const auto* found = part_->Find({f.targetBodyId, face.id, false});
            if (!found || found->shape != Feature::Shape::Cylinder || std::abs(found->radius - radius) > 1.0e-6) {
                continue;
            }
            ModelPlace place{ModelPlace::Kind::Line, found->point, found->direction, radius, {}};
            if (found->sweep < 2.0 * math::kPi - 1.0e-3) {
                place.outline = {found->middle};
                place.sweep = found->sweep;
            }
            Round(f, parameter, kind, std::move(place));
            return;
        }
    }

    drawing::ModelDimension Start(const document::FeatureNode& f, const char* parameter) const {
        drawing::ModelDimension out;
        out.id = f.id + "/" + parameter;
        out.feature = f.name;
        out.size.text.unit = unit_;
        out.size.text.decimals = decimals_;
        out.flat = false;
        return out;
    }
    void Length(const document::FeatureNode& f, const char* parameter, const kernel::Vec3& from, const kernel::Vec3& to) {
        auto out = Start(f, parameter);
        out.size.text.kind = drawing::DimensionKind::Aligned;
        out.size.value = math::Length(math::Sub(to, from));
        out.size.places = {{ModelPlace::Kind::Point, from, {}, 0.0, {}}, {ModelPlace::Kind::Point, to, {}, 0.0, {}}};
        out.middle = out.at = Mul(math::Add(from, to), 0.5);
        sizes.push_back(std::move(out));
    }
    void Round(const document::FeatureNode& f, const char* parameter, drawing::DimensionKind kind, ModelPlace place) {
        auto out = Start(f, parameter);
        const bool isRadius = kind == drawing::DimensionKind::Radius;
        out.size.text.kind = kind;
        out.size.text.prefix = isRadius ? "R" : "\u00d8";
        out.size.value = place.radius * (isRadius ? 1.0 : 2.0);
        out.middle = out.at = place.point;
        out.size.places = {std::move(place)};
        sizes.push_back(std::move(out));
    }

    const document::ICommandSession& session_;
    double unit_;
    int decimals_;
    std::optional<PartFeatures> part_;
};

} // namespace

std::vector<drawing::ModelAnnotation> SketchSizes(const document::ICommandSession& session) {
    std::vector<drawing::ModelAnnotation> out;
    const auto notes = document::ReadBrowserNotes(session);
    if (notes.sketchDimensions.empty()) {
        return out;
    }
    int id = 0;
    for (const auto& feature : session.ListFeatures()) {
        if (!feature.sketch || feature.suppressed || feature.rolledBack || !notes.sketchDimensions.contains(feature.id)) {
            continue;
        }
        const SizesOf sizes(feature, session);
        for (const auto& constraint : feature.sketch->constraints) {
            if (!document::IsDimension(constraint.kind)) {
                continue;
            }
            if (auto drawn = sizes.Draw(constraint, id - 1)) {
                --id;
                out.push_back(std::move(*drawn));
            }
        }
    }
    return out;
}

std::vector<drawing::ModelDimension> ModelDimensions(const document::ICommandSession& session) {
    const auto features = session.ListFeatures();
    std::set<std::string> used; // Sketches that shape something
    for (const auto& feature : features) {
        if (document::IsActive(feature)) {
            used.insert(feature.referenceFeatureId);
            used.insert(feature.referenceFeatureIds.begin(), feature.referenceFeatureIds.end());
        }
    }
    FeatureSizes out(session);
    for (const auto& feature : features) {
        if (!document::IsActive(feature)) {
            continue;
        }
        if (!feature.sketch || feature.type != document::FeatureType::Sketch) {
            out.Add(feature);
            continue;
        }
        if (!used.contains(feature.id)) {
            continue;
        }
        const SizesOf sizes(feature, session);
        for (const auto& constraint : feature.sketch->constraints) {
            auto drawn = document::IsDimension(constraint.kind) ? sizes.Draw(constraint, 0) : std::nullopt;
            if (!drawn) {
                continue;
            }
            drawing::ModelDimension size;
            size.id = feature.id + "/" + std::to_string(constraint.id);
            size.feature = feature.name;
            size.size = std::get<drawing::ModelSize>(std::move(drawn->content));
            size.middle = drawn->tip;
            size.at = drawn->at;
            size.frame = sizes.FrameOnModel();
            out.sizes.push_back(std::move(size));
        }
    }
    return std::move(out.sizes);
}

SizeOrigin OriginOfSize(const std::string& id) {
    const auto slash = id.rfind('/');
    if (slash == std::string::npos) {
        return {};
    }
    SizeOrigin out{id.substr(0, slash)};
    const std::string rest = id.substr(slash + 1);
    if (!rest.empty() && rest.size() < 10 && rest.find_first_not_of("0123456789") == std::string::npos) {
        out.constraint = std::stoi(rest);
    } else {
        out.parameter = rest;
    }
    return out;
}

} // namespace spark3d::mbd
