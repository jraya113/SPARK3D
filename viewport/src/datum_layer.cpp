#include "datum_layer.hpp"

#include <vtkActor.h>
#include <vtkCamera.h>
#include <vtkCellArray.h>
#include <vtkCoordinate.h>
#include <vtkMath.h>
#include <vtkNew.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkTextActor.h>
#include <vtkTextProperty.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace spark3d::viewport {

namespace {

using document::DatumKind;
using kernel::Vec3;
using Rgb = std::array<double, 3>;

Vec3 Plus(const Vec3& a, const Vec3& b, double t) {
    return {a.x + b.x * t, a.y + b.y * t, a.z + b.z * t};
}
double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

bool IsOriginAxis(const document::Datum& datum) {
    return datum.kind == DatumKind::Axis && datum.id.starts_with("origin/");
}

Rgb ColorOf(const document::Datum& datum, const SceneInks& inks) {
    if (IsOriginAxis(datum)) {
        const Vec3& n = datum.place.normal;
        return n.x > 0.5 ? inks.axisX : n.y > 0.5 ? inks.axisY
                                                  : inks.axisZ;
    }
    return datum.kind == DatumKind::Point ? Rgb{0.72, 0.42, 0.02} : Rgb{0.80, 0.50, 0.08};
}

vtkSmartPointer<vtkActor> MakeActor(vtkPolyData* data) {
    vtkNew<vtkPolyDataMapper> mapper;
    mapper->SetInputData(data);
    mapper->ScalarVisibilityOff();
    auto actor = vtkSmartPointer<vtkActor>::New();
    actor->SetMapper(mapper);
    actor->PickableOff();
    actor->GetProperty()->SetLighting(false);
    return actor;
}

/// A line of sight.
struct Ray {
    Vec3 from{};
    Vec3 along{}; // Of length one
};

Ray RayThrough(vtkRenderer* renderer, double x, double y) {
    const auto toWorld = [&](double z) {
        renderer->SetDisplayPoint(x, y, z);
        renderer->DisplayToWorld();
        std::array<double, 4> at{};
        renderer->GetWorldPoint(at.data());
        return Vec3{at[0] / at[3], at[1] / at[3], at[2] / at[3]};
    };
    const Vec3 from = toWorld(0.0);
    const Vec3 way = Plus(toWorld(1.0), from, -1.0);
    const double length = std::sqrt(Dot(way, way));
    return {from, length > 0.0 ? Vec3{way.x / length, way.y / length, way.z / length} : Vec3{0.0, 0.0, -1.0}};
}

/// The point of a line from `a` to `b` that is nearest to the line of sight, and how far beside it is.
std::pair<Vec3, double> Nearest(const Ray& ray, const Vec3& a, const Vec3& b) {
    const Vec3 way = Plus(b, a, -1.0);
    const Vec3 between = Plus(a, ray.from, -1.0);
    const double length = Dot(way, way);
    const double lean = Dot(way, ray.along);
    const double spread = length - lean * lean;
    double t = 0.0;
    if (spread > 1.0e-12 * std::max(length, 1.0)) {
        t = std::clamp((lean * Dot(between, ray.along) - Dot(between, way)) / spread, 0.0, 1.0);
    }
    const Vec3 at = Plus(a, way, t);
    const Vec3 offset = Plus(at, ray.from, -1.0);
    const Vec3 beside = Plus(offset, ray.along, -Dot(offset, ray.along));
    return {at, std::sqrt(Dot(beside, beside))};
}

} // namespace

DatumLayer::DatumLayer(vtkRenderer* renderer)
    : renderer_(renderer) {}

DatumLayer::~DatumLayer() {
    Clear();
}

void DatumLayer::Clear() {
    for (const auto& item : items_) {
        renderer_->RemoveActor(item.border);
        if (item.fill) {
            renderer_->RemoveActor(item.fill);
        }
        if (item.label) {
            renderer_->RemoveViewProp(item.label);
        }
    }
    items_.clear();
}

void DatumLayer::Set(const std::vector<document::Datum>& datums) {
    if (datums_ == datums) {
        return;
    }
    datums_ = datums;
    Build();
}

void DatumLayer::SetPreview(std::optional<document::Datum> datum) {
    if (preview_ != datum) {
        preview_ = std::move(datum);
        Build();
    }
}

void DatumLayer::SetReach(const Vec3& low, const Vec3& high) {
    const auto same = [](const Vec3& a, const Vec3& b) { return a.x == b.x && a.y == b.y && a.z == b.z; };
    if (!same(low, low_) || !same(high, high_)) {
        low_ = low;
        high_ = high;
        Build();
    }
}

std::pair<double, double> DatumLayer::SpanAlong(const Vec3& origin, const Vec3& way) const {
    std::pair<double, double> span{0.0, 0.0};
    for (int i = 0; i < 8; ++i) {
        const Vec3 corner{i & 1 ? high_.x : low_.x, i & 2 ? high_.y : low_.y, i & 4 ? high_.z : low_.z};
        const double at = Dot(Plus(corner, origin, -1.0), way);
        span = {std::min(span.first, at), std::max(span.second, at)};
    }
    return span;
}

void DatumLayer::SetChoosing(bool on) {
    choosing_ = on;
    Color();
}

void DatumLayer::SetVisible(bool on) {
    visible_ = on;
    Color();
}

void DatumLayer::SetOriginVisible(bool on) {
    originVisible_ = on;
    Color();
}

void DatumLayer::SetKinds(const ObjectVisibility& kinds) {
    kinds_ = kinds;
    Color();
}

void DatumLayer::SetInks(const SceneInks& inks) {
    inks_ = inks;
    Color();
}

void DatumLayer::Select(const std::string& id) {
    selected_ = Has(id) ? id : std::string();
    Color();
}

bool DatumLayer::SetHover(const std::string& id) {
    if (hover_ == id) {
        return false;
    }
    hover_ = id;
    Color();
    return true;
}

bool DatumLayer::Has(const std::string& id) const {
    return std::any_of(datums_.begin(), datums_.end(), [&](const auto& datum) { return datum.id == id; });
}

bool DatumLayer::IsDrawn(const std::string& id) const {
    return std::any_of(items_.begin(), items_.end(), [&](const auto& item) { return item.datum.id == id && Draws(item); });
}

bool DatumLayer::Draws(const Item& item) const {
    const bool ofOrigin = item.datum.id.starts_with("origin/");
    const bool wanted = item.datum.kind == DatumKind::Axis    ? kinds_.originAxes
                        : item.datum.kind == DatumKind::Point ? kinds_.originPoint
                        : ofOrigin                            ? kinds_.originPlanes
                                                              : kinds_.workPlanes;
    if (ofOrigin && !originVisible_) {
        return false;
    }
    return visible_ && ((item.datum.shown && wanted) || item.datum.id == selected_ ||
                        (choosing_ && item.datum.kind == DatumKind::Plane));
}

void DatumLayer::Build() {
    Clear();
    auto all = datums_;
    if (preview_) {
        all.push_back(*preview_);
    }
    for (const auto& datum : all) {
        Item item;
        item.datum = datum;
        const auto& [origin, normal, right] = datum.place;
        vtkNew<vtkPoints> points;
        vtkNew<vtkCellArray> cells;
        vtkNew<vtkPolyData> data;
        const auto add = [&points](const Vec3& p) { return points->InsertNextPoint(p.x, p.y, p.z); };
        Vec3 named{}; // Where its name stands
        if (datum.kind == DatumKind::Plane) {
            const Vec3 up = Cross(normal, right);
            std::array<Vec3, 4> corners{};
            const auto [left, rightEnd] = SpanAlong(origin, right);
            const auto [bottom, top] = SpanAlong(origin, up);
            const std::array<std::array<double, 2>, 4> places{{{left, bottom}, {rightEnd, bottom}, {rightEnd, top}, {left, top}}};
            for (std::size_t i = 0; i < 4; ++i) {
                corners[i] = Plus(Plus(origin, right, places[i][0]), up, places[i][1]);
            }
            cells->InsertNextCell(5);
            for (std::size_t i = 0; i < 4; ++i) {
                item.lines.emplace_back(corners[i], corners[(i + 1) % 4]);
                cells->InsertCellPoint(add(corners[i]));
            }
            cells->InsertCellPoint(0);
            data->SetPoints(points);
            data->SetLines(cells);
            vtkNew<vtkCellArray> square;
            square->InsertNextCell({0, 1, 2, 3});
            vtkNew<vtkPolyData> surface;
            surface->SetPoints(points);
            surface->SetPolys(square);
            item.fill = MakeActor(surface);
            named = corners[2];
        } else if (datum.kind == DatumKind::Axis) {
            auto [start, end] = SpanAlong(origin, normal);
            if (IsOriginAxis(datum)) { // All three are as long as the longest, also in a flat model.
                start = std::min({low_.x, low_.y, low_.z});
                end = std::max({high_.x, high_.y, high_.z});
            }
            const Vec3 low = Plus(origin, normal, start);
            named = Plus(origin, normal, end);
            item.lines.emplace_back(low, named);
            cells->InsertNextCell({add(low), add(named)});
            data->SetPoints(points);
            data->SetLines(cells);
        } else {
            item.lines.emplace_back(origin, origin);
            cells->InsertNextCell({add(origin)});
            data->SetPoints(points);
            data->SetVerts(cells);
        }
        item.border = MakeActor(data);
        item.border->GetProperty()->SetPointSize(8.0F);
        item.border->GetProperty()->SetRenderPointsAsSpheres(true);
        renderer_->AddActor(item.border);
        if (item.fill) {
            renderer_->AddActor(item.fill);
        }
        if (datum.kind != DatumKind::Point) {
            item.label = vtkSmartPointer<vtkTextActor>::New();
            const bool isAxis = IsOriginAxis(datum); // The others have a name like a plane.
            item.label->SetInput(isAxis ? datum.name.substr(0, 1).c_str() : datum.name.c_str());
            item.label->GetPositionCoordinate()->SetCoordinateSystemToWorld();
            item.label->SetPosition(named.x, named.y);
            item.label->GetPositionCoordinate()->SetValue(named.x, named.y, named.z);
            item.label->PickableOff();
            auto* text = item.label->GetTextProperty();
            text->SetFontFamilyToArial();
            text->SetFontSize(isAxis ? 16 : 13);
            text->SetBold(isAxis);
            renderer_->AddViewProp(item.label);
        }
        items_.push_back(std::move(item));
    }
    if (!Has(selected_)) {
        selected_.clear();
    }
    Color();
}

void DatumLayer::Color() {
    for (const auto& item : items_) {
        const bool isSelected = item.datum.id == selected_ || (preview_ && item.datum.id == preview_->id);
        const bool isHover = item.datum.id == hover_;
        const Rgb color = isSelected || isHover ? inks_.chosen : ColorOf(item.datum, inks_);
        const int drawn = Draws(item) ? 1 : 0;
        item.border->SetVisibility(drawn);
        item.border->GetProperty()->SetColor(color[0], color[1], color[2]);
        item.border->GetProperty()->SetLineWidth(isSelected || isHover ? 3.0F : item.fill ? 1.5F : 2.0F);
        if (item.fill) {
            item.fill->SetVisibility(drawn);
            item.fill->GetProperty()->SetColor(color[0], color[1], color[2]);
            item.fill->GetProperty()->SetOpacity(isSelected ? 0.28 : isHover ? 0.22 : 0.10);
        }
        if (item.label) {
            item.label->SetVisibility(drawn);
            item.label->GetTextProperty()->SetColor(color[0], color[1], color[2]);
        }
    }
}

void DatumLayer::SetCounted(bool on) {
    for (const auto& item : items_) {
        item.border->SetUseBounds(on);
        if (item.fill) {
            item.fill->SetUseBounds(on);
        }
    }
}

DatumLayer::Hit DatumLayer::Pick(double x, double y, double radius) const {
    Hit line;
    Hit inside;
    vtkCamera* camera = renderer_->GetActiveCamera();
    const int height = renderer_->GetSize()[1];
    if (!camera || height <= 0) {
        return line;
    }
    const Ray ray = RayThrough(renderer_, x, y);
    std::array<double, 3> eye{};
    std::array<double, 3> forward{};
    camera->GetPosition(eye.data());
    camera->GetDirectionOfProjection(forward.data());
    const auto depthOf = [&](const Vec3& p) {
        return (p.x - eye[0]) * forward[0] + (p.y - eye[1]) * forward[1] + (p.z - eye[2]) * forward[2];
    };
    const bool isParallel = camera->GetParallelProjection() != 0;
    const auto pixel = [&](double depth) { // Its size there, in mm
        return 2.0 * (isParallel ? camera->GetParallelScale()
                                 : depth * std::tan(vtkMath::RadiansFromDegrees(camera->GetViewAngle()) / 2.0)) / height;
    };
    double closest = radius;
    for (const auto& item : items_) {
        if (!Draws(item) || (preview_ && item.datum.id == preview_->id) || (choosing_ && item.datum.kind != DatumKind::Plane)) {
            continue;
        }
        for (const auto& [a, b] : item.lines) {
            const auto [at, beside] = Nearest(ray, a, b);
            const double depth = depthOf(at);
            // A point is a larger target, because lines run through it.
            const double away = beside / pixel(depth) - (item.datum.kind == DatumKind::Point ? radius : 0.0);
            if ((isParallel || depth > 0.0) && away < closest) {
                closest = away;
                line = {item.datum.id, depth, true};
            }
        }
        if (item.datum.kind != DatumKind::Plane) {
            continue;
        }
        const auto& [origin, normal, right] = item.datum.place;
        const double facing = Dot(ray.along, normal);
        if (std::abs(facing) < 0.05) { // Seen from the side, only its border can be meant.
            continue;
        }
        const Vec3 at = Plus(ray.from, ray.along, Dot(Plus(origin, ray.from, -1.0), normal) / facing);
        const Vec3 offset = Plus(at, origin, -1.0);
        const double depth = depthOf(at);
        const auto isInside = [&](const Vec3& way) {
            const auto [start, end] = SpanAlong(origin, way);
            const double along = Dot(offset, way);
            return along >= start && along <= end;
        };
        if (isInside(right) && isInside(Cross(normal, right)) &&
            (isParallel || depth > 0.0) && (inside.id.empty() || depth < inside.depth)) {
            inside = {item.datum.id, depth, false};
        }
    }
    return line.id.empty() ? inside : line;
}

} // namespace spark3d::viewport
