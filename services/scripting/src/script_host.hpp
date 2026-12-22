#pragma once

#include "spark3d/services/automation/model_api.hpp"
#include "spark3d/services/scripting/script_runner.hpp"

#include <QJSEngine>
#include <QObject>

namespace spark3d::services::scripting {

/// The only way out of a script: it calls commands of the model and prints text.
class ScriptHost final : public QObject {
    Q_OBJECT

public:
    ScriptHost(QJSEngine& engine, document::ICommandSession& session, ScriptRunner::Print print)
        : engine_(engine), api_(session), print_(std::move(print)) {}

    Q_INVOKABLE QString call(const QString& name, const QString& arguments) {
        const auto result = api_.Call(name.toStdString(), arguments.toStdString());
        if (!result) {
            engine_.throwError(QString::fromStdString(result.error));
            return {};
        }
        return QString::fromStdString(result.value);
    }
    Q_INVOKABLE void print(const QString& text) {
        if (print_) {
            print_(text);
        }
    }

private:
    QJSEngine& engine_;
    automation::ModelApi api_;
    ScriptRunner::Print print_;
};

} // namespace spark3d::services::scripting
