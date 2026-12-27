#include "spark3d/io/io_pipeline.hpp"

#include "mesh_parts.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/process/process_runner.hpp"

#include <BRepBuilderAPI_Copy.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Tool.hxx>
#include <NCollection_Sequence.hxx>
#include <Poly_Triangulation.hxx>
#include <RWStl.hxx>
#include <Standard_Failure.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <fstream>
#include <istream>
#include <limits>
#include <locale>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::io {

namespace {

AssemblyDocument SinglePart(const kernel::Shape& shape) {
    AssemblyDocument doc;
    doc.roots.push_back({"Part", shape, {}, false, {}, {}});
    return doc;
}

/// Copies the topology but shares the geometry: meshing writes to the topology, and the document's
/// own shape must stay free of that. The triangles of a mesh body come along.
TopoDS_Shape CopyForMeshing(const kernel::Shape& shape) {
    const TopoDS_Shape& source = kernel::OcctShape(shape);
    return source.IsNull() ? TopoDS_Shape() : BRepBuilderAPI_Copy(source, false, false).Shape();
}

void AddParts(const AssemblyNode& node, const MeshOptions& options, std::vector<TessellatedPart>& out) {
    if (!node.shape.IsNull()) {
        if (auto mesh = IoPipeline::TessellateShape(node.shape, options.linearDeflection, options.angularDeflection)) {
            out.push_back({node.name, node.hasColor ? std::optional(node.color) : std::nullopt, std::move(mesh.value)});
        }
    }
    for (const auto& child : node.children) {
        AddParts(child, options, out);
    }
}

/// The facet normal and the three corners of a triangle, as STL stores them.
std::array<std::array<float, 3>, 4> StlFacet(
    const TriangleMesh& mesh,
    const std::array<std::uint32_t, 3>& triangle) {
    const auto& a = mesh.positions[triangle[0]];
    const auto& b = mesh.positions[triangle[1]];
    const auto& c = mesh.positions[triangle[2]];
    const std::array<double, 3> u{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
    const std::array<double, 3> v{c[0] - a[0], c[1] - a[1], c[2] - a[2]};
    const std::array<double, 3> n{
        u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
    const double length = std::hypot(n[0], n[1], n[2]);
    std::array<float, 3> normal{};
    if (length > 0.0) {
        for (std::size_t i = 0; i < 3; ++i) {
            normal[i] = static_cast<float>(n[i] / length);
        }
    }
    return {normal, a, b, c};
}

void WriteBinaryStl(std::ostream& os, const TriangleMesh& mesh) {
    // The header must not start with "solid", which marks an ASCII file.
    std::vector<std::uint8_t> out(80, std::uint8_t{0});
    constexpr std::string_view kTitle = "STL exported by SPARK3D";
    std::copy(kTitle.begin(), kTitle.end(), out.begin());
    constexpr std::size_t kPiece = 256 * 1024;
    out.reserve(kPiece + 50);
    const auto write = [&]() {
        os.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
        out.clear();
    };
    AppendLe32(out, static_cast<std::uint32_t>(mesh.triangles.size()));
    for (const auto& triangle : mesh.triangles) {
        for (const auto& vector : StlFacet(mesh, triangle)) {
            for (const float value : vector) {
                std::uint32_t bits = 0;
                std::memcpy(&bits, &value, sizeof(bits));
                AppendLe32(out, bits);
            }
        }
        out.insert(out.end(), 2, std::uint8_t{0});
        if (out.size() >= kPiece) {
            write();
        }
    }
    write();
}

void WriteAsciiStl(std::ostream& os, const TriangleMesh& mesh) {
    const auto write = [&os](const char* label, const std::array<float, 3>& v) {
        os << label << v[0] << ' ' << v[1] << ' ' << v[2] << '\n';
    };
    os << "solid SPARK3D\n";
    for (const auto& triangle : mesh.triangles) {
        const auto facet = StlFacet(mesh, triangle);
        write("  facet normal ", facet[0]);
        os << "    outer loop\n";
        for (std::size_t i = 1; i < facet.size(); ++i) {
            write("      vertex ", facet[i]);
        }
        os << "    endloop\n  endfacet\n";
    }
    os << "endsolid SPARK3D\n";
}

} // namespace

std::vector<TessellatedPart> TessellateParts(const AssemblyDocument& doc, const MeshOptions& options) {
    std::vector<TessellatedPart> parts;
    for (const auto& root : doc.roots) {
        AddParts(root, options, parts);
    }
    return parts;
}

kernel::Triangles JoinedTriangles(const TriangleMesh& mesh) {
    kernel::Triangles out;
    out.points.reserve(mesh.positions.size());
    for (const auto& p : mesh.positions) {
        out.points.push_back({p[0], p[1], p[2]});
    }
    out.corners = mesh.triangles;
    return kernel::JoinCorners(out);
}

TriangleMesh CombineParts(const std::vector<MeshPart>& parts) {
    TriangleMesh all;
    for (const auto& part : parts) {
        const auto base = static_cast<std::uint32_t>(all.positions.size());
        for (const auto& p : part.mesh.points) {
            all.positions.push_back({static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
        }
        for (const auto& t : part.mesh.corners) {
            all.triangles.push_back({base + t[0], base + t[1], base + t[2]});
        }
    }
    ComputeNormals(all);
    return all;
}

void ComputeNormals(TriangleMesh& mesh) {
    mesh.normals.assign(mesh.positions.size(), {0.0f, 0.0f, 0.0f});
    for (const auto& t : mesh.triangles) {
        if (t[0] >= mesh.positions.size() || t[1] >= mesh.positions.size() ||
            t[2] >= mesh.positions.size()) {
            continue;
        }
        const auto& a = mesh.positions[t[0]];
        const auto& b = mesh.positions[t[1]];
        const auto& c = mesh.positions[t[2]];
        const float ux = b[0] - a[0];
        const float uy = b[1] - a[1];
        const float uz = b[2] - a[2];
        const float vx = c[0] - a[0];
        const float vy = c[1] - a[1];
        const float vz = c[2] - a[2];
        const float nx = uy * vz - uz * vy;
        const float ny = uz * vx - ux * vz;
        const float nz = ux * vy - uy * vx;
        for (int k = 0; k < 3; ++k) {
            mesh.normals[t[static_cast<std::size_t>(k)]][0] += nx;
            mesh.normals[t[static_cast<std::size_t>(k)]][1] += ny;
            mesh.normals[t[static_cast<std::size_t>(k)]][2] += nz;
        }
    }
    for (auto& n : mesh.normals) {
        const float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (len > 1.0e-9f) {
            n[0] /= len;
            n[1] /= len;
            n[2] /= len;
        } else {
            n = {0.0f, 0.0f, 1.0f};
        }
    }
}

kernel::Result<bool> OpenForWriting(const std::filesystem::path& path, std::ofstream& file) {
    std::error_code ignored; // Opening the file fails when the folder is missing.
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path(), ignored);
    }
    file.open(path, std::ios::binary);
    file.imbue(std::locale::classic());
    file.precision(std::numeric_limits<float>::max_digits10);
    return file ? kernel::Result<bool>::Success(true) : kernel::Result<bool>::Failure("The file could not be created");
}

kernel::Result<bool> FinishWriting(std::ofstream& file) {
    file.close();
    return file ? kernel::Result<bool>::Success(true)
                : kernel::Result<bool>::Failure("The file could not be written completely");
}

kernel::Result<TriangleMesh> IoPipeline::TessellateShape(
    const kernel::Shape& shape,
    double linearDeflection,
    double angularDeflection) {
    const TopoDS_Shape occt = CopyForMeshing(shape);
    if (occt.IsNull()) {
        return kernel::Result<TriangleMesh>::Failure("TessellateShape: shape is null");
    }

    const BRepMesh_IncrementalMesh mesher(occt, linearDeflection, false, angularDeflection, true);

    TriangleMesh mesh;
    for (TopExp_Explorer exp(occt, TopAbs_FACE); exp.More(); exp.Next()) {
        const TopoDS_Face face = TopoDS::Face(exp.Current());
        TopLoc_Location loc;
        const auto tri = BRep_Tool::Triangulation(face, loc);
        if (tri.IsNull()) {
            continue;
        }
        const gp_Trsf trsf = loc.Transformation();
        const auto base = static_cast<std::uint32_t>(mesh.positions.size());
        const bool reversed = (face.Orientation() == TopAbs_REVERSED) != trsf.IsNegative();

        for (int i = 1; i <= tri->NbNodes(); ++i) {
            const gp_Pnt p = tri->Node(i).Transformed(trsf);
            mesh.positions.push_back({
                static_cast<float>(p.X()),
                static_cast<float>(p.Y()),
                static_cast<float>(p.Z()),
            });
        }
        for (int i = 1; i <= tri->NbTriangles(); ++i) {
            int n1 = 0;
            int n2 = 0;
            int n3 = 0;
            tri->Triangle(i).Get(n1, n2, n3);
            if (reversed) {
                std::swap(n2, n3);
            }
            mesh.triangles.push_back({
                base + static_cast<std::uint32_t>(n1 - 1),
                base + static_cast<std::uint32_t>(n2 - 1),
                base + static_cast<std::uint32_t>(n3 - 1),
            });
        }
    }

    if (mesh.Empty()) {
        return kernel::Result<TriangleMesh>::Failure("TessellateShape: produced no triangles");
    }
    ComputeNormals(mesh);
    return kernel::Result<TriangleMesh>::Success(std::move(mesh));
}

kernel::BoundingBox IoPipeline::ComputeMeshBounds(const TriangleMesh& mesh) {
    kernel::BoundingBox bb{};
    if (mesh.positions.empty()) {
        return bb;
    }
    double xmin = std::numeric_limits<double>::max();
    double ymin = std::numeric_limits<double>::max();
    double zmin = std::numeric_limits<double>::max();
    double xmax = std::numeric_limits<double>::lowest();
    double ymax = std::numeric_limits<double>::lowest();
    double zmax = std::numeric_limits<double>::lowest();
    for (const auto& p : mesh.positions) {
        xmin = std::min(xmin, static_cast<double>(p[0]));
        ymin = std::min(ymin, static_cast<double>(p[1]));
        zmin = std::min(zmin, static_cast<double>(p[2]));
        xmax = std::max(xmax, static_cast<double>(p[0]));
        ymax = std::max(ymax, static_cast<double>(p[1]));
        zmax = std::max(zmax, static_cast<double>(p[2]));
    }
    bb.min = {xmin, ymin, zmin};
    bb.max = {xmax, ymax, zmax};
    return bb;
}

double IoPipeline::ComputeMeshVolume(const TriangleMesh& mesh) {
    double signedVol6 = 0.0;
    for (const auto& t : mesh.triangles) {
        if (t[0] >= mesh.positions.size() || t[1] >= mesh.positions.size() ||
            t[2] >= mesh.positions.size()) {
            continue;
        }
        const auto& a = mesh.positions[t[0]];
        const auto& b = mesh.positions[t[1]];
        const auto& c = mesh.positions[t[2]];
        const double ax = a[0], ay = a[1], az = a[2];
        const double bx = b[0], by = b[1], bz = b[2];
        const double cx = c[0], cy = c[1], cz = c[2];
        signedVol6 += ax * (by * cz - bz * cy) +
                      ay * (bz * cx - bx * cz) +
                      az * (bx * cy - by * cx);
    }
    return std::abs(signedVol6) / 6.0;
}

kernel::Result<bool> IoPipeline::ExportStl(
    const kernel::Shape& shape,
    const std::filesystem::path& path,
    bool binary,
    double linearDeflection) {
    return ExportStl(SinglePart(shape), path, binary, {linearDeflection});
}

kernel::Result<bool> IoPipeline::ExportStl(
    const AssemblyDocument& doc,
    const std::filesystem::path& path,
    bool binary,
    const MeshOptions& options) {
    // An STL file has no parts, so all bodies go into one list of triangles.
    std::vector<MeshPart> parts;
    for (const auto& part : TessellateParts(doc, options)) {
        parts.push_back({part.name, JoinedTriangles(part.mesh)});
    }
    const TriangleMesh mesh = CombineParts(parts);
    if (mesh.Empty()) {
        return kernel::Result<bool>::Failure("ExportStl: there is no geometry");
    }
    if (mesh.triangles.size() > std::numeric_limits<std::uint32_t>::max()) {
        return kernel::Result<bool>::Failure("ExportStl: too many triangles");
    }
    // StlAPI_Writer opens the file by an ANSI name on Windows, so the file is written here.
    std::ofstream file;
    if (auto opened = OpenForWriting(path, file); !opened) {
        return opened;
    }
    if (binary) {
        WriteBinaryStl(file, mesh);
    } else {
        WriteAsciiStl(file, mesh);
    }
    return FinishWriting(file);
}

namespace {

/// Open CASCADE sets memory aside for as many triangles as a binary STL file says it has, which can be 100 GB for a
/// damaged one. It still reads a file that was cut off, so only a number far beyond the size counts.
bool SaysFarTooManyTriangles(const std::filesystem::path& path) {
    constexpr std::uint64_t kHeaderSize = 84; // With the number of triangles in the last 4 bytes
    constexpr std::uint64_t kTriangleSize = 50;
    std::array<unsigned char, 134> start{}; // The library takes a file for text when these bytes are all text.
    std::ifstream file(path, std::ios::binary);
    if (!file.read(reinterpret_cast<char*>(start.data()), static_cast<std::streamsize>(start.size())) ||
        std::all_of(start.begin(), start.end(), [](unsigned char c) { return c <= '~'; })) {
        return false;
    }
    // More bytes after a solid count as another solid.
    const std::uint64_t size = std::filesystem::file_size(path);
    for (std::uint64_t at = 0; at + kHeaderSize <= size;) {
        std::array<unsigned char, 4> bytes{};
        file.seekg(static_cast<std::streamoff>(at + kHeaderSize - bytes.size()));
        if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()))) {
            return false;
        }
        const std::uint64_t said = bytes[0] | std::uint64_t{bytes[1]} << 8U | std::uint64_t{bytes[2]} << 16U | std::uint64_t{bytes[3]} << 24U;
        if (said > 1000000 + 10 * (size / kTriangleSize)) {
            return true;
        }
        at += kHeaderSize + said * kTriangleSize;
        if (at < size) {
            file.seekg(static_cast<std::streamoff>(at));
            file >> std::ws;
            at = file.good() ? static_cast<std::uint64_t>(file.tellg()) : size;
        }
    }
    return false;
}

} // namespace

kernel::Result<std::vector<MeshPart>> ReadStl(const std::filesystem::path& path) try {
    using Res = kernel::Result<std::vector<MeshPart>>;
    if (!std::filesystem::is_regular_file(path)) {
        return Res::Failure("ImportStl: file not found");
    }
    if (SaysFarTooManyTriangles(path)) {
        return Res::Failure("ImportStl: the file is damaged. It has fewer triangles than it says");
    }
    // A text file can hold several solids, one after the other.
    NCollection_Sequence<Handle(Poly_Triangulation)> solids;
    RWStl::ReadFile(process::PathToUtf8(path).c_str(), std::numbers::pi / 2.0, solids);
    std::vector<MeshPart> parts;
    for (const auto& solid : solids) {
        if (solid.IsNull() || solid->NbTriangles() == 0) {
            continue;
        }
        auto& mesh = parts.emplace_back().mesh;
        for (int i = 1; i <= solid->NbNodes(); ++i) {
            const gp_Pnt p = solid->Node(i);
            if (!std::isfinite(p.X()) || !std::isfinite(p.Y()) || !std::isfinite(p.Z())) {
                return Res::Failure("ImportStl: a corner is not a finite number");
            }
            mesh.points.push_back({p.X(), p.Y(), p.Z()});
        }
        for (int i = 1; i <= solid->NbTriangles(); ++i) {
            int a = 0;
            int b = 0;
            int c = 0;
            solid->Triangle(i).Get(a, b, c);
            mesh.corners.push_back({static_cast<std::uint32_t>(a - 1), static_cast<std::uint32_t>(b - 1),
                                    static_cast<std::uint32_t>(c - 1)});
        }
    }
    return parts.empty() ? Res::Failure("ImportStl: the file has no triangles") : Res::Success(std::move(parts));
} catch (const Standard_Failure& ex) {
    return kernel::Result<std::vector<MeshPart>>::Failure(
        std::string("ImportStl failed: ") + (ex.what() ? ex.what() : "unknown"));
} catch (const std::exception& ex) {
    return kernel::Result<std::vector<MeshPart>>::Failure(std::string("ImportStl failed: ") + ex.what());
}

kernel::Result<kernel::Shape> IoPipeline::ImportStl(const std::filesystem::path& path) {
    const auto parts = ReadStl(path);
    if (!parts) {
        return kernel::Result<kernel::Shape>::Failure(parts.error);
    }
    std::vector<kernel::Shape> shapes;
    for (const auto& part : parts.value) {
        auto shape = kernel::MakeMeshShape(part.mesh);
        if (!shape) {
            return shape;
        }
        shapes.push_back(std::move(shape.value));
    }
    return shapes.size() == 1 ? kernel::Result<kernel::Shape>::Success(shapes.front()) : kernel::MakeCompound(shapes);
}

} // namespace spark3d::io
