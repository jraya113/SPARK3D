// Samples of 3D models, 2D drawings and points from a scanner
#include "file_readers.hpp"
#include "sample_files.hpp"

#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepBuilderAPI_Copy.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRep_Builder.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Compound.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <cstdint>
#include <cstring>
#include <functional>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>

namespace spark3d::tests::samples {

namespace {

using io::IoPipeline;
using kernel::KernelAdapter;

/// A plate with a hole, and a ball, each with a name and a color
io::AssemblyDocument Model() {
    kernel::HoleSpec hole;
    hole.axis = {{10, 8, 5}, {0, 0, -1}};
    hole.diameter = 6.0;
    hole.throughAll = true;
    io::AssemblyDocument model;
    io::AssemblyNode plate;
    plate.name = "Plate";
    plate.shape = KernelAdapter::MakeHole(KernelAdapter::MakeBox(20, 16, 5).value, hole).value;
    plate.color = {0.2, 0.4, 0.6, 1.0};
    plate.hasColor = true;
    io::AssemblyNode ball;
    ball.name = "Ball";
    ball.shape = KernelAdapter::MakeSphere(4.0).value;
    model.roots = {plate, ball};
    return model;
}

/// A plate with triangles on its faces, a moved copy of it, and a body that is only triangles
kernel::Shape MovedAndMeshed() {
    const TopoDS_Shape plate = BRepBuilderAPI_Copy(kernel::OcctShape(Model().roots[0].shape)).Shape();
    BRepMesh_IncrementalMesh(plate, 1.0);
    kernel::Triangles corner;
    corner.points = {{0, 0, 0}, {10, 0, 0}, {0, 10, 0}, {0, 0, 10}};
    corner.corners = {{0, 2, 1}, {0, 1, 3}, {1, 2, 3}, {0, 3, 2}};
    gp_Trsf move;
    move.SetTranslation(gp_Vec(30, 0, 0));
    TopoDS_Compound all;
    const BRep_Builder builder;
    builder.MakeCompound(all);
    builder.Add(all, plate);
    builder.Add(all, plate.Moved(TopLoc_Location(move)));
    builder.Add(all, kernel::OcctShape(kernel::MakeMeshShape(corner).value));
    return kernel::FromOcctShape(all);
}

/// What `write` puts into a file
std::string Written(const Folder& folder, const std::string& name, const std::function<kernel::Result<bool>(const std::filesystem::path&)>& write) {
    const auto result = write(folder / name);
    if (!result) {
        throw std::runtime_error("The sample " + name + " could not be written: " + result.error);
    }
    return ReadBytes(folder / name);
}

template <class Number>
void Put(std::string& out, std::size_t at, Number value) {
    std::memcpy(out.data() + at, &value, sizeof(Number));
}

/// Text in which each line holds the code and the value of a DXF file
std::string DxfText(const std::string& pairs) {
    std::string text;
    std::istringstream lines(pairs);
    for (std::string line; std::getline(lines, line);) {
        const auto space = line.find(' ');
        text += line.substr(0, space) + "\n" + line.substr(space + 1) + "\n";
    }
    return text;
}

std::string GltfText(const std::string& buffer) {
    return R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],)"
           R"("nodes":[{"scale":[0.01,0.01,0.01],"children":[1]},{"name":"Box","mesh":0,"translation":[5,0,0],"rotation":[0,0,0,1]}],)"
           R"("meshes":[{"primitives":[{"attributes":{"POSITION":0},"indices":1}]}],)"
           R"("buffers":[{)" + buffer + R"("byteLength":44}],)"
           R"("bufferViews":[{"buffer":0,"byteLength":36,"byteStride":12},{"buffer":0,"byteOffset":36,"byteLength":6}],)"
           R"("accessors":[{"bufferView":0,"componentType":5126,"count":3,"type":"VEC3"},)"
           R"({"bufferView":1,"componentType":5123,"count":3,"type":"SCALAR"}]})";
}

} // namespace

Files Step(const Folder& folder) {
    return {Written(folder, "good.step", [](const auto& path) { return IoPipeline::ExportStep(Model(), path); })};
}

Files Iges(const Folder& folder) {
    return {Written(folder, "good.igs", [](const auto& path) { return IoPipeline::ExportIges(Model(), path); })};
}

Files Brep(const Folder& folder) {
    return {
        Written(folder, "good.brep", [](const auto& path) { return IoPipeline::ExportBrep(Model().roots[0].shape, path); }),
        Written(folder, "meshed.brep", [](const auto& path) { return IoPipeline::ExportBrep(MovedAndMeshed(), path); }),
    };
}

Files Stl(const Folder& folder) {
    const auto shape = Model().roots[0].shape;
    return {Written(folder, "binary.stl", [&](const auto& path) { return IoPipeline::ExportStl(shape, path, true, 1.0); }),
            Written(folder, "text.stl", [&](const auto& path) { return IoPipeline::ExportStl(shape, path, false, 1.0); })};
}

Files Obj(const Folder&) {
    return {"# text\nmtllib a.mtl\no First\nv 0 0 0\nv 1 0 0 0.5 0.5 0.5\nv 0 1 0\nvt 0 0\nvn 0 0 1\nusemtl red\nf 1/1/1 2/1/1 3/1/1\n"
            "g Second\nv 0 0 5\nv 1 0 5\nv 1 1 5\nv 0 1 5\nf -4//1 -3//1 -2//1 -1//1\nf 4 5 \\\n 6\n"};
}

Files Ply(const Folder& folder) {
    return {"ply\nformat ascii 1.0\ncomment text\nelement vertex 4\nproperty float x\nproperty float y\nproperty float z\nproperty uchar red\n"
            "element face 2\nproperty list uchar int vertex_indices\nend_header\n0 0 0 1\n1 0 0 2\n1 1 0 3\n0 1 0 4\n4 0 1 2 3\n3 0 1 2\n",
            Written(folder, "binary.ply", [](const auto& path) { return IoPipeline::ExportPly(Model(), path, {1.0, 1.0}); })};
}

Files Gltf(const Folder&) {
    // Three points and the numbers of the corners
    return {GltfText(R"("uri":"data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAABAAIAAAA=",)")};
}

Files Glb(const Folder& folder) {
    return {Written(folder, "good.glb", [](const auto& path) { return IoPipeline::ExportGltf(Model(), path, {1.0, 1.0}); })};
}

Files ThreeMf(const Folder& folder) {
    return {Written(folder, "good.3mf", [](const auto& path) { return IoPipeline::Export3mf(Model(), path, {1.0, 1.0}); })};
}

Files Svg(const Folder&) {
    return {"<?xml version=\"1.0\"?><!DOCTYPE svg><svg width=\"100mm\" viewBox=\"0 0 200 100\">"
            "<style><![CDATA[ a > b {} ]]></style><defs><circle r=\"9\"/></defs><!-- text -->"
            "<g transform=\"translate(10, 5) scale(2) rotate(30 1 2) matrix(1 0 0 1 0 0) skewX(3)\"><circle cx='1' cy='1' r='3'/><ellipse rx='3' ry='2'/></g>"
            "<line x2='1'/><rect width='10' height='6' rx='1'/><text>Hi &amp; &#65;</text><circle r='4' style='display: none'/>"
            "<polyline points='0,0 1,1 2,0'/><polygon points='0 0 1 1 2 0'/>"
            "<path d='M0,0h10v5L0 5zM0 0C0 3 3 3 3 0S6-3 6 0q1 1 2 0t2 0A5 5 0 01 20 0a2 1 30 1 0 1 0'/></svg>"};
}

Files Dxf(const Folder&) {
    return {DxfText("0 SECTION\n2 HEADER\n9 $INSUNITS\n70 1\n0 ENDSEC\n"
                    "0 SECTION\n2 BLOCKS\n0 BLOCK\n8 0\n2 HOLE\n10 1\n20 1\n0 CIRCLE\n8 0\n10 1\n20 1\n40 2\n0 ENDBLK\n"
                    "0 BLOCK\n2 *D1\n10 0\n20 0\n0 LINE\n10 0\n20 9\n11 5\n21 9\n0 SOLID\n10 0\n20 9\n11 1\n21 9.2\n12 1\n22 8.8\n"
                    "0 MTEXT\n10 2\n20 9\n40 3\n71 5\n3 {\\fArial|b0;%%c5\\S+0.1^\n1 -0.2;}\\P\\U+2300x\n0 ENDBLK\n0 ENDSEC\n"
                    "0 SECTION\n2 ENTITIES\n0 DIMENSION\n2 *D1\n10 0\n20 9\n0 LINE\n8 CUT\n10 0\n20 0\n11 5\n21 5\n"
                    "0 LWPOLYLINE\n8 CUT\n90 3\n70 1\n10 0\n20 0\n10 10\n20 0\n42 1\n10 10\n20 10\n"
                    "0 ARC\n8 CUT\n10 0\n20 0\n40 5\n50 0\n51 90\n230 -1\n0 ELLIPSE\n8 CUT\n10 0\n20 0\n11 8\n21 0\n40 0.5\n41 0\n42 6.28\n"
                    "0 INSERT\n8 HOLES\n2 HOLE\n10 20\n20 30\n41 2\n42 2\n50 90\n70 2\n71 2\n44 10\n45 10\n"
                    "0 SPLINE\n8 CUT\n70 8\n71 2\n40 0\n40 0\n40 0\n40 1\n40 1\n40 1\n41 1\n41 0.7\n41 1\n10 1\n20 0\n10 1\n20 1\n10 0\n20 1\n"
                    "0 SPLINE\n8 CUT\n71 3\n74 3\n11 0\n21 0\n11 1\n21 1\n11 2\n21 0\n0 POINT\n8 CUT\n10 7\n20 8\n0 TEXT\n8 NOTE\n10 0\n20 0\n40 3\n1 Hello\n"
                    "0 POLYLINE\n8 CUT\n70 0\n0 VERTEX\n10 0\n20 0\n0 VERTEX\n10 4\n20 0\n42 0.5\n0 VERTEX\n10 4\n20 4\n0 SEQEND\n0 ENDSEC\n0 EOF\n")};
}

Files Pdf(const Folder& folder) {
    const std::string content = "q 2 0 0 2 10 0 cm 0 0 m 5 0 l 5 .5 l h S Q 0 0 10 20 re S\n/OC /L1 BDC /Fm Do EMC (a \\( text) Tj\n"
                                "60 50 m 60 55.5 55.5 60 50 60 c 44 60 40 55 v 40 44 50 40 y S [3 2] 0 d 1 0 0 RG";
    const std::string form = "0 0 m 1 0 l S";
    io::Drawing2D drawing;
    drawing.visibleSharp.push_back({{{0, 0}, {40, 0}, {40, 30}}, false});
    drawing.maxPt = {40, 30};
    return {"%PDF-1.7\n1 0 obj\n<</Type/Catalog/Pages 2 0 R>>\nendobj\n"
            "2 0 obj <</Type/Pages/Kids[3 0 R]/Count 1/Resources<</XObject<</Fm 10 0 R>>/Properties<</L1 11 0 R>>>>>> endobj\n"
            "3 0 obj <</Type/Page/Parent 2 0 R/MediaBox[0 0 200 200]/Contents 4 0 R/Rotate 90>> endobj\n"
            "4 0 obj <</Length " + std::to_string(content.size()) + ">>\nstream\n" + content + "\nendstream\nendobj\n"
            "10 0 obj <</Type/XObject/Subtype/Form/Matrix[3 0 0 3 0 0]/Length " + std::to_string(form.size()) + ">> stream\n" + form +
            "\nendstream endobj\n11 0 obj <</Type/OCG/Name(Walls)>> endobj\ntrailer <</Root 1 0 R>>\n%%EOF\n",
            Written(folder, "packed.pdf", [&](const auto& path) { return IoPipeline::ExportDrawingPdf2D(drawing, path); })};
}

Files Xyz(const Folder&) {
    return {"x y z r g b\n1 2 3 255 0 10\r\n1.5;2;3;0;0;0\n\n# remark\n2,2,3,1,2,3\n"};
}

Files Pts(const Folder&) {
    return {"2\n0 0 0 -1200 10 20 30\n1 1 1 5 40 50 60\n"};
}

Files Ptx(const Folder&) {
    return {"1\n2\n0 0 0\n1 0 0\n0 1 0\n0 0 1\n1 0 0 0\n0 1 0 0\n0 0 1 0\n10 0 0 1\n0 0 0 0\n1 2 3 0.5\n"};
}

Files Las(const Folder&) {
    std::string las(227 + 2 * 26, '\0');
    las.replace(0, 4, "LASF");
    Put(las, 94, std::uint16_t{227});
    Put(las, 96, std::uint32_t{227});
    Put(las, 104, std::uint8_t{2});
    Put(las, 105, std::uint16_t{26});
    Put(las, 107, std::uint32_t{2});
    for (const std::size_t at : {131U, 139U, 147U}) {
        Put(las, at, 0.01);
    }
    Put(las, 155, 100.0);
    Put(las, 227, std::int32_t{250});
    Put(las, 227 + 20, std::uint16_t{65535});
    return {las};
}

Files PlyPoints(const Folder&) {
    std::string ply = "ply\nformat binary_little_endian 1.0\nelement vertex 2\nproperty double x\nproperty float y\nproperty float z\n"
                      "property uchar red\nproperty uchar green\nproperty uchar blue\nend_header\n";
    const std::size_t start = ply.size();
    ply.resize(start + 2 * 19);
    Put(ply, start, 500000.25);
    Put(ply, start + 19, 500001.25);
    return {ply};
}

} // namespace spark3d::tests::samples
