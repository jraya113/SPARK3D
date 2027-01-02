#pragma once

#include "shared_view.hpp"
#include "spark3d/document/command_session.hpp"
#include "spark3d/io/step_annotation.hpp"
#include "spark3d/mbd/product_data.hpp"

#include <filesystem>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

/// A model with its annotations for people without Spark Designer.
struct ModelPage {
    struct Written {
        std::string text;
        std::vector<std::vector<kernel::Vec3>> lines;
        std::size_t filled = 0;                       // How many of the last lines are outlines to fill
        std::vector<std::pair<std::size_t, int>> faces; // The part, and the index of the face in it
    };
    std::string title;
    mbd::ProductData about;
    std::vector<SharedPart> parts;
    viewport::CameraState camera;
    std::vector<Written> annotations;
    std::vector<io::StepView> views;
};

/// `parts` are those to show. Annotations on others are left out.
[[nodiscard]] ModelPage PageOf(const document::ICommandSession& session, const std::string& title, std::vector<SharedPart> parts, const viewport::CameraState& camera);

/// One file that needs nothing from the internet. It has triangles, no exact shape, no features, and no sketches.
[[nodiscard]] kernel::Result<QByteArray> ModelPageText(const ModelPage& page);
[[nodiscard]] kernel::Result<bool> WriteModelPage(const ModelPage& page, const std::filesystem::path& file);

} // namespace spark3d::ui::desktop
