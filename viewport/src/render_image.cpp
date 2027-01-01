#include "spark3d/viewport/render_image.hpp"

#include "spark3d/viewport/model_scene.hpp"
#include "spark3d/viewport/pbr_materials.hpp"

#include <vtkCamera.h>
#include <vtkNew.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <vtkUnsignedCharArray.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace spark3d::viewport {

struct PicturePainter::Impl {
    vtkNew<vtkRenderWindow> window;
    vtkNew<vtkRenderer> renderer;
    ModelScene scene{renderer};

    Impl() {
        window->SetShowWindow(false);
        window->SetUseOffScreenBuffers(true);
        window->SetMultiSamples(8);
        window->AddRenderer(renderer);
    }
};

PicturePainter::PicturePainter() : impl_(std::make_unique<Impl>()) {}
PicturePainter::~PicturePainter() = default;

kernel::Result<Picture> PicturePainter::Draw(const document::ICommandSession& session, const PictureOptions& options) {
    using Out = kernel::Result<Picture>;
    constexpr int kLargest = 8192; // Most graphics cards can draw this much at once.
    if (options.width < 1 || options.height < 1 || options.width > kLargest || options.height > kLargest) {
        return Out::Failure("The size of a picture must be between 1 and " + std::to_string(kLargest) + " pixels");
    }
    auto& scene = impl_->scene;
    impl_->window->SetSize(options.width, options.height);
    if (!scene.ApplyAppearance(options.appearance)) {
        return Out::Failure("There is no appearance '" + options.appearance + "'");
    }
    const bool isRealistic = options.displayMode == DisplayMode::Realistic;
    if ((isRealistic || (!options.appearance.empty() && options.appearance != "default")) && !impl_->renderer->GetEnvironmentTexture()) {
        ConfigureHdriEnvironment(impl_->renderer, LightingPreset::StudioNeutral); // Metal is black without surroundings.
    }
    scene.SetBodyLooks(options.looks);
    scene.SetCenterMark(options.centerMark);
    impl_->renderer->SetGradientBackground(options.top != options.bottom);
    impl_->renderer->SetBackground(options.bottom.data());
    impl_->renderer->SetBackground2(options.top.data());
    if (options.sectionView) {
        scene.SetSectionView(options.sectionView);
    } else {
        scene.SetSection(options.section);
    }
    scene.Sync(CaptureBodies(session));
    scene.SetExplodedView(options.exploded, options.trails);
    scene.SetHiddenBodies(options.hiddenBodies);
    scene.SetSketches(CaptureSketches(session));
    scene.SetDisplayMode(options.displayMode);
    scene.SetGroundAndShadows(options.groundAndShadows);
    scene.SetSelectedItems(options.highlighted);
    if (options.camera) {
        scene.SetCamera(*options.camera);
    } else {
        scene.SetStandardView(options.view);
        impl_->renderer->GetActiveCamera()->SetParallelProjection(options.perspective ? 0 : 1);
        scene.FitAll();
    }
    impl_->renderer->ResetCameraClippingRange();
    impl_->window->Render();

    vtkNew<vtkUnsignedCharArray> pixels;
    impl_->window->GetPixelData(0, 0, options.width - 1, options.height - 1, 0, pixels);
    const std::size_t row = static_cast<std::size_t>(options.width) * 3;
    const std::size_t rows = static_cast<std::size_t>(options.height);
    if (static_cast<std::size_t>(pixels->GetNumberOfValues()) != row * rows) {
        return Out::Failure("The picture could not be drawn. Spark Designer needs OpenGL for it");
    }
    Picture picture{options.width, options.height, std::vector<std::uint8_t>(row * rows)};
    const auto* from = pixels->GetPointer(0); // OpenGL starts at the bottom.
    for (std::size_t y = 0; y < rows; ++y) {
        std::copy_n(from + (rows - 1 - y) * row, row, picture.rgb.data() + y * row);
    }
    return Out::Success(std::move(picture));
}

CameraState TurnedAndZoomed(const CameraState& camera, double degrees, double zoom) {
    const double angle = -degrees * std::numbers::pi / 180.0; // The camera goes the other way.
    const auto turn = [&](const std::array<double, 3>& v) {
        return std::array<double, 3>{v[0] * std::cos(angle) - v[1] * std::sin(angle), v[0] * std::sin(angle) + v[1] * std::cos(angle), v[2]};
    };
    CameraState result = camera;
    std::array<double, 3> away{};
    for (std::size_t i = 0; i < 3; ++i) {
        away[i] = (camera.position[i] - camera.focalPoint[i]) / zoom;
    }
    away = turn(away);
    for (std::size_t i = 0; i < 3; ++i) {
        result.position[i] = camera.focalPoint[i] + away[i];
    }
    result.viewUp = turn(camera.viewUp);
    result.parallelScale = camera.parallelScale / zoom;
    return result;
}

} // namespace spark3d::viewport
