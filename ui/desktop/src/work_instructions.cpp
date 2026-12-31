#include "work_instructions.hpp"

#include "part_number.hpp"

namespace spark3d::ui::desktop {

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
