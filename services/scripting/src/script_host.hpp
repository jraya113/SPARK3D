#pragma once

#include "spark3d/services/automation/model_api.hpp"
#include "spark3d/services/scripting/script_runner.hpp"

#include <QJSEngine>
#include <QObject>
#include <QVariantList>

namespace spark3d::services::scripting {

/// The only way out of a script: it calls commands of the model and prints text.
class ScriptHost final : public QObject {
    Q_OBJECT

public:
    ScriptHost(QJSEngine& engine, document::ICommandSession& session, ScriptRunner::Print print, int mostFeatures)
        : engine_(engine), session_(session), api_(session), print_(std::move(print)), mostFeatures_(mostFeatures) {}

    Q_INVOKABLE QString call(const QString& name, const QString& arguments) {
        if (name == QLatin1String("add_feature") && mostFeatures_ > 0 && ++features_ > mostFeatures_) {
            engine_.throwError(QStringLiteral("The script adds more than %1 features").arg(mostFeatures_));
            return {};
        }
        const auto result = api_.Call(name.toStdString(), arguments.toStdString());
        if (!result) {
            engine_.throwError(QString::fromStdString(result.error));
            return {};
        }
        return QString::fromStdString(result.value);
    }
    /// The place [x, y] that this point has in a sketch on the flat face.
    Q_INVOKABLE QVariantList inSketch(const QString& body, const QString& face, double x, double y, double z) {
        document::FeatureNode sketch;
        sketch.targetBodyId = body.toStdString();
        sketch.targetFaceId = face.toStdString();
        const auto plane = session_.PlaneForSketch(sketch);
        if (!plane) {
            engine_.throwError(QString::fromStdString(plane.error));
            return {};
        }
        const auto& [origin, n, u] = plane.value;
        const kernel::Vec3 v{n.y * u.z - n.z * u.y, n.z * u.x - n.x * u.z, n.x * u.y - n.y * u.x};
        const kernel::Vec3 from{x - origin.x, y - origin.y, z - origin.z};
        return {from.x * u.x + from.y * u.y + from.z * u.z, from.x * v.x + from.y * v.y + from.z * v.z};
    }
    Q_INVOKABLE void print(const QString& text) {
        if (print_) {
            print_(text);
        }
    }

private:
    QJSEngine& engine_;
    document::ICommandSession& session_;
    automation::ModelApi api_;
    ScriptRunner::Print print_;
    int mostFeatures_ = 0; // Without end when 0
    int features_ = 0;
};

} // namespace spark3d::services::scripting
