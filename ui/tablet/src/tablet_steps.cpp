// The steps of a part and their sizes.
#include "spark3d/ui/tablet/tablet_bridge.hpp"

#include "feature_labels.hpp"
#include "spark3d/document/feature_params.hpp"
#include "tablet_bridge_parts.hpp"

#include <QTimer>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <numbers>
#include <optional>
#include <string>

namespace spark3d::ui::tablet {

using document::FeatureType;
using viewport::SelectionKind;

namespace {

bool IsAngle(const std::string& parameter) {
    return parameter.starts_with("angle") || parameter.ends_with("Deg");
}

bool IsCount(const std::string& parameter) {
    namespace param = document::param;
    for (const char* name : {param::kKFactor, param::kFactor, param::kTurns, param::kTeeth, param::kTeeth2, param::kShift,
                             param::kShift2, param::kPasses, param::kMotorTubes, param::kFirstCount, param::kSecondCount}) {
        if (parameter == name) {
            return true;
        }
    }
    return parameter.starts_with("count") || parameter.ends_with("Weight") || Switches().contains(parameter);
}

} // namespace

QVariantList TabletBridge::Items() const {
    QVariantList out;
    const auto bodies = session_.ListBodies();
    std::map<std::string, int> copies;
    for (const auto& body : bodies) {
        ++copies[body.name];
    }
    std::map<std::string, int> seen;
    for (const auto& body : bodies) {
        const QString id = QString::fromStdString(body.id);
        QString name = body.name.empty() ? id : QString::fromStdString(body.name);
        if (!body.name.empty() && copies[body.name] > 1) {
            name = tr("%1 (%2)").arg(name).arg(++seen[body.name]);
        }
        const bool selected = Kind() == SelectionKind::Body &&
                              std::any_of(items_.begin(), items_.end(), [&](const auto& item) { return item.bodyId == body.id; });
        out << QVariantMap{{QStringLiteral("id"), id},
                           {QStringLiteral("name"), name},
                           {QStringLiteral("selected"), selected},
                           {QStringLiteral("icon"), QStringLiteral("part")},
                           {QStringLiteral("isBody"), true},
                           {QStringLiteral("shown"), !hidden_.contains(body.id)}};
    }
    for (const auto& feature : session_.ListFeatures()) {
        if (feature.type == FeatureType::Sketch) {
            out << QVariantMap{{QStringLiteral("id"), QString::fromStdString(feature.id)},
                               {QStringLiteral("name"), QString::fromStdString(feature.name)},
                               {QStringLiteral("selected"), feature.id == sketchId_},
                               {QStringLiteral("icon"), QStringLiteral("sketch")},
                               {QStringLiteral("isBody"), false},
                               {QStringLiteral("shown"), true}};
        }
    }
    return out;
}

QVariantList TabletBridge::History() const {
    namespace param = document::param;
    const auto unit = document::UnitOf(session_);
    QVariantList out;
    const auto features = session_.ListFeatures();
    for (std::size_t i = 0; i < features.size(); ++i) {
        const auto& feature = features[i];
        QVariantList parameters;
        for (const auto& [name, stored] : feature.parameters) {
            if (IsChoice(name)) {
                continue;
            }
            // Thickness is stored with a sign that says to which side the walls grow.
            const double value = name == param::kAngleRadians ? stored * 180.0 / std::numbers::pi
                                 : name == param::kThickness  ? std::abs(stored)
                                                              : stored;
            const bool isAngle = IsAngle(name);
            const bool isCount = IsCount(name);
            parameters << QVariantMap{{QStringLiteral("name"), QString::fromStdString(name)},
                                      {QStringLiteral("label"), LabelOf(name)},
                                      {QStringLiteral("isSwitch"), Switches().contains(name)},
                                      {QStringLiteral("unit"), isAngle ? tr("deg") : isCount ? QString() : QString::fromLatin1(document::SymbolOf(unit))},
                                      {QStringLiteral("value"), isAngle || isCount ? value : value / document::MillimetersIn(unit)}};
        }
        // Direct modeling steps are only named after their ID.
        const bool named = !feature.name.empty() && feature.name != feature.id;
        out << QVariantMap{{QStringLiteral("id"), QString::fromStdString(feature.id)},
                           {QStringLiteral("name"), named ? QString::fromStdString(feature.name) : NameOf(feature.type)},
                           {QStringLiteral("icon"), IconFor(feature)},
                           {QStringLiteral("isSketch"), feature.type == FeatureType::Sketch},
                           {QStringLiteral("suppressed"), feature.suppressed},
                           {QStringLiteral("rolledBack"), feature.rolledBack},
                           {QStringLiteral("error"), QString::fromStdString(feature.error)},
                           {QStringLiteral("isFirst"), i == 0},
                           {QStringLiteral("isLast"), i + 1 == features.size()},
                           {QStringLiteral("parameters"), parameters}};
    }
    return out;
}

// --- Steps of the history ---

void TabletBridge::editStep(const QString& featureId) {
    CommitEdit();
    ClearSelection();
    WithHost([id = featureId.toStdString()](shell::WorkspaceHost& host) { host.EditStep(id); });
}

void TabletBridge::deleteStep(const QString& featureId) {
    CommitEdit();
    WithHost([id = featureId.toStdString()](shell::WorkspaceHost& host) { host.DeleteStep(id); });
}

void TabletBridge::suppressStep(const QString& featureId) {
    CommitEdit();
    WithHost([id = featureId.toStdString()](shell::WorkspaceHost& host) { host.SuppressStep(id); });
}

void TabletBridge::moveStep(const QString& featureId, bool later) {
    CommitEdit();
    const std::string id = featureId.toStdString();
    const auto features = session_.ListFeatures();
    const auto count = static_cast<std::ptrdiff_t>(features.size());
    const auto at = std::find_if(features.begin(), features.end(), [&](const auto& f) { return f.id == id; }) - features.begin();
    if (at == count || (later ? at + 1 == count : at == 0)) {
        return;
    }
    const auto before = later ? at + 2 : at - 1;
    const std::string beforeId = before < count ? features[static_cast<std::size_t>(before)].id : std::string();
    WithHost([id, beforeId](shell::WorkspaceHost& host) { host.MoveStep(id, beforeId); });
}

void TabletBridge::rollBackTo(const QString& featureId) {
    CommitEdit();
    const auto features = session_.ListFeatures();
    std::string beforeId;
    for (std::size_t i = 0; i + 1 < features.size(); ++i) {
        if (features[i].id == featureId.toStdString()) {
            beforeId = features[i + 1].id;
        }
    }
    WithHost([beforeId](shell::WorkspaceHost& host) { host.MoveStep({}, beforeId); });
}

std::optional<document::FeatureNode> TabletBridge::PrimitiveOf(const QString& kind) const {
    constexpr double kSizeMm = 40.0;
    constexpr double kGapMm = 20.0;
    namespace param = document::param;

    // Start right of everything that exists, so the new body does not overlap another one.
    double left = 0.0;
    const auto bodies = session_.ListBodies();
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        const double right = bodies[i].bounds.max.x + kGapMm;
        left = i == 0 ? right : std::max(left, right);
    }

    document::FeatureNode feature;
    if (kind == QLatin1String("box")) {
        feature.type = FeatureType::Box;
        feature.name = "Box";
        feature.origin = {left, 0.0, 0.0};
        feature.parameters = {{param::kDx, kSizeMm}, {param::kDy, kSizeMm}, {param::kDz, kSizeMm}};
    } else if (kind == QLatin1String("cylinder")) {
        feature.type = FeatureType::Cylinder;
        feature.name = "Cylinder";
        feature.origin = {left + kSizeMm / 2.0, kSizeMm / 2.0, 0.0};
        feature.parameters = {{param::kRadius, kSizeMm / 2.0}, {param::kHeight, kSizeMm}};
    } else if (kind == QLatin1String("sphere")) {
        feature.type = FeatureType::Sphere;
        feature.name = "Sphere";
        feature.origin = {left + kSizeMm / 2.0, kSizeMm / 2.0, kSizeMm / 2.0};
        feature.parameters = {{param::kRadius, kSizeMm / 2.0}};
    } else {
        return std::nullopt;
    }
    return feature;
}

void TabletBridge::AddPrimitive(const QString& kind) {
    const auto feature = PrimitiveOf(kind);
    if (!feature) {
        ShowToast(tr("Unknown shape: %1").arg(kind));
        return;
    }
    if (host_) {
        WithHost([this, kind](shell::WorkspaceHost& host) {
            const auto before = session_.ListBodies().size();
            host.AddStep([this, kind]() { return *PrimitiveOf(kind); });
            if (session_.ListBodies().size() > before) {
                QTimer::singleShot(0, this, &TabletBridge::fitAll); // When the panel is gone
            }
        });
        return;
    }
    const auto result = session_.AddFeature(*feature);
    Changed(result, tr("%1 added").arg(QString::fromStdString(feature->name)));
    if (result.ok) {
        fitAll();
    }
}

void TabletBridge::typeFeatureParameter(const QString& featureId, const QString& name, double value) {
    const std::string parameter = name.toStdString();
    const bool isLength = !IsAngle(parameter) && !IsCount(parameter);
    setFeatureParameter(featureId, name, isLength ? value * document::MillimetersIn(document::UnitOf(session_)) : value);
}

void TabletBridge::setFeatureParameter(const QString& featureId, const QString& name, double value) {
    CommitEdit();
    const std::string feature = featureId.toStdString();
    const std::string parameter = name.toStdString();
    if (parameter == document::param::kAngleRadians) {
        value *= std::numbers::pi / 180.0;
    } else if (parameter == document::param::kThickness) {
        value = std::copysign(value, session_.GetParameter(feature, parameter).value_or(1.0));
    }
    Changed(session_.SetParameter(feature, parameter, value), tr("Changed: %1.").arg(LabelOf(parameter)));
}

} // namespace spark3d::ui::tablet
