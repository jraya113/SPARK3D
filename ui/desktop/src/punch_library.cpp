#include "punch_library.hpp"

#include "settings.hpp"
#include "spark3d/document/document_file.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr auto kPunches = "sheetMetalPunches";

} // namespace

std::vector<KeptPunch> KeptPunches() {
    std::vector<KeptPunch> punches;
    const auto stored = QJsonDocument::fromJson(Settings().value(QLatin1String(kPunches)).toByteArray()).array();
    for (const auto& entry : stored) {
        const auto name = entry[QLatin1String("name")].toString();
        auto outline = document::ParseSketch(
            QJsonDocument(entry[QLatin1String("outline")].toObject()).toJson(QJsonDocument::Compact).toStdString());
        if (!name.isEmpty() && outline && document::IsClosedProfile(outline.value)) {
            punches.push_back({name, std::move(outline.value)});
        }
    }
    return punches;
}

void KeepPunches(const std::vector<KeptPunch>& punches) {
    QJsonArray all;
    for (const auto& punch : punches) {
        const auto outline = QJsonDocument::fromJson(QByteArray::fromStdString(document::SerializeSketch(punch.outline)));
        all.append(QJsonObject{{QStringLiteral("name"), punch.name}, {QStringLiteral("outline"), outline.object()}});
    }
    auto settings = Settings();
    settings.setValue(QLatin1String(kPunches), QJsonDocument(all).toJson(QJsonDocument::Compact));
}

document::SketchData OutlineOnly(document::SketchData sketch) {
    for (auto& constraint : sketch.constraints) {
        constraint.formula.clear();
    }
    for (auto& curve : sketch.curves) {
        curve.sourceEdgeId.clear();
    }
    sketch.images.clear();
    return sketch;
}

} // namespace spark3d::ui::desktop
