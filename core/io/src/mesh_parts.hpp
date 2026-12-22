#pragma once

#include "spark3d/io/io_types.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

/// Shared by the readers and writers of mesh files (private to core/io).
namespace spark3d::io {

/// A file can place one small object many times, so its size says nothing about this number.
inline constexpr std::size_t kMostTriangles = 20'000'000;

struct TessellatedPart {
    std::string name;
    std::optional<ColorRGBA> color;
    TriangleMesh mesh; // Every face has its own corners, so that edges stay sharp when shaded
};

/// The triangles of every body, in the order of the document.
[[nodiscard]] std::vector<TessellatedPart> TessellateParts(const AssemblyDocument& doc, const MeshOptions& options);

/// Joins the faces along their edges. Slicers need that to tell inside from outside.
[[nodiscard]] kernel::Triangles JoinedTriangles(const TriangleMesh& mesh);

[[nodiscard]] TriangleMesh CombineParts(const std::vector<MeshPart>& parts);
void ComputeNormals(TriangleMesh& mesh);

/// The file takes numbers with a decimal point and enough digits, whatever the system's language is.
[[nodiscard]] kernel::Result<bool> OpenForWriting(const std::filesystem::path& path, std::ofstream& file);
[[nodiscard]] kernel::Result<bool> FinishWriting(std::ofstream& file);

[[nodiscard]] kernel::Result<std::vector<MeshPart>> ReadStl(const std::filesystem::path& path);
[[nodiscard]] kernel::Result<std::vector<MeshPart>> ReadObj(const std::filesystem::path& path);
[[nodiscard]] kernel::Result<std::vector<MeshPart>> ReadPly(const std::filesystem::path& path);
[[nodiscard]] kernel::Result<std::vector<MeshPart>> ReadGltf(const std::filesystem::path& path);
[[nodiscard]] kernel::Result<std::vector<MeshPart>> Read3mf(const std::filesystem::path& path);

[[nodiscard]] inline kernel::Result<TriangleMesh> Combined(const kernel::Result<std::vector<MeshPart>>& parts) {
    return parts ? kernel::Result<TriangleMesh>::Success(CombineParts(parts.value))
                 : kernel::Result<TriangleMesh>::Failure(parts.error);
}

/// Writes the lowest byte first, whatever the processor does.
template <typename Bytes>
void AppendLe32(Bytes& out, std::uint32_t v) {
    for (unsigned shift = 0; shift < 32; shift += 8) {
        out.push_back(static_cast<typename Bytes::value_type>((v >> shift) & 0xFFU));
    }
}

/// A place of an object: the images of the three axes, then the offset.
struct Placement {
    kernel::Vec3 x{1.0, 0.0, 0.0};
    kernel::Vec3 y{0.0, 1.0, 0.0};
    kernel::Vec3 z{0.0, 0.0, 1.0};
    kernel::Vec3 offset{};

    [[nodiscard]] kernel::Vec3 Turn(const kernel::Vec3& p) const {
        return {x.x * p.x + y.x * p.y + z.x * p.z, x.y * p.x + y.y * p.y + z.y * p.z,
                x.z * p.x + y.z * p.y + z.z * p.z};
    }
    [[nodiscard]] kernel::Vec3 Apply(const kernel::Vec3& p) const {
        const kernel::Vec3 t = Turn(p);
        return {t.x + offset.x, t.y + offset.y, t.z + offset.z};
    }
    /// First `inner`, then this one.
    [[nodiscard]] Placement operator*(const Placement& inner) const {
        return {Turn(inner.x), Turn(inner.y), Turn(inner.z), Apply(inner.offset)};
    }
    [[nodiscard]] bool Mirrors() const {
        return x.x * (y.y * z.z - y.z * z.y) + x.y * (y.z * z.x - y.x * z.z) + x.z * (y.x * z.y - y.y * z.x) < 0.0;
    }
};

/// Moves a mesh. A mirrored one is turned around, so that its outside stays outside.
inline void Place(kernel::Triangles& mesh, const Placement& place) {
    for (auto& p : mesh.points) {
        p = place.Apply(p);
    }
    if (place.Mirrors()) {
        for (auto& t : mesh.corners) {
            std::swap(t[1], t[2]);
        }
    }
}

} // namespace spark3d::io
