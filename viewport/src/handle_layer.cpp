#include "handle_layer.hpp"

#include <vtkActor.h>
#include <vtkCamera.h>
#include <vtkCellArray.h>
#include <vtkMath.h>
#include <vtkMatrix4x4.h>
#include <vtkNew.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace spark3d::viewport {

namespace {

using kernel::Vec3;

// In pixels of an ordinary screen
constexpr double kLength = 58.0;
constexpr double kHead = 22.0;
constexpr double kHeadRadius = 8.0;
constexpr double kShaftRadius = 2.6;
constexpr double kReach = 11.0; // How far beside it a click may land
constexpr int kSides = 20;

Vec3 Plus(const Vec3& a, const Vec3& b, double t) {
    return {a.x + b.x * t, a.y + b.y * t, a.z + b.z * t};
}
double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
double Length(const Vec3& a) {
    return std::sqrt(Dot(a, a));
}
Vec3 Unit(const Vec3& a) {
    const double length = Length(a);
    return length > 0.0 ? Vec3{a.x / length, a.y / length, a.z / length} : Vec3{0.0, 0.0, 1.0};
}

/// `a` turned around `axis`, which it stands on.
Vec3 Turned(const Vec3& a, const Vec3& axis, double degrees) {
    const double angle = vtkMath::RadiansFromDegrees(degrees);
    const Vec3 across = Cross(axis, a);
    return {a.x * std::cos(angle) + across.x * std::sin(angle), a.y * std::cos(angle) + across.y * std::sin(angle),
            a.z * std::cos(angle) + across.z * std::sin(angle)};
}

/// An arrow along X that starts at the origin, with a size of one for each pixel.
vtkSmartPointer<vtkPolyData> MakeArrow() {
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> cells;
    const auto ring = [&](double x, double radius) {
        const vtkIdType first = points->GetNumberOfPoints();
        for (int i = 0; i < kSides; ++i) {
            const double angle = 2.0 * std::numbers::pi * i / kSides;
            points->InsertNextPoint(x, radius * std::cos(angle), radius * std::sin(angle));
        }
        return first;
    };
    const auto join = [&](vtkIdType a, vtkIdType b) {
        for (int i = 0; i < kSides; ++i) {
            const int next = (i + 1) % kSides;
            cells->InsertNextCell({a + i, a + next, b + next, b + i});
        }
    };
    const vtkIdType start = ring(0.0, kShaftRadius);
    const vtkIdType neck = ring(kLength - kHead, kShaftRadius);
    const vtkIdType wide = ring(kLength - kHead, kHeadRadius);
    const vtkIdType tip = ring(kLength, 0.01);
    join(start, neck);
    join(neck, wide);
    join(wide, tip);
    auto data = vtkSmartPointer<vtkPolyData>::New();
    data->SetPoints(points);
    data->SetPolys(cells);
    return data;
}

} // namespace

Vec3 Handle::Place() const {
    if (kind == Kind::Angle) {
        return Plus(origin, Turned(arm, direction, atOrigin ? 0.0 : value), 1.0);
    }
    return atOrigin ? origin : Plus(origin, direction, value * travel);
}

Vec3 Handle::Way() const {
    const double turn = value < 0.0 ? -1.0 : 1.0;
    if (kind == Kind::Angle) {
        return Unit(Plus({}, Cross(direction, Turned(arm, direction, atOrigin ? 0.0 : value)), turn));
    }
    return Plus({}, direction, value * travel < 0.0 || (value == 0.0 && travel < 0.0) ? -1.0 : 1.0);
}

double DragStep(double pixelSize) {
    if (!(pixelSize > 0.0)) {
        return 1.0;
    }
    const double power = std::pow(10.0, std::floor(std::log10(pixelSize)));
    for (const double step : {1.0, 2.0, 5.0}) {
        if (step * power >= pixelSize) {
            return step * power;
        }
    }
    return 10.0 * power;
}

HandleLayer::HandleLayer(vtkRenderer* renderer)
    : renderer_(renderer) {}

HandleLayer::~HandleLayer() {
    Set({});
}

void HandleLayer::Set(const std::vector<Handle>& handles) {
    handles_ = handles;
    while (actors_.size() > handles_.size()) {
        renderer_->RemoveActor(actors_.back());
        actors_.pop_back();
    }
    while (actors_.size() < handles_.size()) {
        vtkNew<vtkPolyDataMapper> mapper;
        mapper->SetInputData(MakeArrow());
        // In front of the model, which it would often be hidden by
        mapper->SetResolveCoincidentTopologyToPolygonOffset();
        mapper->SetRelativeCoincidentTopologyPolygonOffsetParameters(0.0, -66000.0);
        auto actor = vtkSmartPointer<vtkActor>::New();
        actor->SetMapper(mapper);
        actor->PickableOff();
        actor->UseBoundsOff();
        actor->GetProperty()->SetAmbient(0.55);
        actor->GetProperty()->SetDiffuse(0.45);
        renderer_->AddActor(actor);
        actors_.push_back(actor);
    }
    if (!Find(hover_)) {
        hover_.clear();
    }
    if (!Find(grabbed_)) {
        grabbed_.clear();
    }
    Place(scale_);
    Color();
}

void HandleLayer::Color() {
    for (std::size_t i = 0; i < handles_.size(); ++i) {
        const bool isActive = handles_[i].id == hover_ || handles_[i].id == grabbed_;
        actors_[i]->GetProperty()->SetColor(isActive ? 1.0 : 0.96, isActive ? 0.86 : 0.62, isActive ? 0.20 : 0.10);
    }
}

void HandleLayer::Place(double scale) {
    scale_ = scale;
    for (std::size_t i = 0; i < handles_.size(); ++i) {
        const Vec3 at = handles_[i].Place();
        const Vec3 x = handles_[i].Way();
        const Vec3 y = Unit(Cross(std::abs(x.z) < 0.9 ? Vec3{0.0, 0.0, 1.0} : Vec3{1.0, 0.0, 0.0}, x));
        const Vec3 z = Cross(x, y);
        const double size = PixelAt(at) * scale_;
        vtkNew<vtkMatrix4x4> place;
        int column = 0;
        for (const Vec3& axis : {x, y, z}) {
            place->SetElement(0, column, axis.x * size);
            place->SetElement(1, column, axis.y * size);
            place->SetElement(2, column, axis.z * size);
            ++column;
        }
        place->SetElement(0, 3, at.x);
        place->SetElement(1, 3, at.y);
        place->SetElement(2, 3, at.z);
        actors_[i]->SetUserMatrix(place);
    }
}

bool HandleLayer::SetHover(const std::string& id) {
    if (hover_ == id) {
        return false;
    }
    hover_ = id;
    Color();
    return true;
}

const Handle* HandleLayer::Find(const std::string& id) const {
    const auto it = std::find_if(handles_.begin(), handles_.end(), [&](const auto& handle) { return handle.id == id; });
    return it == handles_.end() ? nullptr : &*it;
}

double HandleLayer::PixelAt(const Vec3& point) const {
    vtkCamera* camera = renderer_->GetActiveCamera();
    const int height = std::max(1, renderer_->GetSize()[1]);
    if (camera->GetParallelProjection() != 0) {
        return 2.0 * camera->GetParallelScale() / height;
    }
    std::array<double, 3> eye{};
    std::array<double, 3> forward{};
    camera->GetPosition(eye.data());
    camera->GetDirectionOfProjection(forward.data());
    const double depth = (point.x - eye[0]) * forward[0] + (point.y - eye[1]) * forward[1] + (point.z - eye[2]) * forward[2];
    return 2.0 * std::max(depth, 1.0e-6) * std::tan(vtkMath::RadiansFromDegrees(camera->GetViewAngle()) / 2.0) / height;
}

std::array<double, 2> HandleLayer::ToScreen(const Vec3& point) const {
    std::array<double, 3> at{};
    renderer_->SetWorldPoint(point.x, point.y, point.z, 1.0);
    renderer_->WorldToDisplay();
    renderer_->GetDisplayPoint(at.data());
    return {at[0], at[1]};
}

std::string HandleLayer::Pick(double x, double y) const {
    std::string best;
    double nearest = kReach * scale_;
    for (const auto& handle : handles_) {
        const Vec3 from = handle.Place();
        const auto a = ToScreen(from);
        const auto b = ToScreen(Plus(from, handle.Way(), kLength * scale_ * PixelAt(from)));
        const double along[2] = {b[0] - a[0], b[1] - a[1]};
        const double length = along[0] * along[0] + along[1] * along[1];
        const double t = length > 0.0 ? std::clamp(((x - a[0]) * along[0] + (y - a[1]) * along[1]) / length, 0.0, 1.0) : 0.0;
        const double away = std::hypot(x - a[0] - t * along[0], y - a[1] - t * along[1]);
        if (away < nearest) {
            nearest = away;
            best = handle.id;
        }
    }
    return best;
}

std::optional<std::array<double, 2>> HandleLayer::MiddleOf(const std::string& id) const {
    const Handle* handle = Find(id);
    if (!handle) {
        return std::nullopt;
    }
    const Vec3 from = handle->Place();
    return ToScreen(Plus(from, handle->Way(), 0.5 * kLength * scale_ * PixelAt(from)));
}

double HandleLayer::PixelSize(const std::string& id) const {
    const Handle* handle = Find(id);
    if (!handle) {
        return 0.0;
    }
    const double pixel = PixelAt(handle->Place());
    if (handle->kind == Handle::Kind::Angle) {
        return vtkMath::DegreesFromRadians(pixel / std::max(Length(handle->arm), pixel));
    }
    return pixel / std::max(std::abs(handle->travel), 1.0e-6);
}

double HandleLayer::Reading(const Handle& handle, double x, double y) const {
    const auto toWorld = [&](double z) {
        renderer_->SetDisplayPoint(x, y, z);
        renderer_->DisplayToWorld();
        std::array<double, 4> at{};
        renderer_->GetWorldPoint(at.data());
        return Vec3{at[0] / at[3], at[1] / at[3], at[2] / at[3]};
    };
    const Vec3 eye = toWorld(0.0);
    const Vec3 sight = Unit(Plus(toWorld(1.0), eye, -1.0));
    const Vec3 between = Plus(eye, handle.origin, -1.0);
    if (handle.kind == Handle::Kind::Angle) {
        const double facing = Dot(sight, handle.direction);
        if (std::abs(facing) < 0.05) {
            // Seen from the side, the pointer goes around the front of the circle.
            return vtkMath::DegreesFromRadians(PixelAt(handle.Place()) / std::max(Length(handle.arm), 1.0e-9)) * x;
        }
        const Vec3 at = Plus(between, sight, -Dot(between, handle.direction) / facing);
        const Vec3 right = Unit(handle.arm);
        return vtkMath::DegreesFromRadians(std::atan2(Dot(at, Cross(handle.direction, right)), Dot(at, right)));
    }
    // The point of the line that is nearest to the line of sight
    const double lean = Dot(handle.direction, sight);
    const double spread = 1.0 - lean * lean;
    if (spread < 0.003) {
        return PixelAt(handle.Place()) * y; // Seen from its end, so up and down has to do.
    }
    return (Dot(between, handle.direction) - lean * Dot(between, sight)) / spread;
}

bool HandleLayer::Grab(double x, double y) {
    const std::string id = Pick(x, y);
    const Handle* handle = Find(id);
    if (!handle) {
        return false;
    }
    grabbed_ = id;
    startValue_ = handle->value;
    startReading_ = Reading(*handle, x, y);
    lastReading_ = startReading_;
    turned_ = 0.0;
    Color();
    return true;
}

double HandleLayer::DragTo(double x, double y) {
    const Handle* handle = Find(grabbed_);
    if (!handle) {
        return 0.0;
    }
    const double now = Reading(*handle, x, y);
    if (handle->kind == Handle::Kind::Distance) {
        return startValue_ + (now - startReading_) / handle->travel;
    }
    double step = now - lastReading_;
    step -= 360.0 * std::round(step / 360.0);
    lastReading_ = now;
    turned_ += step;
    return startValue_ + turned_ / handle->travel;
}

} // namespace spark3d::viewport
