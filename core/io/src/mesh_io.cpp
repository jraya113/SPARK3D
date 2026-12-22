#include "spark3d/io/io_pipeline.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/process/process_runner.hpp"

#include <BRepBndLib.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bindings/Cpp/lib3mf_implicit.hpp>
#include <Poly_Connect.hxx>
#include <Poly_Triangulation.hxx>
#include <RWPly_CafWriter.hxx>
#include <StlAPI_Reader.hxx>
#include <Standard_Failure.hxx>
#include <TDataStd_Name.hxx>
#include <TDocStd_Document.hxx>
#include <TopAbs_Orientation.hxx>
#include <TopAbs_ShapeEnum.hxx>
#include <TopExp_Explorer.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Face.hxx>
#include <TopoDS_Shape.hxx>
#include <TopoDS_Shell.hxx>
#include <XCAFApp_Application.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>

#include "text_parsing.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <exception>
#include <fstream>
#include <limits>
#include <locale>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::io {

namespace {

TopoDS_Shape ToOcct(const kernel::Shape& shape) {
    const auto brep = kernel::KernelAdapter::SerializeBrep(shape);
    if (!brep) {
        return TopoDS_Shape();
    }
    std::istringstream iss(brep.value);
    TopoDS_Shape out;
    BRep_Builder builder;
    BRepTools::Read(out, iss, builder);
    return out;
}

kernel::Shape FromOcct(const TopoDS_Shape& shape) {
    if (shape.IsNull()) {
        return {};
    }
    std::ostringstream oss;
    BRepTools::Write(shape, oss);
    auto res = kernel::KernelAdapter::DeserializeBrep(oss.str());
    return res ? res.value : kernel::Shape{};
}

void AppendNodeMesh(
    const AssemblyNode& node,
    TriangleMesh& out,
    double linearDeflection,
    double angularDeflection) {
    if (!node.shape.IsNull()) {
        const auto m = IoPipeline::TessellateShape(node.shape, linearDeflection, angularDeflection);
        if (m && !m.value.Empty()) {
            const auto base = static_cast<std::uint32_t>(out.positions.size());
            out.positions.insert(out.positions.end(), m.value.positions.begin(), m.value.positions.end());
            out.normals.insert(out.normals.end(), m.value.normals.begin(), m.value.normals.end());
            for (const auto& t : m.value.triangles) {
                out.triangles.push_back({base + t[0], base + t[1], base + t[2]});
            }
        }
    }
    for (const auto& child : node.children) {
        AppendNodeMesh(child, out, linearDeflection, angularDeflection);
    }
}

TriangleMesh CollectAssemblyMesh(
    const AssemblyDocument& doc,
    double linearDeflection,
    double angularDeflection) {
    TriangleMesh combined;
    for (const auto& root : doc.roots) {
        AppendNodeMesh(root, combined, linearDeflection, angularDeflection);
    }
    return combined;
}

void ComputeFallbackNormals(TriangleMesh& mesh) {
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

void AppendLe32(std::vector<std::uint8_t>& buf, std::uint32_t v) {
    buf.push_back(static_cast<std::uint8_t>(v & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>((v >> 8) & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>((v >> 16) & 0xFFU));
    buf.push_back(static_cast<std::uint8_t>((v >> 24) & 0xFFU));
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
    out.reserve(84 + mesh.triangles.size() * 50);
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
    }
    os.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
}

void WriteAsciiStl(std::ostream& os, const TriangleMesh& mesh) {
    os.imbue(std::locale::classic());
    os.precision(std::numeric_limits<float>::max_digits10);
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

std::uint32_t ReadLe32(const std::vector<std::uint8_t>& buf, std::size_t offset) {
    return static_cast<std::uint32_t>(buf[offset]) |
           (static_cast<std::uint32_t>(buf[offset + 1]) << 8) |
           (static_cast<std::uint32_t>(buf[offset + 2]) << 16) |
           (static_cast<std::uint32_t>(buf[offset + 3]) << 24);
}

void PadBuffer4(std::vector<std::uint8_t>& buf, std::uint8_t padByte) {
    while ((buf.size() % 4U) != 0U) {
        buf.push_back(padByte);
    }
}

/// A numbered line of an ASCII mesh file, for error messages.
std::string AtLine(std::size_t lineNo) {
    return " at line " + std::to_string(lineNo);
}

/// Reads "x y z" from the front of `fields`. Every value must be a finite number.
std::optional<std::array<float, 3>> ParseVertex(const std::vector<std::string_view>& fields) {
    if (fields.size() < 3) {
        return std::nullopt;
    }
    std::array<float, 3> p{};
    for (std::size_t k = 0; k < 3; ++k) {
        const auto v = detail::ParseFloat(fields[k]);
        if (!v) {
            return std::nullopt;
        }
        p[k] = *v;
    }
    return p;
}

bool AllIndicesInRange(const TriangleMesh& mesh) {
    const std::size_t count = mesh.positions.size();
    return std::all_of(mesh.triangles.begin(), mesh.triangles.end(), [count](const auto& t) {
        return t[0] < count && t[1] < count && t[2] < count;
    });
}

/// A glTF accessor whose whole extent was checked to lie inside the binary chunk.
struct GltfSpan {
    std::size_t offset = 0;
    std::size_t stride = 0;
    std::size_t count = 0;
};

/// Reads a non-negative integer member. Throws when it is present with another type.
std::size_t GltfUnsigned(const nlohmann::json& obj, const char* key, std::optional<std::size_t> fallback = {}) {
    const auto it = obj.find(key);
    if (it == obj.end()) {
        if (fallback) {
            return *fallback;
        }
        throw std::runtime_error(std::string("missing \"") + key + '"');
    }
    if (!it->is_number_unsigned()) {
        throw std::runtime_error(std::string("\"") + key + "\" is not a non-negative integer");
    }
    return it->get<std::size_t>();
}

/// Resolves an accessor to a byte range, with every comparison written so that it cannot overflow.
GltfSpan ResolveGltfAccessor(
    const nlohmann::json& gltf,
    const nlohmann::json& accessor,
    std::size_t elementSize,
    std::size_t binSize) {
    const auto& view = gltf.at("bufferViews").at(GltfUnsigned(accessor, "bufferView"));
    const std::size_t viewOffset = GltfUnsigned(view, "byteOffset", 0);
    const std::size_t viewLength = GltfUnsigned(view, "byteLength");
    if (GltfUnsigned(view, "buffer", 0) != 0 || viewOffset > binSize || viewLength > binSize - viewOffset) {
        throw std::runtime_error("buffer view is outside the binary chunk");
    }

    const std::size_t accOffset = GltfUnsigned(accessor, "byteOffset", 0);
    GltfSpan span;
    span.count = GltfUnsigned(accessor, "count");
    span.stride = GltfUnsigned(view, "byteStride", elementSize);
    if (span.count == 0 || span.stride < elementSize) {
        throw std::runtime_error("accessor has no elements or an invalid stride");
    }
    if (accOffset > viewLength || elementSize > viewLength - accOffset ||
        span.count - 1 > (viewLength - accOffset - elementSize) / span.stride) {
        throw std::runtime_error("accessor is outside its buffer view");
    }
    span.offset = viewOffset + accOffset;
    return span;
}

TriangleMesh ReadGltfMesh(const nlohmann::json& gltf, const std::uint8_t* bin, std::size_t binSize) {
    const auto& prim = gltf.at("meshes").at(0).at("primitives").at(0);
    if (GltfUnsigned(prim, "mode", 4) != 4) {
        throw std::runtime_error("only triangle lists are supported");
    }
    const auto& accessors = gltf.at("accessors");
    const auto& posAcc = accessors.at(GltfUnsigned(prim.at("attributes"), "POSITION"));
    const auto& idxAcc = accessors.at(GltfUnsigned(prim, "indices"));

    if (GltfUnsigned(posAcc, "componentType") != 5126 || posAcc.at("type") != "VEC3") {
        throw std::runtime_error("positions must be VEC3 floats");
    }
    std::size_t indexSize = 0;
    switch (GltfUnsigned(idxAcc, "componentType")) {
    case 5121:
        indexSize = 1;
        break;
    case 5123:
        indexSize = 2;
        break;
    case 5125:
        indexSize = 4;
        break;
    default:
        throw std::runtime_error("unsupported index componentType");
    }

    const GltfSpan pos = ResolveGltfAccessor(gltf, posAcc, 3 * sizeof(float), binSize);
    const GltfSpan idx = ResolveGltfAccessor(gltf, idxAcc, indexSize, binSize);
    if (idx.count % 3 != 0) {
        throw std::runtime_error("index count is not a multiple of 3");
    }

    TriangleMesh mesh;
    mesh.positions.resize(pos.count);
    for (std::size_t i = 0; i < pos.count; ++i) {
        std::memcpy(mesh.positions[i].data(), bin + pos.offset + i * pos.stride, 3 * sizeof(float));
        for (const float v : mesh.positions[i]) {
            if (!std::isfinite(v)) {
                throw std::runtime_error("position is not a finite number");
            }
        }
    }
    mesh.triangles.resize(idx.count / 3);
    for (std::size_t i = 0; i < idx.count; ++i) {
        // Indices are little-endian, so the bytes can be combined for any index size.
        std::uint32_t v = 0;
        for (std::size_t k = 0; k < indexSize; ++k) {
            v |= static_cast<std::uint32_t>(bin[idx.offset + i * idx.stride + k]) << (8U * k);
        }
        mesh.triangles[i / 3][i % 3] = v;
    }
    if (!AllIndicesInRange(mesh)) {
        throw std::runtime_error("index refers to a vertex that does not exist");
    }
    return mesh;
}

} // namespace

kernel::Result<TriangleMesh> IoPipeline::TessellateShape(
    const kernel::Shape& shape,
    double linearDeflection,
    double angularDeflection) {
    const TopoDS_Shape occt = ToOcct(shape);
    if (occt.IsNull()) {
        return kernel::Result<TriangleMesh>::Failure("TessellateShape: shape is null");
    }

    BRepMesh_IncrementalMesh mesher(occt, linearDeflection, false, angularDeflection, true);
    mesher.Perform();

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
        const bool reversed = (face.Orientation() == TopAbs_REVERSED);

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
    ComputeFallbackNormals(mesh);
    return kernel::Result<TriangleMesh>::Success(std::move(mesh));
}

kernel::Result<kernel::Shape> IoPipeline::MeshToShape(const TriangleMesh& mesh) {
    if (mesh.Empty()) {
        return kernel::Result<kernel::Shape>::Failure("MeshToShape: empty triangle mesh");
    }
    BRepBuilderAPI_Sewing sewer(1.0e-4);
    for (const auto& t : mesh.triangles) {
        if (t[0] >= mesh.positions.size() || t[1] >= mesh.positions.size() ||
            t[2] >= mesh.positions.size()) {
            continue;
        }
        const auto& a = mesh.positions[t[0]];
        const auto& b = mesh.positions[t[1]];
        const auto& c = mesh.positions[t[2]];
        BRepBuilderAPI_MakePolygon poly;
        poly.Add(gp_Pnt(a[0], a[1], a[2]));
        poly.Add(gp_Pnt(b[0], b[1], b[2]));
        poly.Add(gp_Pnt(c[0], c[1], c[2]));
        poly.Close();
        if (!poly.IsDone()) {
            continue;
        }
        BRepBuilderAPI_MakeFace makeFace(poly.Wire(), true);
        if (makeFace.IsDone()) {
            sewer.Add(makeFace.Face());
        }
    }
    sewer.Perform();
    const TopoDS_Shape sewed = sewer.SewedShape();
    if (sewed.IsNull()) {
        return kernel::Result<kernel::Shape>::Failure("MeshToShape: sewing failed");
    }
    if (sewed.ShapeType() == TopAbs_SHELL) {
        BRepBuilderAPI_MakeSolid solidMaker(TopoDS::Shell(sewed));
        if (solidMaker.IsDone()) {
            return kernel::Result<kernel::Shape>::Success(FromOcct(solidMaker.Solid()));
        }
    }
    return kernel::Result<kernel::Shape>::Success(FromOcct(sewed));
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
    const auto mesh = TessellateShape(shape, linearDeflection);
    if (!mesh) {
        return kernel::Result<bool>::Failure("ExportStl: " + mesh.error);
    }
    if (mesh.value.triangles.size() > std::numeric_limits<std::uint32_t>::max()) {
        return kernel::Result<bool>::Failure("ExportStl: too many triangles");
    }
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    // StlAPI_Writer opens the file by an ANSI name on Windows, so the file is written here.
    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) {
        return kernel::Result<bool>::Failure("ExportStl: failed to open file");
    }
    if (binary) {
        WriteBinaryStl(ofs, mesh.value);
    } else {
        WriteAsciiStl(ofs, mesh.value);
    }
    ofs.close();
    return ofs ? kernel::Result<bool>::Success(true)
               : kernel::Result<bool>::Failure("ExportStl: failed to write file");
}

kernel::Result<kernel::Shape> IoPipeline::ImportStl(const std::filesystem::path& path) try {
    if (!std::filesystem::exists(path)) {
        return kernel::Result<kernel::Shape>::Failure("ImportStl: file not found");
    }
    TopoDS_Shape shape;
    StlAPI_Reader reader;
    if (!reader.Read(shape, process::PathToUtf8(path).c_str()) || shape.IsNull()) {
        return kernel::Result<kernel::Shape>::Failure("ImportStl: StlAPI_Reader failed");
    }
    return kernel::Result<kernel::Shape>::Success(FromOcct(shape));
} catch (const Standard_Failure& ex) {
    return kernel::Result<kernel::Shape>::Failure(
        std::string("ImportStl failed: ") + (ex.what() ? ex.what() : "unknown"));
} catch (const std::exception& ex) {
    return kernel::Result<kernel::Shape>::Failure(std::string("ImportStl failed: ") + ex.what());
}

kernel::Result<bool> IoPipeline::ExportObj(
    const kernel::Shape& shape,
    const std::filesystem::path& path,
    double linearDeflection) {
    const auto mesh = TessellateShape(shape, linearDeflection);
    if (!mesh) {
        return kernel::Result<bool>::Failure(mesh.error);
    }
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::ofstream ofs(path);
    if (!ofs) {
        return kernel::Result<bool>::Failure("ExportObj: failed to open file");
    }
    ofs << "# Exported by SPARK3D\n";
    for (const auto& p : mesh.value.positions) {
        ofs << "v " << p[0] << ' ' << p[1] << ' ' << p[2] << '\n';
    }
    for (const auto& n : mesh.value.normals) {
        ofs << "vn " << n[0] << ' ' << n[1] << ' ' << n[2] << '\n';
    }
    for (const auto& t : mesh.value.triangles) {
        ofs << "f " << (t[0] + 1) << "//" << (t[0] + 1) << ' '
            << (t[1] + 1) << "//" << (t[1] + 1) << ' '
            << (t[2] + 1) << "//" << (t[2] + 1) << '\n';
    }
    return kernel::Result<bool>::Success(static_cast<bool>(ofs));
}

kernel::Result<TriangleMesh> IoPipeline::ImportObj(const std::filesystem::path& path) {
    using Res = kernel::Result<TriangleMesh>;
    std::ifstream ifs(path);
    if (!ifs || !std::filesystem::is_regular_file(path)) {
        return Res::Failure("ImportObj: unable to open file");
    }
    TriangleMesh mesh;
    std::string line;
    for (std::size_t lineNo = 1; std::getline(ifs, line); ++lineNo) {
        auto fields = detail::SplitFields(std::string_view(line).substr(0, line.find('#')));
        if (fields.empty()) {
            continue;
        }
        const std::string_view tag = fields.front();
        fields.erase(fields.begin());
        if (tag == "v") {
            const auto p = ParseVertex(fields);
            if (!p) {
                return Res::Failure("ImportObj: invalid vertex" + AtLine(lineNo));
            }
            mesh.positions.push_back(*p);
        } else if (tag == "f") {
            std::vector<std::uint32_t> faceIdx;
            faceIdx.reserve(fields.size());
            for (const auto field : fields) {
                const auto idx = detail::ParseInt<std::int64_t>(field.substr(0, field.find('/')));
                // Positive indices count from 1; negative ones count back from the latest vertex.
                const std::int64_t zeroBased =
                    !idx ? -1 : (*idx > 0 ? *idx - 1 : static_cast<std::int64_t>(mesh.positions.size()) + *idx);
                if (!idx || *idx == 0 || zeroBased < 0 ||
                    zeroBased > std::numeric_limits<std::uint32_t>::max()) {
                    return Res::Failure("ImportObj: invalid face index" + AtLine(lineNo));
                }
                faceIdx.push_back(static_cast<std::uint32_t>(zeroBased));
            }
            if (faceIdx.size() < 3) {
                return Res::Failure("ImportObj: face has fewer than 3 vertices" + AtLine(lineNo));
            }
            for (std::size_t i = 1; i + 1 < faceIdx.size(); ++i) {
                mesh.triangles.push_back({faceIdx[0], faceIdx[i], faceIdx[i + 1]});
            }
        }
    }
    if (mesh.Empty()) {
        return Res::Failure("ImportObj: no triangles loaded");
    }
    if (!AllIndicesInRange(mesh)) {
        return Res::Failure("ImportObj: a face refers to a vertex that does not exist");
    }
    ComputeFallbackNormals(mesh);
    return Res::Success(std::move(mesh));
}

kernel::Result<bool> IoPipeline::ExportPly(
    const kernel::Shape& shape,
    const std::filesystem::path& path,
    double linearDeflection) {
    const auto mesh = TessellateShape(shape, linearDeflection);
    if (!mesh) {
        return kernel::Result<bool>::Failure(mesh.error);
    }
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    std::ofstream ofs(path);
    if (!ofs) {
        return kernel::Result<bool>::Failure("ExportPly: failed to open file");
    }
    ofs << "ply\nformat ascii 1.0\ncomment Exported by SPARK3D\n"
        << "element vertex " << mesh.value.positions.size() << '\n'
        << "property float x\nproperty float y\nproperty float z\n"
        << "element face " << mesh.value.triangles.size() << '\n'
        << "property list uchar int vertex_indices\nend_header\n";
    for (const auto& p : mesh.value.positions) {
        ofs << p[0] << ' ' << p[1] << ' ' << p[2] << '\n';
    }
    for (const auto& t : mesh.value.triangles) {
        ofs << "3 " << t[0] << ' ' << t[1] << ' ' << t[2] << '\n';
    }
    return kernel::Result<bool>::Success(static_cast<bool>(ofs));
}

kernel::Result<TriangleMesh> IoPipeline::ImportPly(const std::filesystem::path& path) {
    using Res = kernel::Result<TriangleMesh>;
    std::ifstream ifs(path);
    if (!ifs || !std::filesystem::is_regular_file(path)) {
        return Res::Failure("ImportPly: unable to open file");
    }
    std::string line;
    std::size_t lineNo = 0;
    std::size_t vertCount = 0;
    std::size_t faceCount = 0;
    bool inHeader = true;
    while (inHeader && std::getline(ifs, line)) {
        ++lineNo;
        const auto fields = detail::SplitFields(line);
        if (fields.empty()) {
            continue;
        }
        if (fields[0] == "format" && (fields.size() < 2 || fields[1] != "ascii")) {
            return Res::Failure("ImportPly: only ASCII PLY files are supported");
        }
        if (fields[0] == "element") {
            const auto count = fields.size() >= 3 ? detail::ParseInt<std::size_t>(fields[2]) : std::nullopt;
            if (!count) {
                return Res::Failure("ImportPly: invalid element count" + AtLine(lineNo));
            }
            if (fields[1] == "vertex") {
                vertCount = *count;
            } else if (fields[1] == "face") {
                faceCount = *count;
            }
        } else if (fields[0] == "end_header") {
            inHeader = false;
        }
    }
    // The counts come from the file, so they never size an allocation up front.
    TriangleMesh mesh;
    for (std::size_t i = 0; i < vertCount; ++i) {
        ++lineNo;
        if (!std::getline(ifs, line)) {
            return Res::Failure("ImportPly: file ends before all vertices were read");
        }
        const auto p = ParseVertex(detail::SplitFields(line));
        if (!p) {
            return Res::Failure("ImportPly: invalid vertex" + AtLine(lineNo));
        }
        mesh.positions.push_back(*p);
    }
    for (std::size_t i = 0; i < faceCount; ++i) {
        ++lineNo;
        if (!std::getline(ifs, line)) {
            return Res::Failure("ImportPly: file ends before all faces were read");
        }
        const auto fields = detail::SplitFields(line);
        const auto n = fields.empty() ? std::nullopt : detail::ParseInt<std::size_t>(fields[0]);
        if (!n || *n < 3 || *n > fields.size() - 1) {
            return Res::Failure("ImportPly: invalid face" + AtLine(lineNo));
        }
        std::vector<std::uint32_t> idx;
        idx.reserve(*n);
        for (std::size_t k = 1; k <= *n; ++k) {
            const auto v = detail::ParseInt<std::uint32_t>(fields[k]);
            if (!v) {
                return Res::Failure("ImportPly: invalid face index" + AtLine(lineNo));
            }
            idx.push_back(*v);
        }
        for (std::size_t k = 1; k + 1 < idx.size(); ++k) {
            mesh.triangles.push_back({idx[0], idx[k], idx[k + 1]});
        }
    }
    if (mesh.Empty()) {
        return Res::Failure("ImportPly: no triangles loaded");
    }
    if (!AllIndicesInRange(mesh)) {
        return Res::Failure("ImportPly: a face refers to a vertex that does not exist");
    }
    ComputeFallbackNormals(mesh);
    return Res::Success(std::move(mesh));
}

kernel::Result<bool> IoPipeline::ExportGltf(
    const AssemblyDocument& doc,
    const std::filesystem::path& path,
    double linearDeflection) {
    const TriangleMesh mesh = CollectAssemblyMesh(doc, linearDeflection, 0.35);
    if (mesh.Empty()) {
        return kernel::Result<bool>::Failure("ExportGltf: assembly has no geometry");
    }
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }

    const kernel::BoundingBox bb = ComputeMeshBounds(mesh);

    // Pack binary buffer: [indices (uint32)] [positions (float3)] [normals (float3)]
    std::vector<std::uint8_t> bin;
    const std::size_t idxByteOffset = 0;
    const std::size_t idxCount = mesh.triangles.size() * 3U;
    const std::size_t idxByteLen = idxCount * sizeof(std::uint32_t);
    bin.resize(idxByteLen);
    std::memcpy(bin.data(), mesh.triangles.data(), idxByteLen);
    PadBuffer4(bin, 0);

    const std::size_t posByteOffset = bin.size();
    const std::size_t posByteLen = mesh.positions.size() * 3U * sizeof(float);
    bin.resize(posByteOffset + posByteLen);
    std::memcpy(bin.data() + posByteOffset, mesh.positions.data(), posByteLen);
    PadBuffer4(bin, 0);

    const std::size_t nrmByteOffset = bin.size();
    const std::size_t nrmByteLen = mesh.normals.size() * 3U * sizeof(float);
    bin.resize(nrmByteOffset + nrmByteLen);
    std::memcpy(bin.data() + nrmByteOffset, mesh.normals.data(), nrmByteLen);
    PadBuffer4(bin, 0);

    nlohmann::json gltf;
    gltf["asset"] = {{"version", "2.0"}, {"generator", "SPARK3D glTF 2.0 Exporter"}};
    gltf["scene"] = 0;
    gltf["scenes"] = nlohmann::json::array({{{"nodes", {0}}}});
    gltf["nodes"] = nlohmann::json::array({{{"mesh", 0}, {"name", doc.name}}});
    gltf["materials"] = nlohmann::json::array({{
        {"name", "SPARK3D_Default"},
        {"pbrMetallicRoughness", {
            {"baseColorFactor", {0.76, 0.80, 0.85, 1.0}},
            {"metallicFactor", 0.15},
            {"roughnessFactor", 0.55},
        }},
    }});
    gltf["meshes"] = nlohmann::json::array({{
        {"name", doc.name},
        {"primitives", nlohmann::json::array({{
            {"attributes", {{"POSITION", 1}, {"NORMAL", 2}}},
            {"indices", 0},
            {"material", 0},
        }})},
    }});
    gltf["buffers"] = nlohmann::json::array({{{"byteLength", bin.size()}}});
    gltf["bufferViews"] = nlohmann::json::array({
        {{"buffer", 0}, {"byteOffset", idxByteOffset}, {"byteLength", idxByteLen}, {"target", 34963}},
        {{"buffer", 0}, {"byteOffset", posByteOffset}, {"byteLength", posByteLen}, {"target", 34962}},
        {{"buffer", 0}, {"byteOffset", nrmByteOffset}, {"byteLength", nrmByteLen}, {"target", 34962}},
    });
    gltf["accessors"] = nlohmann::json::array({
        {{"bufferView", 0}, {"componentType", 5125}, {"count", idxCount}, {"type", "SCALAR"}},
        {
            {"bufferView", 1},
            {"componentType", 5126},
            {"count", mesh.positions.size()},
            {"type", "VEC3"},
            {"min", {bb.min.x, bb.min.y, bb.min.z}},
            {"max", {bb.max.x, bb.max.y, bb.max.z}},
        },
        {{"bufferView", 2}, {"componentType", 5126}, {"count", mesh.normals.size()}, {"type", "VEC3"}},
    });

    const std::string jsonStr = gltf.dump();
    std::vector<std::uint8_t> jsonChunk(jsonStr.begin(), jsonStr.end());
    PadBuffer4(jsonChunk, 0x20); // JSON chunk padded with ASCII spaces per glTF 2.0 spec

    const std::uint32_t totalLen =
        12U + 8U + static_cast<std::uint32_t>(jsonChunk.size()) +
        8U + static_cast<std::uint32_t>(bin.size());

    std::vector<std::uint8_t> out;
    out.reserve(totalLen);
    // GLB header: magic "glTF", version 2, totalLength
    AppendLe32(out, 0x46546C67U);
    AppendLe32(out, 2U);
    AppendLe32(out, totalLen);
    // Chunk 0: JSON
    AppendLe32(out, static_cast<std::uint32_t>(jsonChunk.size()));
    AppendLe32(out, 0x4E4F534AU);
    out.insert(out.end(), jsonChunk.begin(), jsonChunk.end());
    // Chunk 1: BIN
    AppendLe32(out, static_cast<std::uint32_t>(bin.size()));
    AppendLe32(out, 0x004E4942U);
    out.insert(out.end(), bin.begin(), bin.end());

    std::ofstream ofs(path, std::ios::binary);
    if (!ofs) {
        return kernel::Result<bool>::Failure("ExportGltf: failed to open output file");
    }
    ofs.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    return kernel::Result<bool>::Success(static_cast<bool>(ofs));
}

kernel::Result<TriangleMesh> IoPipeline::ImportGltf(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs || !std::filesystem::is_regular_file(path)) {
        return kernel::Result<TriangleMesh>::Failure("ImportGltf: unable to open file");
    }
    const auto fileSize = static_cast<std::size_t>(ifs.tellg());
    if (fileSize < 20) {
        return kernel::Result<TriangleMesh>::Failure("ImportGltf: file too small for GLB header");
    }
    ifs.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> data(fileSize);
    ifs.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(fileSize));
    if (!ifs) {
        return kernel::Result<TriangleMesh>::Failure("ImportGltf: unable to read file");
    }

    const std::uint32_t magic = ReadLe32(data, 0);
    const std::uint32_t version = ReadLe32(data, 4);
    if (magic != 0x46546C67U || version != 2U) {
        return kernel::Result<TriangleMesh>::Failure("ImportGltf: invalid GLB v2 magic/version");
    }

    std::size_t offset = 12;
    nlohmann::json gltf;
    const std::uint8_t* binPtr = nullptr;
    std::size_t binSize = 0;

    while (offset + 8 <= data.size()) {
        const std::uint32_t chunkLen = ReadLe32(data, offset);
        const std::uint32_t chunkType = ReadLe32(data, offset + 4);
        offset += 8;
        if (chunkLen > data.size() - offset) {
            return kernel::Result<TriangleMesh>::Failure("ImportGltf: truncated GLB chunk");
        }
        if (chunkType == 0x4E4F534AU) {
            const std::string jsonText(reinterpret_cast<const char*>(data.data() + offset), chunkLen);
            gltf = nlohmann::json::parse(jsonText, nullptr, false);
            if (gltf.is_discarded()) {
                return kernel::Result<TriangleMesh>::Failure("ImportGltf: invalid JSON chunk");
            }
        } else if (chunkType == 0x004E4942U) {
            binPtr = data.data() + offset;
            binSize = chunkLen;
        }
        offset += chunkLen;
    }

    if (!binPtr || gltf.is_null()) {
        return kernel::Result<TriangleMesh>::Failure("ImportGltf: missing JSON or BIN chunk");
    }

    try {
        TriangleMesh mesh = ReadGltfMesh(gltf, binPtr, binSize);
        ComputeFallbackNormals(mesh);
        return kernel::Result<TriangleMesh>::Success(std::move(mesh));
    } catch (const std::exception& ex) {
        return kernel::Result<TriangleMesh>::Failure(std::string("ImportGltf failed: ") + ex.what());
    }
}

kernel::Result<bool> IoPipeline::Export3mf(
    const AssemblyDocument& doc,
    const std::filesystem::path& path,
    double linearDeflection) {
    const TriangleMesh mesh = CollectAssemblyMesh(doc, linearDeflection, 0.35);
    if (mesh.Empty()) {
        return kernel::Result<bool>::Failure("Export3mf: assembly has no geometry");
    }
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    try {
        Lib3MF::PWrapper wrapper = Lib3MF::CWrapper::loadLibrary();
        Lib3MF::PModel model = wrapper->CreateModel();
        model->SetUnit(Lib3MF::eModelUnit::MilliMeter);

        Lib3MF::PMeshObject meshObj = model->AddMeshObject();
        meshObj->SetName(doc.name);

        std::vector<Lib3MF::sPosition> verts;
        verts.reserve(mesh.positions.size());
        for (const auto& p : mesh.positions) {
            verts.push_back({{p[0], p[1], p[2]}});
        }
        std::vector<Lib3MF::sTriangle> tris;
        tris.reserve(mesh.triangles.size());
        for (const auto& t : mesh.triangles) {
            tris.push_back({{t[0], t[1], t[2]}});
        }
        meshObj->SetGeometry(verts, tris);
        model->AddBuildItem(meshObj.get(), wrapper->GetIdentityTransform());

        Lib3MF::PWriter writer = model->QueryWriter("3mf");
        writer->WriteToFile(process::PathToUtf8(path));
        return kernel::Result<bool>::Success(true);
    } catch (const std::exception& ex) {
        return kernel::Result<bool>::Failure(std::string("Export3mf failed: ") + ex.what());
    }
}

kernel::Result<TriangleMesh> IoPipeline::Import3mf(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path)) {
        return kernel::Result<TriangleMesh>::Failure("Import3mf: file not found");
    }
    try {
        Lib3MF::PWrapper wrapper = Lib3MF::CWrapper::loadLibrary();
        Lib3MF::PModel model = wrapper->CreateModel();
        Lib3MF::PReader reader = model->QueryReader("3mf");
        reader->ReadFromFile(process::PathToUtf8(path));

        TriangleMesh mesh;
        Lib3MF::PMeshObjectIterator it = model->GetMeshObjects();
        while (it->MoveNext()) {
            Lib3MF::PMeshObject obj = it->GetCurrentMeshObject();
            std::vector<Lib3MF::sPosition> verts;
            std::vector<Lib3MF::sTriangle> tris;
            obj->GetVertices(verts);
            obj->GetTriangleIndices(tris);

            const auto base = static_cast<std::uint32_t>(mesh.positions.size());
            for (const auto& v : verts) {
                mesh.positions.push_back({v.m_Coordinates[0], v.m_Coordinates[1], v.m_Coordinates[2]});
            }
            for (const auto& t : tris) {
                mesh.triangles.push_back({base + t.m_Indices[0], base + t.m_Indices[1], base + t.m_Indices[2]});
            }
        }
        if (mesh.Empty()) {
            return kernel::Result<TriangleMesh>::Failure("Import3mf: no mesh objects found");
        }
        ComputeFallbackNormals(mesh);
        return kernel::Result<TriangleMesh>::Success(std::move(mesh));
    } catch (const std::exception& ex) {
        return kernel::Result<TriangleMesh>::Failure(std::string("Import3mf failed: ") + ex.what());
    }
}

} // namespace spark3d::io
