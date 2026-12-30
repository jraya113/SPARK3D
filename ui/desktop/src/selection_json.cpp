#include "selection_json.hpp"

#include <QJsonObject>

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

QJsonArray DescribeSelection(const std::vector<viewport::SelectionInfo>& selected) {
    QJsonArray items;
    for (const auto& each : selected) {
        if (const auto item = Describe(each); !item.isEmpty()) {
            items.append(item);
        }
    }
    return items;
}

} // namespace spark3d::ui::desktop
