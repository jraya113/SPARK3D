#include "spark3d/bim_engines/part_shapes.hpp"

#include "spark3d/document/document_file.hpp"
#include "spark3d/io/io_pipeline.hpp"

#include <algorithm>
#include <cctype>

namespace spark3d::bim_engines {

namespace {

// Each copy goes into the document with all its triangles.
constexpr std::size_t kMostTriangles = 50000;

void CollectShapes(const std::vector<io::AssemblyNode>& nodes, std::vector<kernel::Shape>& all) {
    for (const auto& node : nodes) {
        if (node.children.empty()) {
            all.push_back(node.shape);
        } else {
            CollectShapes(node.children, all);
        }
    }
}

bim::Result<std::vector<kernel::Shape>> ReadShapes(const std::filesystem::path& file) {
    using Shapes = bim::Result<std::vector<kernel::Shape>>;
    std::string ending = file.extension().string();
    std::transform(ending.begin(), ending.end(), ending.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (ending == ".step" || ending == ".stp") {
        const auto read = io::IoPipeline::ImportStep(file);
        std::vector<kernel::Shape> all;
        if (read) {
            CollectShapes(read.value.roots, all);
        }
        return read ? Shapes::Success(std::move(all)) : Shapes::Failure(read.error);
    }
    const auto part = document::ReadPartShape(file);
    return part ? Shapes::Success({part.value}) : Shapes::Failure(part.error);
}

} // namespace

bim::Result<bim::ElementMesh> PartShapeFrom(const std::filesystem::path& file) {
    using Shape = bim::Result<bim::ElementMesh>;
    const auto shapes = ReadShapes(file);
    if (!shapes) {
        return Shape::Failure(shapes.error);
    }
    bim::ElementMesh out;
    for (const auto& shape : shapes.value) {
        const auto mesh = io::IoPipeline::TessellateShape(shape, 1.0, 0.5); // A building needs no finer curves than 1 mm.
        if (!mesh) {
            return Shape::Failure(mesh.error);
        }
        const auto first = static_cast<std::uint32_t>(out.points.size());
        for (const auto& p : mesh.value.positions) {
            out.points.push_back({p[0] / 1000.0, p[1] / 1000.0, p[2] / 1000.0});
        }
        for (const auto& t : mesh.value.triangles) {
            out.triangles.push_back({first + t[0], first + t[1], first + t[2]});
        }
    }
    if (out.triangles.empty()) {
        return Shape::Failure("The file has no bodies.");
    }
    if (out.triangles.size() > kMostTriangles) {
        return Shape::Failure("The part has too many small faces for a building. Leave out screws, threads and small roundings, and save it again.");
    }
    return Shape::Success(std::move(out));
}

} // namespace spark3d::bim_engines
