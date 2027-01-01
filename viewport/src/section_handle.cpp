#include "section_handle.hpp"

#include "overlay_prop.hpp"

#include <vtkActor.h>
#include <vtkCamera.h>
#include <vtkCellArray.h>
#include <vtkMath.h>
#include <vtkOpenGLRenderer.h>
#include <vtkOpenGLState.h>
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

constexpr double kArrowPixels = 78.0;
constexpr double kKnobPixels = 8.0;

Vec3 Plus(const Vec3& a, const Vec3& b, double t) {
    return {a.x + b.x * t, a.y + b.y * t, a.z + b.z * t};
}
double Dot(const Vec3& a, const Vec3& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
Vec3 Cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

vtkSmartPointer<vtkActor> MakeActor() {
    vtkNew<vtkPolyDataMapper> mapper;
    mapper->ScalarVisibilityOff();
    mapper->SetVBOShiftScaleMethod(vtkPolyDataMapper::DISABLE_SHIFT_SCALE); // Or Android moves the lines away from the faces.
    auto actor = vtkSmartPointer<vtkActor>::New();
    actor->SetMapper(mapper);
    actor->PickableOff();
    actor->UseBoundsOff();
    actor->GetProperty()->SetLighting(false);
    actor->VisibilityOff();
    return actor;
}

void Show(vtkActor* actor, vtkPoints* points, vtkCellArray* lines, vtkCellArray* faces) {
    vtkNew<vtkPolyData> data;
    data->SetPoints(points);
    if (lines) {
        data->SetLines(lines);
    }
    if (faces) {
        data->SetPolys(faces);
    }
    static_cast<vtkPolyDataMapper*>(actor->GetMapper())->SetInputData(data);
}

std::array<double, 2> OnScreen(vtkRenderer* renderer, const Vec3& p) {
    std::array<double, 3> at{};
    renderer->SetWorldPoint(p.x, p.y, p.z, 1.0);
    renderer->WorldToDisplay();
    renderer->GetDisplayPoint(at.data());
    return {at[0], at[1]};
}

double FromLine(const std::array<double, 2>& p, const std::array<double, 2>& a, const std::array<double, 2>& b) {
    const double x = b[0] - a[0];
    const double y = b[1] - a[1];
    const double length = x * x + y * y;
    const double t = length > 0.0 ? std::clamp(((p[0] - a[0]) * x + (p[1] - a[1]) * y) / length, 0.0, 1.0) : 0.0;
    return std::hypot(p[0] - a[0] - t * x, p[1] - a[1] - t * y);
}

struct Ray {
    Vec3 from{};
    Vec3 along{};
};

Ray RayThrough(vtkRenderer* renderer, const std::array<double, 2>& at) {
    const auto world = [&](double z) {
        renderer->SetDisplayPoint(at[0], at[1], z);
        renderer->DisplayToWorld();
        std::array<double, 4> p{};
        renderer->GetWorldPoint(p.data());
        return Vec3{p[0] / p[3], p[1] / p[3], p[2] / p[3]};
    };
    const Vec3 from = world(0.0);
    const Vec3 way = Plus(world(1.0), from, -1.0);
    const double length = std::max(std::sqrt(Dot(way, way)), 1.0e-12);
    return {from, {way.x / length, way.y / length, way.z / length}};
}

double PixelAt(vtkRenderer* renderer, const Vec3& p) {
    vtkCamera* camera = renderer->GetActiveCamera();
    const int height = std::max(renderer->GetSize()[1], 1);
    if (camera->GetParallelProjection() != 0) {
        return 2.0 * camera->GetParallelScale() / height;
    }
    const double* eye = camera->GetPosition();
    const double* forward = camera->GetDirectionOfProjection();
    const double depth = (p.x - eye[0]) * forward[0] + (p.y - eye[1]) * forward[1] + (p.z - eye[2]) * forward[2];
    return 2.0 * std::max(depth, 1.0e-6) * std::tan(vtkMath::RadiansFromDegrees(camera->GetViewAngle()) / 2.0) / height;
}

} // namespace

SectionHandle::SectionHandle(vtkRenderer* renderer)
    : renderer_(renderer), sheet_(MakeActor()), border_(MakeActor()), overlay_(vtkSmartPointer<OverlayProp>::New()) {
    sheet_->GetProperty()->SetColor(0.20, 0.55, 0.90);
    sheet_->GetProperty()->SetOpacity(0.10);
    border_->GetProperty()->SetColor(0.10, 0.42, 0.80);
    border_->GetProperty()->SetLineWidth(1.5F);
    sheet_->VisibilityOff();
    border_->VisibilityOff();
    renderer_->AddActor(sheet_);
    renderer_->AddActor(border_);
    for (auto& grip : grips_) {
        grip = MakeActor();
        grip->GetProperty()->SetLineWidth(3.0F);
    }
    overlay_->PickableOff();
    overlay_->UseBoundsOff();
    overlay_->VisibilityOff();
    overlay_->draw = [this](vtkViewport* view) {
        auto* gl = vtkOpenGLRenderer::SafeDownCast(view);
        if (!gl || !plane_) {
            return;
        }
        // The grips stay in sight inside the model.
        constexpr unsigned int kAlways = 0x0207;
        constexpr unsigned int kLessOrEqual = 0x0203;
        gl->GetState()->vtkglDepthFunc(kAlways);
        for (const auto& grip : grips_) {
            if (grip->GetVisibility() != 0) {
                grip->RenderOpaqueGeometry(view);
            }
        }
        gl->GetState()->vtkglDepthFunc(kLessOrEqual);
    };
    renderer_->AddViewProp(overlay_);
}

SectionHandle::~SectionHandle() {
    overlay_->draw = nullptr;
}

void SectionHandle::Set(const std::optional<kernel::Plane3>& plane, bool turns, double size) {
    plane_ = plane;
    turns_ = turns;
    size_ = size;
    hover_ = plane ? hover_ : SectionGrip::None;
    for (vtkActor* actor : {sheet_.Get(), border_.Get()}) {
        actor->SetVisibility(plane ? 1 : 0);
    }
    overlay_->SetVisibility(plane ? 1 : 0);
    grips_[0]->SetVisibility(plane && !turns ? 1 : 0);
    grips_[1]->SetVisibility(plane && turns ? 1 : 0);
    grips_[2]->SetVisibility(plane && turns ? 1 : 0);
    if (!plane) {
        return;
    }
    const auto& [origin, normal, right] = *plane;
    const Vec3 up = Cross(normal, right);
    vtkNew<vtkPoints> points;
    vtkNew<vtkCellArray> lines;
    vtkNew<vtkCellArray> faces;
    const Vec3 sheet = Plus(origin, normal, 0.002 * size); // Clear of the cut surface, so that the two don't flicker
    lines->InsertNextCell({0, 1, 2, 3, 0});
    faces->InsertNextCell({0, 1, 2, 3});
    for (const auto& [u, v] : {std::pair{-0.5, -0.5}, {0.5, -0.5}, {0.5, 0.5}, {-0.5, 0.5}}) {
        const Vec3 p = Plus(Plus(sheet, right, u * size), up, v * size);
        points->InsertNextPoint(p.x, p.y, p.z);
    }
    Show(sheet_, points, nullptr, faces);
    Show(border_, points, lines, nullptr);
}

std::array<Vec3, 2> SectionHandle::PlaceOf(SectionGrip grip) const {
    const auto& [origin, normal, right] = *plane_;
    if (grip == SectionGrip::Move) {
        return {origin, Plus(origin, normal, kArrowPixels * PixelAt(renderer_, origin))};
    }
    const Vec3 way = grip == SectionGrip::TurnAlong ? Cross(normal, right) : right;
    const Vec3 at = Plus(origin, way, 0.34 * size_); // In sight when the whole model is
    return {at, at};
}

SectionGrip SectionHandle::Pick(double x, double y, double reach) const {
    if (!plane_) {
        return SectionGrip::None;
    }
    const auto hits = [&](SectionGrip grip, double radius) {
        const auto [a, b] = PlaceOf(grip);
        return FromLine({x, y}, OnScreen(renderer_, a), OnScreen(renderer_, b)) <= radius;
    };
    if (!turns_) {
        return hits(SectionGrip::Move, reach) ? SectionGrip::Move : SectionGrip::None;
    }
    for (const SectionGrip grip : {SectionGrip::TurnAlong, SectionGrip::TurnAcross}) {
        if (hits(grip, reach + kKnobPixels)) {
            return grip;
        }
    }
    return SectionGrip::None;
}

bool SectionHandle::SetHover(SectionGrip grip) {
    if (hover_ == grip) {
        return false;
    }
    hover_ = grip;
    return true;
}

void SectionHandle::BeforeRender() {
    if (!plane_) {
        return;
    }
    const auto color = [this](vtkActor* actor, SectionGrip grip) {
        const bool lit = grip == hover_;
        actor->GetProperty()->SetColor(lit ? 1.0 : 0.95, lit ? 0.80 : 0.55, lit ? 0.25 : 0.05);
    };
    color(grips_[0], SectionGrip::Move);
    color(grips_[1], SectionGrip::TurnAlong);
    color(grips_[2], SectionGrip::TurnAcross);
    const auto& [origin, normal, right] = *plane_;
    const Vec3 up = Cross(normal, right);
    constexpr int kAround = 20;
    if (!turns_) {
        const auto [start, end] = PlaceOf(SectionGrip::Move);
        const double pixel = PixelAt(renderer_, origin);
        const Vec3 neck = Plus(end, normal, -22.0 * pixel);
        vtkNew<vtkPoints> points;
        vtkNew<vtkCellArray> lines;
        vtkNew<vtkCellArray> faces;
        points->InsertNextPoint(start.x, start.y, start.z);
        points->InsertNextPoint(neck.x, neck.y, neck.z);
        points->InsertNextPoint(end.x, end.y, end.z);
        lines->InsertNextCell({0, 1});
        for (int i = 0; i < kAround; ++i) {
            const double angle = 2.0 * std::numbers::pi * i / kAround;
            const Vec3 p = Plus(Plus(neck, right, 8.0 * pixel * std::cos(angle)), up, 8.0 * pixel * std::sin(angle));
            points->InsertNextPoint(p.x, p.y, p.z);
            const vtkIdType next = (i + 1) % kAround;
            faces->InsertNextCell({2, 3 + i, 3 + next});
            faces->InsertNextCell({1, 3 + next, 3 + i});
        }
        Show(grips_[0], points, lines, faces);
        return;
    }
    for (const SectionGrip grip : {SectionGrip::TurnAlong, SectionGrip::TurnAcross}) {
        const Vec3 middle = PlaceOf(grip)[0];
        const double radius = kKnobPixels * PixelAt(renderer_, middle);
        vtkCamera* camera = renderer_->GetActiveCamera();
        const double* f = camera->GetDirectionOfProjection();
        const double* v = camera->GetViewUp();
        Vec3 across = Cross({f[0], f[1], f[2]}, {v[0], v[1], v[2]});
        across = Plus({}, across, 1.0 / std::max(std::sqrt(Dot(across, across)), 1.0e-9));
        const Vec3 upward = Cross(across, {f[0], f[1], f[2]});
        vtkNew<vtkPoints> points;
        vtkNew<vtkCellArray> faces;
        faces->InsertNextCell(kAround);
        for (int i = 0; i < kAround; ++i) {
            const double angle = 2.0 * std::numbers::pi * i / kAround;
            const Vec3 p = Plus(Plus(middle, across, radius * std::cos(angle)), upward, radius * std::sin(angle));
            faces->InsertCellPoint(points->InsertNextPoint(p.x, p.y, p.z));
        }
        Show(grips_[grip == SectionGrip::TurnAlong ? 1 : 2], points, nullptr, faces);
    }
}

std::optional<double> DragOfSection(vtkRenderer* renderer, const kernel::Plane3& start, SectionGrip grip,
                                    const std::array<double, 2>& from, const std::array<double, 2>& to) {
    const auto& [origin, normal, right] = start;
    if (grip == SectionGrip::Move) {
        // The point of the normal that is closest to the line of sight
        const auto along = [&](const std::array<double, 2>& at) -> std::optional<double> {
            const Ray ray = RayThrough(renderer, at);
            const double lean = Dot(ray.along, normal);
            const double spread = 1.0 - lean * lean;
            if (spread < 1.0e-3) {
                return std::nullopt;
            }
            const Vec3 between = Plus(origin, ray.from, -1.0);
            return (lean * Dot(between, ray.along) - Dot(between, normal)) / spread;
        };
        const auto a = along(from);
        const auto b = along(to);
        return a && b ? std::optional(*b - *a) : std::nullopt;
    }
    if (grip == SectionGrip::None) {
        return std::nullopt;
    }
    const Vec3 up = Cross(normal, right);
    const Vec3 axis = grip == SectionGrip::TurnAlong ? right : up;
    const Vec3 zero = grip == SectionGrip::TurnAlong ? up : right; // Where the knob is
    const Vec3 side = Cross(axis, zero);
    const auto angle = [&](const std::array<double, 2>& at) -> std::optional<double> {
        const Ray ray = RayThrough(renderer, at);
        const double facing = Dot(ray.along, axis);
        if (std::abs(facing) < 0.05) {
            return std::nullopt;
        }
        const Vec3 p = Plus(ray.from, ray.along, Dot(Plus(origin, ray.from, -1.0), axis) / facing);
        const Vec3 way = Plus(p, origin, -1.0);
        return vtkMath::DegreesFromRadians(std::atan2(Dot(way, side), Dot(way, zero)));
    };
    const auto a = angle(from);
    const auto b = angle(to);
    if (!a || !b) {
        return std::nullopt;
    }
    return std::remainder(*b - *a, 360.0);
}

} // namespace spark3d::viewport
