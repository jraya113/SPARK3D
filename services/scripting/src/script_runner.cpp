#include "spark3d/services/scripting/script_runner.hpp"

#include "script_host.hpp"

#include <QFile>
#include <QRegularExpression>

#include <condition_variable>
#include <thread>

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

/// Calls `end` after a while, unless it is destroyed before.
class Deadline {
public:
    Deadline(std::chrono::milliseconds longest, std::function<void()> end) {
        if (longest.count() > 0) {
            thread_ = std::thread([this, longest, end = std::move(end)]() {
                std::unique_lock lock(mutex_);
                if (!changed_.wait_for(lock, longest, [this]() { return isOver_; })) {
                    isMissed_ = true;
                    end();
                }
            });
        }
    }
    ~Deadline() { End(); }
    Deadline(const Deadline&) = delete;
    Deadline& operator=(const Deadline&) = delete;

    /// True when the time was up before.
    bool End() {
        if (thread_.joinable()) {
            {
                const std::lock_guard lock(mutex_);
                isOver_ = true;
            }
            changed_.notify_all();
            thread_.join();
        }
        return isMissed_;
    }

private:
    std::thread thread_;
    std::mutex mutex_;
    std::condition_variable changed_;
    bool isOver_ = false;
    bool isMissed_ = false;
};

} // namespace

ScriptResult ScriptRunner::Run(const QString& script, document::ICommandSession& session, const Print& print, const ScriptOptions& options) {
    InitScriptResources();
    QJSEngine engine;
    ScriptHost host(engine, session, print, options.mostFeatures);
    QJSEngine::setObjectOwnership(&host, QJSEngine::CppOwnership);

    QFile file(QStringLiteral(":/spark3d/scripting/model.js"));
    if (!file.open(QIODevice::ReadOnly)) {
        return {false, false, false, QStringLiteral("The functions for scripts are missing"), 0};
    }
    auto prelude = engine.evaluate(QString::fromUtf8(file.readAll()), QStringLiteral("model"));
    if (!prelude.isError()) {
        prelude = prelude.call({engine.newQObject(&host), engine.globalObject(), options.values});
    }
    if (prelude.isError()) {
        return {false, false, false, prelude.toString(), 0};
    }

    {
        const std::lock_guard lock(mutex_);
        stopped_ = false;
        running_ = &engine;
    }
    Deadline deadline(options.longest, [this]() { Stop(); });
    const QJSValue result = engine.evaluate(script, kScriptName);
    const bool tookTooLong = deadline.End();
    {
        const std::lock_guard lock(mutex_);
        running_ = nullptr;
    }
    if (stopped_) {
        return {false, true, tookTooLong, tookTooLong ? QStringLiteral("The script took too long and was stopped") : QStringLiteral("The script was stopped"), 0};
    }
    if (result.isError()) {
        const int line = LineOf(result);
        const QString text = result.property(QStringLiteral("name")).toString() == QLatin1String("Error")
                                 ? result.property(QStringLiteral("message")).toString()
                                 : result.toString();
        return {false, false, false, text, line};
    }
    return {true, false, false, {}, 0};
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
                          "setParameter setParameters evaluate configurations activate faces edges face inSketch Math")
        .split(QLatin1Char(' '));
}

} // namespace spark3d::services::scripting
