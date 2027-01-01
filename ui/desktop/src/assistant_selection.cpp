#include "assistant_selection.hpp"

#include "selection_json.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <utility>

namespace spark3d::ui::desktop {

services::mcp::ExtraTool SelectionTool(std::function<std::vector<viewport::SelectionInfo>()> selected, AssistantConnection::Runner run) {
    return {"list_selection",
            "What the person has selected in the 3D view: bodies, faces, edges, corners and sketches, with the IDs that the other tools "
            "take. Use it when they say something like \"this face\" or \"the edges that I selected\"",
            R"({"type": "object", "properties": {}})", false,
            [selected = std::move(selected), run = std::move(run)](const std::string&) -> services::mcp::ToolAnswer {
                QJsonArray items;
                const bool ran = run([&]() { items = DescribeSelection(selected()); });
                if (!ran) {
                    return {false, AssistantConnection::tr("Spark Designer has stopped the connection").toStdString(), {}};
                }
                return {true, QJsonDocument(QJsonObject{{"selected", items}}).toJson(QJsonDocument::Compact).toStdString(), {}};
            }};
}

} // namespace spark3d::ui::desktop
