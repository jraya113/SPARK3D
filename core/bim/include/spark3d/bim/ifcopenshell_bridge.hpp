#pragma once

#include "spark3d/bim/scene_model.hpp"

#include <filesystem>
#include <string>

namespace spark3d::bim {

/// Out-of-process IfcOpenShell (`IfcConvert`) bridge for arbitrary complex/curved
/// third-party IFC4/IFC4.3 files. Strictly keeps LGPL/external binaries out-of-process
/// with zero vendored upstream source.
class IfcOpenShellBridge {
public:
    /// Searches `hintDir`, `SPARK3D_BIM_TOOLS_DIR`, `toolchains/`, then `PATH`.
    /// Returns an empty path if `IfcConvert` is not installed locally.
    [[nodiscard]] static std::filesystem::path FindIfcConvert(
        const std::filesystem::path& hintDir = {});

    /// Converts an external `.ifc` file into a triangulated `.obj` using `IfcConvert`,
    /// then loads it into a `RenderScene`.
    [[nodiscard]] static Result<RenderScene> LoadComplexIfcViaIfcConvert(
        const std::filesystem::path& ifcPath,
        const std::filesystem::path& tempObjPath,
        const std::filesystem::path& ifcConvertHintDir = {});

    /// Pure C++20 Wavefront `.obj` parser producing indexed `RenderMeshNode` objects
    /// with computed face normals and bounding boxes. Works identically on Windows,
    /// Linux, and Android without external tools.
    [[nodiscard]] static Result<RenderScene> ParseObjToScene(
        const std::string& objText);

    [[nodiscard]] static Result<RenderScene> LoadObjFileToScene(
        const std::filesystem::path& objPath);
};

} // namespace spark3d::bim
