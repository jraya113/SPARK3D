#include "ground_layer.hpp"

#include "thread_look.hpp"
#include "triangle_pixels.hpp"

#include <vtkActor.h>
#include <vtkCamera.h>
#include <vtkCellArray.h>
#include <vtkFloatArray.h>
#include <vtkIdList.h>
#include <vtkImageData.h>
#include <vtkMath.h>
#include <vtkMatrix4x4.h>
#include <vtkNew.h>
#include <vtkPlane.h>
#include <vtkPointData.h>
#include <vtkPoints.h>
#include <vtkPolyData.h>
#include <vtkPolyDataMapper.h>
#include <vtkProperty.h>
#include <vtkRenderer.h>
#include <vtkShaderProperty.h>
#include <vtkTexture.h>
#include <vtkUnsignedCharArray.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <utility>

namespace spark3d::viewport {

namespace {

using kernel::Vec3;

constexpr int kShadowSize = 384; // Pixels of the shadow, along each side
// How far the light leans: where a point throws its shadow, for each mm that it is above the floor.
constexpr double kLeanX = 0.30;
constexpr double kLeanY = 0.24;

vtkSmartPointer<vtkActor> MakeActor(vtkRenderer* renderer) {
    vtkNew<vtkPolyDataMapper> mapper;
    auto actor = vtkSmartPointer<vtkActor>::New();
    actor->SetMapper(mapper);
    actor->PickableOff();
    actor->UseBoundsOff();
    actor->ForceTranslucentOn();
    actor->GetProperty()->SetLighting(false);
    actor->VisibilityOff();
    renderer->AddActor(actor);
    return actor;
}

/// Points with a color that fades away towards the border of the floor.
struct FadingPoints {
    vtkNew<vtkPoints> points;
    vtkNew<vtkUnsignedCharArray> colors;
    std::array<unsigned char, 3> color{};
    double strength = 1.0;

    FadingPoints() { colors->SetNumberOfComponents(4); }
    vtkIdType Add(double x, double y, double z, double share) {
        const double left = std::clamp((1.0 - share) / 0.45, 0.0, 1.0);
        const std::array<unsigned char, 4> value{color[0], color[1], color[2],
                                                 static_cast<unsigned char>(std::lround(255.0 * strength * left * left * (3.0 - 2.0 * left)))};
        colors->InsertNextTypedTuple(value.data());
        return points->InsertNextPoint(x, y, z);
    }
};

/// Averages over a square, three times, which looks like a round blur.
void Blur(std::vector<float>& mask, int reach) {
    const auto pass = [&](bool across) {
        std::vector<float> next(mask.size());
        const auto at = [&](int line, int i) -> std::size_t {
            return across ? static_cast<std::size_t>(line) * kShadowSize + static_cast<std::size_t>(i)
                          : static_cast<std::size_t>(i) * kShadowSize + static_cast<std::size_t>(line);
        };
        for (int line = 0; line < kShadowSize; ++line) {
            double sum = 0.0;
            for (int i = -reach; i < kShadowSize; ++i) {
                sum += i + reach < kShadowSize ? mask[at(line, i + reach)] : 0.0F;
                sum -= i - reach - 1 >= 0 ? mask[at(line, i - reach - 1)] : 0.0F;
                if (i >= 0) {
                    next[at(line, i)] = static_cast<float>(sum / (2 * reach + 1));
                }
            }
        }
        mask = std::move(next);
    };
    for (int i = 0; i < 3; ++i) {
        pass(true);
        pass(false);
    }
}

} // namespace

double GridStep(double modelSize) {
    return std::pow(10.0, std::floor(std::log10(std::max(modelSize, 1.0) / 2.0)));
}

struct GroundLayer::Impl {
    vtkRenderer* renderer = nullptr;
    GroundAndShadows wanted;
    std::vector<vtkSmartPointer<FaceActor>> bodies;
    Cut cut;
    std::function<bool(const Vec3&)> isCutAway;
    bool changed = true;
    bool isDark = false; // The background
    bool isPaper = false;

    vtkSmartPointer<vtkActor> floor;
    vtkSmartPointer<vtkActor> minorLines;
    vtkSmartPointer<vtkActor> majorLines;
    vtkSmartPointer<vtkActor> shadow;
    vtkNew<vtkTexture> shadowPicture;
    std::vector<vtkSmartPointer<vtkActor>> mirrored;
    std::vector<vtkSmartPointer<vtkPlane>> mirroredPlanes;

    std::array<double, 6> model{0.0, -1.0, 0.0, -1.0, 0.0, -1.0}; // The box around the bodies
    double reach = 0.0;                                           // The radius of the floor

    [[nodiscard]] bool HasModel() const { return model[0] <= model[1]; }
    [[nodiscard]] double Level() const { return model[4]; }

    void RemoveMirrored() {
        for (const auto& actor : mirrored) {
            renderer->RemoveActor(actor);
        }
        mirrored.clear();
        mirroredPlanes.clear();
    }

    void Measure() {
        model = {1.0, -1.0, 1.0, -1.0, 1.0, -1.0};
        for (const auto& body : bodies) {
            const double* b = body->GetBounds();
            if (!b || !vtkMath::AreBoundsInitialized(b)) {
                continue;
            }
            const bool isFirst = !HasModel();
            for (std::size_t i = 0; i < 6; i += 2) {
                model[i] = isFirst ? b[i] : std::min(model[i], b[i]);
                model[i + 1] = isFirst ? b[i + 1] : std::max(model[i + 1], b[i + 1]);
            }
        }
        reach = HasModel() ? 1.6 * std::hypot(model[1] - model[0], model[3] - model[2], model[5] - model[4]) : 0.0;
    }

    void BuildFloor() {
        const double x0 = 0.5 * (model[0] + model[1]);
        const double y0 = 0.5 * (model[2] + model[3]);
        // A little lower than the model, so that a flat base and the floor don't flicker.
        const double z = Level() - 0.0010 * reach;

        FadingPoints disc;
        disc.color = isPaper ? std::array<unsigned char, 3>{238, 231, 214} : isDark ? std::array<unsigned char, 3>{70, 80, 94} : std::array<unsigned char, 3>{186, 198, 212};
        disc.strength = wanted.reflections ? 0.84 : 0.80;
        vtkNew<vtkCellArray> triangles;
        constexpr int kAround = 72;
        const std::array<double, 6> rings{0.0, 0.55, 0.66, 0.78, 0.9, 1.0};
        for (const double ring : rings) {
            for (int i = 0; i < kAround; ++i) {
                const double angle = 2.0 * std::numbers::pi * i / kAround;
                disc.Add(x0 + ring * reach * std::cos(angle), y0 + ring * reach * std::sin(angle), z, ring);
            }
        }
        for (vtkIdType ring = 0; ring + 1 < static_cast<vtkIdType>(rings.size()); ++ring) {
            for (vtkIdType i = 0; i < kAround; ++i) {
                const vtkIdType a = ring * kAround + i;
                const vtkIdType b = ring * kAround + (i + 1) % kAround;
                triangles->InsertNextCell({a, a + kAround, b + kAround});
                triangles->InsertNextCell({a, b + kAround, b});
            }
        }
        vtkNew<vtkPolyData> surface;
        surface->SetPoints(disc.points);
        surface->SetPolys(triangles);
        surface->GetPointData()->SetScalars(disc.colors);
        static_cast<vtkPolyDataMapper*>(floor->GetMapper())->SetInputData(surface);

        const double step = GridStep(0.2 * reach);
        for (const bool isMajor : {false, true}) {
            FadingPoints grid;
            grid.color = isPaper ? std::array<unsigned char, 3>{150, 142, 126} : isDark ? std::array<unsigned char, 3>{128, 140, 156} : std::array<unsigned char, 3>{112, 128, 150};
            grid.strength = isMajor ? 0.80 : 0.42;
            vtkNew<vtkCellArray> cells;
            const double spacing = isMajor ? 5.0 * step : step;
            for (const bool alongX : {false, true}) {
                const double middle = alongX ? y0 : x0;
                for (double at = std::ceil((middle - reach) / spacing) * spacing; at < middle + reach; at += spacing) {
                    if (!isMajor && std::abs(at / (5.0 * step) - std::round(at / (5.0 * step))) < 1.0e-6) {
                        continue; // A major line runs here.
                    }
                    const double half = std::sqrt(std::max(0.0, reach * reach - (at - middle) * (at - middle)));
                    constexpr int kPieces = 24;
                    cells->InsertNextCell(kPieces + 1);
                    for (int i = 0; i <= kPieces; ++i) {
                        const double along = half * (2.0 * i / kPieces - 1.0);
                        cells->InsertCellPoint(grid.Add(alongX ? x0 + along : at, alongX ? at : y0 + along, z + 0.0002 * reach,
                                                        std::hypot(along, at - middle) / reach));
                    }
                }
            }
            vtkNew<vtkPolyData> lines;
            lines->SetPoints(grid.points);
            lines->SetLines(cells);
            lines->GetPointData()->SetScalars(grid.colors);
            const auto& actor = isMajor ? majorLines : minorLines;
            static_cast<vtkPolyDataMapper*>(actor->GetMapper())->SetInputData(lines);
        }
    }

    void BuildMirrored() {
        const double level = Level();
        for (vtkPlane* plane : cut.planes) {
            auto other = vtkSmartPointer<vtkPlane>::New();
            const double* o = plane->GetOrigin();
            const double* n = plane->GetNormal();
            other->SetOrigin(o[0], o[1], 2.0 * level - o[2]);
            other->SetNormal(n[0], n[1], -n[2]);
            mirroredPlanes.push_back(other);
        }
        vtkNew<vtkMatrix4x4> mirror;
        mirror->SetElement(2, 2, -1.0);
        mirror->SetElement(2, 3, 2.0 * level);
        for (const auto& body : bodies) {
            auto* source = vtkPolyDataMapper::SafeDownCast(body->GetMapper());
            if (!source || !source->GetInput()) {
                continue;
            }
            vtkNew<vtkPolyDataMapper> mapper;
            mapper->SetInputData(source->GetInput());
            ConnectThreads(mapper);
            mapper->SetScalarVisibility(source->GetScalarVisibility());
            mapper->SetLookupTable(source->GetLookupTable());
            mapper->SetScalarRange(source->GetScalarRange());
            auto actor = vtkSmartPointer<vtkActor>::New();
            actor->SetMapper(mapper);
            actor->SetProperty(body->GetProperty());
            vtkNew<vtkMatrix4x4> place;
            vtkMatrix4x4::Multiply4x4(mirror, body->GetMatrix(), place);
            actor->SetUserMatrix(place);
            actor->PickableOff();
            actor->UseBoundsOff();
            actor->GetShaderProperty()->DeepCopy(body->GetShaderProperty());
            Cut other{{}, cut.either};
            for (const auto& plane : mirroredPlanes) {
                other.planes.push_back(plane);
            }
            CutActor(actor, other);
            renderer->AddActor(actor);
            mirrored.push_back(actor);
        }
    }

    void BuildShadow() {
        const double level = Level();
        const double height = std::max(model[5] - level, 1.0e-6);
        const double margin = 0.16 * std::max({model[1] - model[0], model[3] - model[2], 0.4 * height});
        const double left = model[0] - margin;
        const double bottom = model[2] - margin;
        const double width = model[1] + kLeanX * height + margin - left;
        const double depth = model[3] + kLeanY * height + margin - bottom;
        const double side = std::max(width, depth);
        const double scale = kShadowSize / side;
        std::vector<float> mask(static_cast<std::size_t>(kShadowSize) * kShadowSize, 0.0F);

        vtkNew<vtkIdList> ids;
        for (const auto& body : bodies) {
            auto* mapper = vtkPolyDataMapper::SafeDownCast(body->GetMapper());
            vtkPolyData* mesh = mapper ? mapper->GetInput() : nullptr;
            if (!mesh || !mesh->GetPolys()) {
                continue;
            }
            const double* m = body->GetMatrix()->GetData();
            // The place of each point in the picture of the shadow, and its height
            std::vector<Vec3> flat(static_cast<std::size_t>(mesh->GetNumberOfPoints()));
            for (std::size_t i = 0; i < flat.size(); ++i) {
                std::array<double, 3> p{};
                mesh->GetPoint(static_cast<vtkIdType>(i), p.data());
                const auto row = [&](std::size_t r) { return m[4 * r] * p[0] + m[4 * r + 1] * p[1] + m[4 * r + 2] * p[2] + m[4 * r + 3]; };
                const double up = row(2) - level;
                flat[i] = {(row(0) + kLeanX * up - left) * scale, (row(1) + kLeanY * up - bottom) * scale, up};
            }
            auto* cells = mesh->GetPolys();
            for (cells->InitTraversal(); cells->GetNextCell(ids) != 0;) {
                if (ids->GetNumberOfIds() != 3) {
                    continue;
                }
                const Vec3& a = flat[static_cast<std::size_t>(ids->GetId(0))];
                const Vec3& b = flat[static_cast<std::size_t>(ids->GetId(1))];
                const Vec3& c = flat[static_cast<std::size_t>(ids->GetId(2))];
                ForEachPixel(a, b, c, kShadowSize, [&](int x, int y, double up) {
                    if (isCutAway && !cut.planes.empty() &&
                        isCutAway({(x + 0.5) / scale + left - kLeanX * up, (y + 0.5) / scale + bottom - kLeanY * up, up + level})) {
                        return;
                    }
                    // The higher, the fainter
                    const float dark = static_cast<float>(1.0 - 0.45 * std::clamp(up / height, 0.0, 1.0));
                    float& pixel = mask[static_cast<std::size_t>(y) * kShadowSize + static_cast<std::size_t>(x)];
                    pixel = std::max(pixel, dark);
                });
            }
        }
        std::vector<float> wide = mask;
        Blur(mask, 2);
        Blur(wide, 9);
        vtkNew<vtkImageData> image;
        image->SetDimensions(kShadowSize, kShadowSize, 1);
        image->AllocateScalars(VTK_UNSIGNED_CHAR, 4);
        auto* pixel = static_cast<unsigned char*>(image->GetScalarPointer());
        for (std::size_t i = 0; i < mask.size(); ++i) {
            const float dark = 0.5F * mask[i] + 0.5F * wide[i];
            *pixel++ = 24;
            *pixel++ = 28;
            *pixel++ = 38;
            *pixel++ = static_cast<unsigned char>(std::lround(255.0F * 0.72F * std::clamp(dark, 0.0F, 1.0F)));
        }
        shadowPicture->SetInputData(image);
        shadowPicture->InterpolateOn();
        shadowPicture->EdgeClampOn();

        const double z = level - 0.0005 * reach;
        vtkNew<vtkPoints> points;
        vtkNew<vtkFloatArray> places;
        places->SetNumberOfComponents(2);
        for (const auto& [u, v] : {std::pair{0.0F, 0.0F}, {1.0F, 0.0F}, {1.0F, 1.0F}, {0.0F, 1.0F}}) {
            points->InsertNextPoint(left + side * static_cast<double>(u), bottom + side * static_cast<double>(v), z);
            const std::array<float, 2> place{u, v};
            places->InsertNextTypedTuple(place.data());
        }
        vtkNew<vtkCellArray> square;
        square->InsertNextCell({0, 1, 2, 3});
        vtkNew<vtkPolyData> data;
        data->SetPoints(points);
        data->SetPolys(square);
        data->GetPointData()->SetTCoords(places);
        static_cast<vtkPolyDataMapper*>(shadow->GetMapper())->SetInputData(data);
    }
};

GroundLayer::GroundLayer(vtkRenderer* renderer)
    : impl_(std::make_unique<Impl>()) {
    impl_->renderer = renderer;
    impl_->floor = MakeActor(renderer);
    impl_->minorLines = MakeActor(renderer);
    impl_->majorLines = MakeActor(renderer);
    impl_->shadow = MakeActor(renderer);
    impl_->shadow->SetTexture(impl_->shadowPicture);
}

GroundLayer::~GroundLayer() = default;

void GroundLayer::Set(const GroundAndShadows& wanted) {
    impl_->wanted = wanted;
    impl_->changed = true;
}

void GroundLayer::SetBodies(std::vector<vtkSmartPointer<FaceActor>> bodies, const Cut& cut,
                            std::function<bool(const Vec3&)> isCutAway) {
    impl_->bodies = std::move(bodies);
    impl_->cut = cut;
    impl_->isCutAway = std::move(isCutAway);
    impl_->changed = true;
}

bool GroundLayer::BeforeRender() {
    auto& impl = *impl_;
    const bool hasFaces = std::any_of(impl.bodies.begin(), impl.bodies.end(), [](const auto& body) { return body->IsDrawn(); });
    const bool hasShadow = impl.wanted.groundShadow && hasFaces;
    const bool hasFloor = impl.wanted.ground || impl.wanted.reflections; // Without its grid for reflections alone
    const bool hasMirror = impl.wanted.reflections && hasFaces;
    std::array<double, 3> back{};
    impl.renderer->GetBackground(back.data());
    const bool isDark = (back[0] + back[1] + back[2]) / 3.0 < 0.45;
    const bool isPaper = impl.renderer->GetTexturedBackground();
    if (impl.changed || isDark != impl.isDark || isPaper != impl.isPaper) {
        impl.isDark = isDark;
        impl.isPaper = isPaper;
        impl.changed = false;
        impl.RemoveMirrored();
        if (hasFloor || hasShadow) {
            impl.Measure();
            if (impl.HasModel()) {
                impl.BuildFloor();
                if (hasMirror) {
                    impl.BuildMirrored();
                }
                if (hasShadow) {
                    impl.BuildShadow();
                }
            }
        }
    }
    bool isAbove = false;
    if (vtkCamera* camera = impl.renderer->GetActiveCamera(); camera && impl.HasModel()) {
        isAbove = camera->GetParallelProjection() != 0 ? camera->GetDirectionOfProjection()[2] < -1.0e-6
                                                       : camera->GetPosition()[2] > impl.Level();
    }
    const int isShown = hasFloor && isAbove ? 1 : 0;
    impl.floor->SetVisibility(isShown);
    for (vtkActor* actor : {impl.minorLines.Get(), impl.majorLines.Get()}) {
        actor->SetVisibility(impl.wanted.ground && isAbove ? 1 : 0);
    }
    impl.shadow->SetVisibility(hasShadow && isAbove ? 1 : 0);
    for (const auto& actor : impl.mirrored) {
        actor->SetVisibility(isShown);
    }
    return isAbove && (hasFloor || hasShadow);
}

std::array<double, 6> GroundLayer::Box() const {
    const auto& box = impl_->model;
    const double x = 0.5 * (box[0] + box[1]);
    const double y = 0.5 * (box[2] + box[3]);
    const double r = impl_->reach;
    return {x - r, x + r, y - r, y + r, box[4] - (impl_->mirrored.empty() ? 0.01 * r : box[5] - box[4]), box[5]};
}

} // namespace spark3d::viewport
