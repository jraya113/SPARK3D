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
#include <StlAPI_Writer.hxx>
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

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <limits>
#include <sstream>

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
    const TopoDS_Shape occt = ToOcct(shape);
    if (occt.IsNull()) {
        return kernel::Result<bool>::Failure("ExportStl: shape is null");
    }
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path());
    }
    BRepMesh_IncrementalMesh mesher(occt, linearDeflection, false, 0.35, true);
    mesher.Perform();
    StlAPI_Writer writer;
    writer.ASCIIMode() = !binary;
    const bool ok = writer.Write(occt, process::PathToUtf8(path).c_str());
    return ok ? kernel::Result<bool>::Success(true)
              : kernel::Result<bool>::Failure("ExportStl: StlAPI_Writer failed");
}

kernel::Result<kernel::Shape> IoPipeline::ImportStl(const std::filesystem::path& path) {
    if (!std::filesystem::exists(path)) {
        return kernel::Result<kernel::Shape>::Failure("ImportStl: file not found");
    }
    TopoDS_Shape shape;
    StlAPI_Reader reader;
    if (!reader.Read(shape, process::PathToUtf8(path).c_str()) || shape.IsNull()) {
        return kernel::Result<kernel::Shape>::Failure("ImportStl: StlAPI_Reader failed");
    }
    return kernel::Result<kernel::Shape>::Success(FromOcct(shape));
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
    std::ifstream ifs(path);
    if (!ifs) {
        return kernel::Result<TriangleMesh>::Failure("ImportObj: unable to open file");
    }
    TriangleMesh mesh;
    std::string line;
    while (std::getline(ifs, line)) {
        std::istringstream iss(line);
        std::string tag;
        iss >> tag;
        if (tag == "v") {
            float x = 0.0f, y = 0.0f, z = 0.0f;
            if (iss >> x >> y >> z) {
                mesh.positions.push_back({x, y, z});
            }
        } else if (tag == "f") {
            std::vector<std::uint32_t> faceIdx;
            std::string tok;
            while (iss >> tok) {
                const auto slash = tok.find('/');
                const int idx = std::stoi(tok.substr(0, slash));
                if (idx > 0) {
                    faceIdx.push_back(static_cast<std::uint32_t>(idx - 1));
                }
            }
            for (std::size_t i = 1; i + 1 < faceIdx.size(); ++i) {
                mesh.triangles.push_back({faceIdx[0], faceIdx[i], faceIdx[i + 1]});
            }
        }
    }
    if (mesh.Empty()) {
        return kernel::Result<TriangleMesh>::Failure("ImportObj: no triangles loaded");
    }
    ComputeFallbackNormals(mesh);
    return kernel::Result<TriangleMesh>::Success(std::move(mesh));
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
    std::ifstream ifs(path);
    if (!ifs) {
        return kernel::Result<TriangleMesh>::Failure("ImportPly: unable to open file");
    }
    std::string line;
    std::size_t vertCount = 0;
    std::size_t faceCount = 0;
    bool inHeader = true;
    while (inHeader && std::getline(ifs, line)) {
        std::istringstream iss(line);
        std::string word;
        iss >> word;
        if (word == "element") {
            std::string type;
            std::size_t count = 0;
            iss >> type >> count;
            if (type == "vertex") {
                vertCount = count;
            } else if (type == "face") {
                faceCount = count;
            }
        } else if (word == "end_header") {
            inHeader = false;
        }
    }
    TriangleMesh mesh;
    mesh.positions.reserve(vertCount);
    for (std::size_t i = 0; i < vertCount && std::getline(ifs, line); ++i) {
        std::istringstream iss(line);
        float x = 0.0f, y = 0.0f, z = 0.0f;
        if (iss >> x >> y >> z) {
            mesh.positions.push_back({x, y, z});
        }
    }
    mesh.triangles.reserve(faceCount);
    for (std::size_t i = 0; i < faceCount && std::getline(ifs, line); ++i) {
        std::istringstream iss(line);
        std::size_t n = 0;
        if ((iss >> n) && n >= 3) {
            std::vector<std::uint32_t> idx(n);
            for (std::size_t k = 0; k < n; ++k) {
                iss >> idx[k];
            }
            for (std::size_t k = 1; k + 1 < n; ++k) {
                mesh.triangles.push_back({idx[0], idx[k], idx[k + 1]});
            }
        }
    }
    if (mesh.Empty()) {
        return kernel::Result<TriangleMesh>::Failure("ImportPly: no triangles loaded");
    }
    ComputeFallbackNormals(mesh);
    return kernel::Result<TriangleMesh>::Success(std::move(mesh));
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
    if (!ifs) {
        return kernel::Result<TriangleMesh>::Failure("ImportGltf: unable to open file");
    }
    const auto fileSize = static_cast<std::size_t>(ifs.tellg());
    if (fileSize < 20) {
        return kernel::Result<TriangleMesh>::Failure("ImportGltf: file too small for GLB header");
    }
    ifs.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> data(fileSize);
    ifs.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(fileSize));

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
        if (offset + chunkLen > data.size()) {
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

    const auto& prim = gltf["meshes"][0]["primitives"][0];
    const int idxAccIdx = prim["indices"].get<int>();
    const int posAccIdx = prim["attributes"]["POSITION"].get<int>();
    const auto& idxAcc = gltf["accessors"][idxAccIdx];
    const auto& posAcc = gltf["accessors"][posAccIdx];
    const auto& idxView = gltf["bufferViews"][idxAcc["bufferView"].get<int>()];
    const auto& posView = gltf["bufferViews"][posAcc["bufferView"].get<int>()];

    const std::size_t posOffset = posView.value("byteOffset", 0UL) + posAcc.value("byteOffset", 0UL);
    const std::size_t posCount = posAcc["count"].get<std::size_t>();
    const std::size_t idxOffset = idxView.value("byteOffset", 0UL) + idxAcc.value("byteOffset", 0UL);
    const std::size_t idxCount = idxAcc["count"].get<std::size_t>();
    const int idxCompType = idxAcc["componentType"].get<int>();

    if (posOffset + posCount * 3 * sizeof(float) > binSize) {
        return kernel::Result<TriangleMesh>::Failure("ImportGltf: position accessor out of bounds");
    }

    TriangleMesh mesh;
    mesh.positions.resize(posCount);
    std::memcpy(mesh.positions.data(), binPtr + posOffset, posCount * 3 * sizeof(float));

    std::vector<std::uint32_t> indices(idxCount);
    if (idxCompType == 5125) {
        std::memcpy(indices.data(), binPtr + idxOffset, idxCount * sizeof(std::uint32_t));
    } else if (idxCompType == 5123) {
        for (std::size_t i = 0; i < idxCount; ++i) {
            std::uint16_t v = 0;
            std::memcpy(&v, binPtr + idxOffset + i * sizeof(std::uint16_t), sizeof(v));
            indices[i] = v;
        }
    } else {
        return kernel::Result<TriangleMesh>::Failure("ImportGltf: unsupported index componentType");
    }

    for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
        mesh.triangles.push_back({indices[i], indices[i + 1], indices[i + 2]});
    }
    ComputeFallbackNormals(mesh);
    return kernel::Result<TriangleMesh>::Success(std::move(mesh));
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
