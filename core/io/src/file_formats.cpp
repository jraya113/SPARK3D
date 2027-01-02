#include "spark3d/io/file_formats.hpp"

#include "mesh_parts.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/occt_shape.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/process/process_runner.hpp"

#include <BRepBuilderAPI_MakeSolid.hxx>
#include <BRepBuilderAPI_Sewing.hxx>
#include <BRepLib.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Standard_Failure.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Compound.hxx>
#include <TopoDS_Iterator.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>

#include <algorithm>
#include <array>
#include <cmath>
#include <sstream>
#include <utility>

namespace spark3d::io {

namespace {

constexpr std::array<std::string_view, 2> kStep{"step", "stp"};
constexpr std::array<std::string_view, 2> kIges{"igs", "iges"};
constexpr std::array<std::string_view, 2> kBrep{"brep", "brp"};
constexpr std::array<std::string_view, 1> kStl{"stl"};
constexpr std::array<std::string_view, 1> k3mf{"3mf"};
constexpr std::array<std::string_view, 1> kObj{"obj"};
constexpr std::array<std::string_view, 1> kPly{"ply"};
constexpr std::array<std::string_view, 2> kGltf{"glb", "gltf"};

constexpr std::array kFormats{
    FileFormat{FileKind::Step, "STEP", kStep, false, true},  FileFormat{FileKind::Iges, "IGES", kIges, false, true},
    FileFormat{FileKind::Brep, "BREP", kBrep, false, false}, FileFormat{FileKind::Stl, "STL", kStl, true, false},
    FileFormat{FileKind::ThreeMf, "3MF", k3mf, true, true},  FileFormat{FileKind::Obj, "OBJ", kObj, true, false},
    FileFormat{FileKind::Ply, "PLY", kPly, true, false},     FileFormat{FileKind::Gltf, "glTF", kGltf, true, true},
};

kernel::Result<kernel::Shape> ToKernel(const TopoDS_Shape& shape) {
    std::ostringstream text;
    BRepTools::Write(shape, text);
    return kernel::KernelAdapter::DeserializeBrep(text.str());
}

bool HasSolid(const TopoDS_Shape& shape) {
    return TopExp_Explorer(shape, TopAbs_SOLID).More();
}

/// Joins loose faces along their edges. Closed shells become solids in `solids`, and everything
/// else ends up in `rest`.
void JoinFaces(const std::vector<TopoDS_Shape>& faces, std::vector<TopoDS_Shape>& solids,
               std::vector<TopoDS_Shape>& rest) {
    constexpr double kGap = 0.01; // Millimeters. Many programs write IGES files with gaps like this.
    BRepBuilderAPI_Sewing sewing(kGap);
    for (const auto& face : faces) {
        sewing.Add(face);
    }
    sewing.Perform();
    if (sewing.SewedShape().IsNull()) {
        rest = faces;
        return;
    }
    const auto addShell = [&solids, &rest](const TopoDS_Shell& shell) {
        TopoDS_Solid solid;
        if (BRep_Tool::IsClosed(shell)) {
            solid = BRepBuilderAPI_MakeSolid(shell).Solid();
        }
        if (!solid.IsNull() && BRepLib::OrientClosedSolid(solid)) {
            solids.push_back(solid);
        } else {
            rest.push_back(shell);
        }
    };
    for (TopExp_Explorer shells(sewing.SewedShape(), TopAbs_SHELL); shells.More(); shells.Next()) {
        addShell(TopoDS::Shell(shells.Current()));
    }
    for (TopExp_Explorer loose(sewing.SewedShape(), TopAbs_FACE, TopAbs_SHELL); loose.More(); loose.Next()) {
        // One face can be closed on its own, such as a sphere.
        TopoDS_Shell shell;
        BRep_Builder builder;
        builder.MakeShell(shell);
        builder.Add(shell, loose.Current());
        shell.Closed(BRep_Tool::IsClosed(shell));
        addShell(shell);
    }
}

/// Copies, because sewing writes to the shape.
TopoDS_Shape FreeCopy(const kernel::Shape& shape) {
    const auto copy = kernel::KernelAdapter::DeepCopy(shape);
    return copy ? kernel::OcctShape(copy.value) : TopoDS_Shape();
}

void ListParts(const AssemblyNode& node, std::vector<AssemblyNode>& out) {
    if (!node.shape.IsNull()) {
        out.push_back({node.name, node.shape, node.color, node.hasColor, node.pmi, {}, node.material, node.density});
    }
    for (const auto& child : node.children) {
        ListParts(child, out);
    }
}

/// Turns parts that are only faces into solids where they are closed.
kernel::Result<std::vector<AssemblyNode>> MakeSolids(const std::vector<AssemblyNode>& parts) {
    using Res = kernel::Result<std::vector<AssemblyNode>>;
    std::vector<AssemblyNode> out;
    std::vector<TopoDS_Shape> open;
    const auto add = [&out](const AssemblyNode& like, const TopoDS_Shape& shape) {
        auto made = ToKernel(shape);
        if (made) {
            out.push_back({like.name, std::move(made.value), like.color, like.hasColor, like.pmi, {}, like.material, like.density});
        }
        return made.ok;
    };
    for (const auto& part : parts) {
        const TopoDS_Shape shape = FreeCopy(part.shape);
        if (shape.IsNull() || HasSolid(shape) || !TopExp_Explorer(shape, TopAbs_FACE).More()) {
            out.push_back(part);
            continue;
        }
        std::vector<TopoDS_Shape> solids;
        std::vector<TopoDS_Shape> rest;
        JoinFaces({shape}, solids, rest);
        for (const auto& solid : solids) {
            if (!add(part, solid)) {
                rest.push_back(solid);
            }
        }
        open.insert(open.end(), rest.begin(), rest.end());
    }
    if (open.empty()) {
        return Res::Success(std::move(out));
    }
    // Some files give every face a part of its own.
    std::vector<TopoDS_Shape> solids;
    std::vector<TopoDS_Shape> rest;
    JoinFaces(open, solids, rest);
    AssemblyNode loose;
    loose.name = "Imported Part";
    for (const auto& solid : solids) {
        if (!add(loose, solid)) {
            rest.push_back(solid);
        }
    }
    loose.name = "Imported Surface";
    for (const auto& surface : rest) {
        if (!add(loose, surface)) {
            return Res::Failure("A surface in the file is damaged");
        }
    }
    return Res::Success(std::move(out));
}

/// A BREP file holds one shape. When that is a group of bodies, each becomes a part.
std::vector<AssemblyNode> SplitGroup(const std::string& name, const kernel::Shape& shape) {
    std::vector<AssemblyNode> parts;
    const TopoDS_Shape& group = kernel::OcctShape(shape);
    if (group.ShapeType() == TopAbs_COMPOUND) {
        for (TopoDS_Iterator part(group); part.More(); part.Next()) {
            auto body = ToKernel(part.Value());
            if (!body || !(HasSolid(part.Value()) || kernel::IsMesh(body.value))) {
                parts.clear();
                break;
            }
            parts.push_back({name + ' ' + std::to_string(parts.size() + 1), std::move(body.value), {}, false, {}, {}});
        }
    }
    if (parts.size() < 2) {
        return {{name, shape, {}, false, {}, {}}};
    }
    return parts;
}

double SizeOf(const AssemblyDocument& doc) {
    std::vector<AssemblyNode> parts;
    for (const auto& root : doc.roots) {
        ListParts(root, parts);
    }
    double largest = 0.0;
    for (const auto& part : parts) {
        if (const auto box = kernel::KernelAdapter::ComputeBoundingBox(part.shape)) {
            largest = std::max(largest, std::hypot(box.value.SizeX(), box.value.SizeY(), box.value.SizeZ()));
        }
    }
    return largest;
}

} // namespace

std::span<const FileFormat> FileFormats() {
    return kFormats;
}

const FileFormat* FormatOf(const std::filesystem::path& path) {
    std::string ending = process::PathToUtf8(path.extension());
    if (ending.size() < 2) {
        return nullptr;
    }
    ending.erase(0, 1);
    for (char& c : ending) {
        c = c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    }
    const auto it = std::find_if(kFormats.begin(), kFormats.end(), [&ending](const FileFormat& format) {
        return std::find(format.endings.begin(), format.endings.end(), ending) != format.endings.end();
    });
    return it == kFormats.end() ? nullptr : &*it;
}

kernel::Result<std::vector<MeshPart>> ReadMeshFile(const std::filesystem::path& path) {
    const FileFormat* format = FormatOf(path);
    if (format) {
        switch (format->kind) {
        case FileKind::Stl: return ReadStl(path);
        case FileKind::ThreeMf: return Read3mf(path);
        case FileKind::Obj: return ReadObj(path);
        case FileKind::Ply: return ReadPly(path);
        case FileKind::Gltf: return ReadGltf(path);
        case FileKind::Step:
        case FileKind::Iges:
        case FileKind::Brep: break;
        }
    }
    return kernel::Result<std::vector<MeshPart>>::Failure("Spark Designer cannot read this kind of mesh file");
}

kernel::Result<AssemblyDocument> ReadExactFile(const std::filesystem::path& path) try {
    using Res = kernel::Result<AssemblyDocument>;
    const FileFormat* format = FormatOf(path);
    if (!format || format->isMesh) {
        return Res::Failure("Spark Designer cannot open this kind of file");
    }
    AssemblyDocument doc;
    doc.name = process::PathToUtf8(path.stem());
    if (format->kind == FileKind::Brep) {
        const auto shape = IoPipeline::ImportBrep(path);
        if (!shape) {
            return Res::Failure(shape.error);
        }
        doc.roots = SplitGroup(doc.name, shape.value);
        return Res::Success(std::move(doc));
    }
    auto read = format->kind == FileKind::Step ? IoPipeline::ImportStep(path) : IoPipeline::ImportIges(path);
    if (!read) {
        return read;
    }
    std::vector<AssemblyNode> parts;
    for (const auto& root : read.value.roots) {
        ListParts(root, parts);
    }
    auto solids = MakeSolids(parts);
    if (!solids) {
        return Res::Failure(solids.error);
    }
    doc.roots = std::move(solids.value);
    doc.annotations = std::move(read.value.annotations);
    doc.views = std::move(read.value.views);
    doc.product = std::move(read.value.product);
    return doc.roots.empty() ? Res::Failure("The file has no parts") : Res::Success(std::move(doc));
} catch (const Standard_Failure& ex) {
    return kernel::Result<AssemblyDocument>::Failure(
        std::string("The file could not be read: ") + (ex.what() ? ex.what() : "geometry kernel error"));
}

kernel::Result<std::vector<std::string>> WriteModelFile(
    const AssemblyDocument& doc, const std::filesystem::path& path) {
    using Res = kernel::Result<std::vector<std::string>>;
    const FileFormat* format = FormatOf(path);
    if (!format) {
        return Res::Failure("The file name needs an ending that Spark Designer can write, such as .step or .3mf");
    }
    std::vector<std::string> leftOut;
    AssemblyDocument written;
    written.name = doc.name;
    written.annotations = doc.annotations;
    written.views = doc.views;
    written.product = doc.product;
    for (const auto& root : doc.roots) {
        std::vector<AssemblyNode> parts;
        ListParts(root, parts);
        for (auto& part : parts) {
            const bool fits = format->isMesh || format->kind == FileKind::Brep || !kernel::IsMesh(part.shape);
            if (fits) {
                written.roots.push_back(std::move(part));
            } else {
                leftOut.push_back(part.name);
            }
        }
    }
    if (written.roots.empty()) {
        return Res::Failure(leftOut.empty() ? "There is no body to export"
                                            : std::string(format->name) + " files cannot hold a mesh. Convert it to a solid first");
    }

    // Fine enough for small parts, and never coarser than what a printer can show.
    MeshOptions options;
    options.linearDeflection = std::clamp(SizeOf(written) * 5.0e-4, 0.002, 0.05);
    options.angularDeflection = 0.2;
    kernel::Result<bool> done;
    switch (format->kind) {
    case FileKind::Step: done = IoPipeline::ExportStep(written, path); break;
    case FileKind::Iges: done = IoPipeline::ExportIges(written, path); break;
    case FileKind::Brep: {
        std::vector<kernel::Shape> shapes;
        for (const auto& part : written.roots) {
            shapes.push_back(part.shape);
        }
        const auto all = shapes.size() == 1 ? kernel::Result<kernel::Shape>::Success(shapes.front())
                                            : kernel::MakeCompound(shapes);
        done = all ? IoPipeline::ExportBrep(all.value, path) : kernel::Result<bool>::Failure(all.error);
        break;
    }
    case FileKind::Stl: done = IoPipeline::ExportStl(written, path, true, options); break;
    case FileKind::ThreeMf: done = IoPipeline::Export3mf(written, path, options); break;
    case FileKind::Obj: done = IoPipeline::ExportObj(written, path, options); break;
    case FileKind::Ply: done = IoPipeline::ExportPly(written, path, options); break;
    case FileKind::Gltf: done = path.extension() == ".gltf" ? kernel::Result<bool>::Failure("Use the ending .glb for a new file")
                                                            : IoPipeline::ExportGltf(written, path, options); break;
    }
    return done ? Res::Success(std::move(leftOut)) : Res::Failure(done.error);
}

} // namespace spark3d::io
