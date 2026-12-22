#include "spark3d/services/scripting/script_runner.hpp"

#include "script_host.hpp"

#include <QFile>
#include <QRegularExpression>

static void InitScriptResources() {
    Q_INIT_RESOURCE(spark3d_scripting);
}

namespace spark3d::services::scripting {

namespace {

const QString kScriptName = QStringLiteral("script");

/// The innermost line of the script itself, because errors arise in the commands that it calls.
int LineOf(const QJSValue& error) {
    static const QRegularExpression kLine(QStringLiteral("@(?:file:)?%1:(\\d+)|\\b%1:(\\d+)").arg(kScriptName));
    const auto match = kLine.match(error.property(QStringLiteral("stack")).toString());
    if (match.hasMatch()) {
        return match.captured(match.hasCaptured(1) ? 1 : 2).toInt();
    }
    return error.property(QStringLiteral("fileName")).toString().endsWith(kScriptName)
               ? error.property(QStringLiteral("lineNumber")).toInt()
               : 0;
}

} // namespace

ScriptResult ScriptRunner::Run(const QString& script, document::ICommandSession& session, const Print& print) {
    InitScriptResources();
    QJSEngine engine;
    ScriptHost host(engine, session, print);
    QJSEngine::setObjectOwnership(&host, QJSEngine::CppOwnership);

    QFile file(QStringLiteral(":/spark3d/scripting/model.js"));
    if (!file.open(QIODevice::ReadOnly)) {
        return {false, false, QStringLiteral("The functions for scripts are missing"), 0};
    }
    auto prelude = engine.evaluate(QString::fromUtf8(file.readAll()), QStringLiteral("model"));
    if (!prelude.isError()) {
        prelude = prelude.call({engine.newQObject(&host), engine.globalObject()});
    }
    if (prelude.isError()) {
        return {false, false, prelude.toString(), 0};
    }

    {
        const std::lock_guard lock(mutex_);
        stopped_ = false;
        running_ = &engine;
    }
    const QJSValue result = engine.evaluate(script, kScriptName);
    {
        const std::lock_guard lock(mutex_);
        running_ = nullptr;
    }
    if (stopped_) {
        return {false, true, QStringLiteral("The script was stopped"), 0};
    }
    if (result.isError()) {
        const int line = LineOf(result);
        const QString text = result.property(QStringLiteral("name")).toString() == QLatin1String("Error")
                                 ? result.property(QStringLiteral("message")).toString()
                                 : result.toString();
        return {false, false, text, line};
    }
    return {true, false, {}, 0};
}

void ScriptRunner::Stop() {
    const std::lock_guard lock(mutex_);
    if (running_) {
        stopped_ = true;
        running_->setInterrupted(true);
    }
}

QStringList ScriptRunner::Keywords() {
    return QStringLiteral("const let var function return if else for while do of in new class switch case default break continue "
                          "throw try catch finally true false null undefined typeof")
        .split(QLatin1Char(' '));
}

QStringList ScriptRunner::ModelFunctions() {
    return QStringLiteral("model print console add box cylinder sphere sketch extrude revolve sweep loft hole fillet chamfer shell "
                          "mirror pattern patternAround workPlane combine bodies body features feature parameter parameters "
                          "setParameter setParameters evaluate configurations activate faces edges face Math")
        .split(QLatin1Char(' '));
}

} // namespace spark3d::services::scripting
