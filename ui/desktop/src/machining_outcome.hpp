#pragma once

#include "machining_controller.hpp"
#include "spark3d/document/command_session.hpp"

#include <optional>
#include <string>

namespace spark3d::ui::desktop {

struct MachiningController::Outcome {
    std::uint64_t contents = 0; // Of the document
    std::string plan;
    MachiningRow row;
    std::optional<machining::MillResult> mill;
    std::optional<machining::FlatResult> flat;
    machining::MillSetup millSetup;
    machining::FlatSetup flatSetup;

    [[nodiscard]] bool IsBlocked() const { return mill ? !mill->problem.empty() || mill->review.IsBlocked() : flat->IsBlocked(); }
    [[nodiscard]] const std::string& Problem() const { return mill ? mill->problem : flat->problem; }
    [[nodiscard]] const std::vector<std::string>& Notes() const { return mill ? mill->notes : flat->notes; }
    [[nodiscard]] const machining::Machine& Machine() const { return mill ? millSetup.machine : flatSetup.machine; }
};

/// The outline to cut a body out of a sheet. A bent sheet metal part is unfolded for it.
[[nodiscard]] kernel::Result<kernel::FlatOutline> CuttingOutline(const document::ICommandSession& session, const std::string& bodyId);
/// How thick a flat body is, or nothing for another one.
[[nodiscard]] std::optional<double> ThicknessOf(const document::ICommandSession& session, const std::string& bodyId);

} // namespace spark3d::ui::desktop
