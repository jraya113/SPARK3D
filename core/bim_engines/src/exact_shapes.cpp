#include "exact_shapes.hpp"

#include "spark3d/bim/element_shape.hpp"
#include "spark3d/bim/scene_model.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"

#include <map>
#include <string>
#include <utility>

namespace spark3d::bim_engines {

namespace {

constexpr double kMillimeters = 1000.0; // In a meter. The kernel works in millimeters

using Openings = std::map<std::string, std::vector<bim::Aabb3>>;

Openings OpeningsOf(const bim::IfcDocument& building) {
    Openings out;
    for (const auto& part : building.Elements()) {
        if ((part.type == bim::IfcElementType::Door || part.type == bim::IfcElementType::Window) && !part.hostGlobalId.empty()) {
            out[part.hostGlobalId].push_back(part.bounds);
        }
    }
    return out;
}

io::AssemblyNode NodeOf(const bim::IfcElement& part, kernel::Shape shape) {
    const auto color = bim::BimViewerSession::DefaultColorFor(part.discipline, part.type, false);
    io::AssemblyNode node;
    node.name = part.name;
    node.shape = std::move(shape);
    node.color = {color.r, color.g, color.b, color.a};
    node.hasColor = true;
    node.material = part.materialName;
    return node;
}

} // namespace

kernel::Result<kernel::Shape> ExactShape(const bim::IfcElement& part, const std::vector<bim::Aabb3>& openings) {
    const auto& box = part.bounds;
    const bool isBox = bim::IsPlainBox(part);
    const bool isOpen = isBox && part.type == bim::IfcElementType::Wall && !openings.empty();
    if (isBox && !isOpen) {
        return kernel::KernelAdapter::MakeBox(box.SizeX() * kMillimeters, box.SizeY() * kMillimeters, box.SizeZ() * kMillimeters,
                                              {box.min.x * kMillimeters, box.min.y * kMillimeters, box.min.z * kMillimeters});
    }
    const auto mesh = isOpen ? bim::BoxWithOpenings(box, openings) : bim::ShapeOf(part);
    kernel::Triangles triangles;
    triangles.corners = mesh.triangles;
    triangles.points.reserve(mesh.points.size());
    for (const auto& p : mesh.points) {
        triangles.points.push_back({p.x * kMillimeters, p.y * kMillimeters, p.z * kMillimeters});
    }
    // All parts that SPARK3D makes have flat faces, so this gives the exact ones back.
    return kernel::SolidFromMesh(triangles);
}

bim::Result<bool> SaveStep(const bim::IfcDocument& building, const std::filesystem::path& file) {
    using Answer = bim::Result<bool>;
    const auto openings = OpeningsOf(building);
    std::map<std::string, std::vector<io::AssemblyNode>> byLevel;
    std::size_t faulty = 0;
    std::string first;
    for (const auto& part : building.Elements()) {
        if (part.type == bim::IfcElementType::Space) { // Rooms are not solid.
            continue;
        }
        const auto own = openings.find(part.globalId);
        auto shape = ExactShape(part, own == openings.end() ? std::vector<bim::Aabb3>{} : own->second);
        if (!shape) {
            first = faulty++ == 0 ? part.name + ": " + shape.error : first;
            continue;
        }
        byLevel[building.FindLevel(part.levelGlobalId) ? part.levelGlobalId : std::string()].push_back(NodeOf(part, std::move(shape.value)));
    }
    if (faulty > 0) {
        return Answer::Failure(std::to_string(faulty) + " parts cannot be made into solids, such as " + first);
    }
    io::AssemblyDocument out;
    out.name = building.ProjectName().empty() ? "Building" : building.ProjectName();
    for (auto& [id, parts] : byLevel) {
        io::AssemblyNode level;
        const auto known = building.FindLevel(id);
        level.name = known ? known->name : "Without a level";
        level.children = std::move(parts);
        out.roots.push_back(std::move(level));
    }
    if (out.roots.empty()) {
        return Answer::Failure("The building has no parts to save.");
    }
    const auto saved = io::IoPipeline::ExportStep(out, file);
    return saved ? Answer::Success(true) : Answer::Failure(saved.error);
}

} // namespace spark3d::bim_engines
