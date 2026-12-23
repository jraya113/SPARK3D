#pragma once

#include "spark3d/document/document_session.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <filesystem>
#include <string>
#include <vector>

namespace spark3d::ui::phone {

/// A model that is ready to be shown.
struct LoadedModel {
    document::DocumentSession session;
    std::vector<viewport::BodyGeometry> bodies; // Prepared for the view
    std::string finish;                         // Id of the saved finish in the view, or empty
    std::string material;                       // Name of the saved material, or empty
    std::string materialData;                   // Its values, see materials::ReadCsv
    int failedSteps = 0;                        // Of the history, without missing parts
};

/// Reads a SPARK3D document or a model file of another program. Meshes stay meshes, in millimeters
/// when the file does not say. Takes long for large models, and can run on any thread.
[[nodiscard]] kernel::Result<LoadedModel> LoadModel(const std::filesystem::path& file);

/// A small assembly to try the app with, made of modeled and standard parts.
[[nodiscard]] kernel::Result<LoadedModel> LoadExample();

[[nodiscard]] bool IsDocument(const std::filesystem::path& file);
/// False for a kind of file that LoadModel does not know.
[[nodiscard]] bool CanLoad(const std::filesystem::path& file);

/// The files that an assembly and the parts in it name, but that are not there. Every path is as
/// the assembly expects it.
[[nodiscard]] std::vector<std::filesystem::path> MissingParts(const std::filesystem::path& assembly);
/// The files that a document names itself.
[[nodiscard]] std::vector<std::filesystem::path> PartFiles(const std::filesystem::path& document);

} // namespace spark3d::ui::phone
