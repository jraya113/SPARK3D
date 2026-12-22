#include "document_exports.hpp"

#include "part_number.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <vector>

namespace spark3d::ui::desktop {

kernel::Result<kernel::Shape> AllBodies(const document::ICommandSession& session) {
    std::vector<kernel::Shape> shapes;
    for (const auto& body : session.ListBodies()) {
        auto shape = session.GetBodyShape(body.id);
        if (!shape) {
            return shape;
        }
        shapes.push_back(std::move(shape.value));
    }
    return kernel::MakeCompound(shapes);
}

io::AssemblyDocument AssemblyOf(const document::ICommandSession& session, const std::string& name) {
    io::AssemblyDocument assembly;
    assembly.name = name;
    for (const auto& body : session.ListBodies()) {
        if (auto shape = session.GetBodyShape(body.id)) {
            assembly.roots.push_back({body.name.empty() ? body.id : body.name, std::move(shape.value), {}, false, {}, {}});
        }
    }
    return assembly;
}

presentation::PresentationDocument WorkInstructions(
    const document::ICommandSession& session, const std::string& title, const std::string& material) {
    presentation::PresentationDocument doc;
    doc.title = title;
    int index = 0;
    for (const auto& body : session.ListBodies()) {
        const std::string name = body.name.empty() ? body.id : body.name;
        doc.partCatalog.push_back({body.id, name, PartNumber(body.id), material, 1});
        presentation::BuildStep step;
        step.orderIndex = ++index;
        step.id = "step_" + std::to_string(index);
        step.title = "Install " + name;
        step.instructionText = "Position and fasten " + body.id;
        step.partStates.push_back({body.id, true, {}, {0, 0, 1}, 0.0});
        doc.steps.push_back(step);
    }
    return doc;
}

} // namespace spark3d::ui::desktop
