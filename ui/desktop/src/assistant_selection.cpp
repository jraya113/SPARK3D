#include "assistant_selection.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <utility>

namespace spark3d::ui::desktop {

namespace {

using viewport::SelectionInfo;
using viewport::SelectionKind;

QJsonObject Describe(const SelectionInfo& item) {
    const QString owner = QString::fromStdString(item.bodyId);
    const QString part = QString::fromStdString(item.subId);
    switch (item.kind) {
    case SelectionKind::Body:
        return {{"kind", "body"}, {"id", owner}};
    case SelectionKind::Face:
        return {{"kind", "face"}, {"id", part}, {"body", owner}};
    case SelectionKind::Edge:
        return {{"kind", "edge"}, {"id", part}, {"body", owner}};
    case SelectionKind::Vertex:
        return {{"kind", "corner"}, {"body", owner}, {"number", item.occtIndex}};
    case SelectionKind::Area:
        return {{"kind", "area of a sketch"}, {"sketch", owner}, {"number", item.occtIndex}};
    case SelectionKind::Sketch:
        return {{"kind", "sketch"}, {"id", owner}};
    case SelectionKind::Datum:
    case SelectionKind::None:
        break;
    }
    return {};
}

} // namespace

services::mcp::ExtraTool SelectionTool(std::function<std::vector<SelectionInfo>()> selected, AssistantConnection::Runner run) {
    return {"list_selection",
            "What the person has selected in the 3D view: bodies, faces, edges, corners and sketches, with the IDs that the other tools "
            "take. Use it when they say something like \"this face\" or \"the edges that I selected\"",
            R"({"type": "object", "properties": {}})", false,
            [selected = std::move(selected), run = std::move(run)](const std::string&) -> services::mcp::ToolAnswer {
                QJsonArray items;
                const bool ran = run([&]() {
                    for (const auto& each : selected()) {
                        if (const auto item = Describe(each); !item.isEmpty()) {
                            items.append(item);
                        }
                    }
                });
                if (!ran) {
                    return {false, AssistantConnection::tr("SPARK3D has stopped the connection").toStdString(), {}};
                }
                return {true, QJsonDocument(QJsonObject{{"selected", items}}).toJson(QJsonDocument::Compact).toStdString(), {}};
            }};
}

} // namespace spark3d::ui::desktop
