#include "spark3d/viewport/render_image.hpp"

#include "spark3d/viewport/model_scene.hpp"

#include <vtkCamera.h>
#include <vtkNew.h>
#include <vtkRenderWindow.h>
#include <vtkRenderer.h>
#include <vtkUnsignedCharArray.h>

#include <algorithm>
#include <cstddef>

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
        renderer->SetBackground(0.74, 0.79, 0.86); // A face that the light hits head-on is white.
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
    scene.SetSection(options.section);
    scene.Sync(CaptureBodies(session));
    scene.SetHiddenBodies(options.hiddenBodies);
    scene.SetSketches(CaptureSketches(session));
    scene.SetDisplayMode(options.displayMode);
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
        return Out::Failure("The picture could not be drawn. SPARK3D needs OpenGL for it");
    }
    Picture picture{options.width, options.height, std::vector<std::uint8_t>(row * rows)};
    const auto* from = pixels->GetPointer(0); // OpenGL starts at the bottom.
    for (std::size_t y = 0; y < rows; ++y) {
        std::copy_n(from + (rows - 1 - y) * row, row, picture.rgb.data() + y * row);
    }
    return Out::Success(std::move(picture));
}

} // namespace spark3d::viewport
