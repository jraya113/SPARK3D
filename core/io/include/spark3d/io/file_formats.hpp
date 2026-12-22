#pragma once

#include "spark3d/io/io_types.hpp"

#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::io {

enum class FileKind { Step, Iges, Brep, Stl, ThreeMf, Obj, Ply, Gltf };

/// A kind of 3D file that other programs can also open.
struct FileFormat {
    FileKind kind;
    std::string_view name;
    std::span<const std::string_view> endings; // Lower case, without the dot. The first is the usual one.
    bool isMesh;     // Holds triangles instead of exact faces
    bool knowsUnits; // Otherwise the user has to say what a length of 1 means
};

[[nodiscard]] std::span<const FileFormat> FileFormats();

/// The format that belongs to the ending of the file name, or null.
[[nodiscard]] const FileFormat* FormatOf(const std::filesystem::path& path);

/// The objects of a mesh file. A file that does not know its unit is read as millimeters.
[[nodiscard]] kernel::Result<std::vector<MeshPart>> ReadMeshFile(const std::filesystem::path& path);

/// The parts of a file with exact faces. Faces that enclose a volume become a solid, also when the
/// file lists them one by one, as most IGES files do.
[[nodiscard]] kernel::Result<AssemblyDocument> ReadExactFile(const std::filesystem::path& path);

/// Writes the format that belongs to the ending of the file name. Returns the names of the bodies
/// that this format cannot hold.
[[nodiscard]] kernel::Result<std::vector<std::string>> WriteModelFile(
    const AssemblyDocument& doc, const std::filesystem::path& path);

} // namespace spark3d::io
