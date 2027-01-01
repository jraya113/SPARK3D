#include "assistant_tools.hpp"

#include "assistant_files.hpp"
#ifdef SPARK3D_HAS_MOTION
#include "assistant_motion.hpp"
#endif
#include "assistant_selection.hpp"
#ifdef SPARK3D_HAS_SIMULATION
#include "assistant_studies.hpp"
#endif
#ifdef SPARK3D_HAS_PLUGINS
#include "assistant_plugins.hpp"
#include "plugin_controller.hpp"
#endif
#ifdef SPARK3D_HAS_PDM
#include "assistant_vault.hpp"
#endif
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <utility>

namespace spark3d::ui::desktop {

AssistantConnection* AssistantTools::Connect(DesktopWorkspace& workspace) {
    auto* connection = new AssistantConnection(workspace.session_, [&workspace]() { return workspace.BusyReason(); }, &workspace);
    connection->SetMoreTools([&workspace](const AssistantConnection::Host& host) {
        auto tools = DesktopWorkspace::AssistantFiles::Tools(workspace, host);
        for (auto& tool : PartTools(workspace, host)) {
            tools.push_back(std::move(tool));
        }
#ifdef SPARK3D_HAS_MOTION
        for (auto& tool : MotionTools(workspace.session_, [&workspace](const std::string& body) { return workspace.MaterialOfBody(body).density; }, host)) {
            tools.push_back(std::move(tool));
        }
#endif
#ifdef SPARK3D_HAS_SIMULATION
        if (workspace.simulation_) {
            for (auto& tool : StudyTools(*workspace.simulation_, workspace.session_, host)) {
                tools.push_back(std::move(tool));
            }
        }
#endif
        tools.push_back(SelectionTool([&workspace]() { return workspace.selectedItems_; }, host.run));
#ifdef SPARK3D_HAS_PDM
        for (auto& tool : VaultTools([&workspace]() { return workspace.pdmPage_; }, host.run)) {
            tools.push_back(std::move(tool));
        }
#endif
#ifdef SPARK3D_HAS_PLUGINS
        for (auto& tool : PluginTools(*workspace.findChild<PluginController*>(QStringLiteral("pluginController")), workspace.session_, host)) {
            tools.push_back(std::move(tool));
        }
#endif
        return tools;
    });
    QObject::connect(connection, &AssistantConnection::DocumentChanged, &workspace, [&workspace]() {
        workspace.ClearError();
        emit workspace.DocumentMutated();
    });
    QObject::connect(connection, &AssistantConnection::StepsJoined, &workspace, [&workspace](std::uint64_t before, std::uint64_t after) {
        if (workspace.savedContentId_ == before) { // Saved as the last thing of the job
            workspace.savedContentId_ = after;
        }
    });
    return connection;
}

} // namespace spark3d::ui::desktop
