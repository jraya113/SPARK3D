#include "assistant_answers.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>

#include <chrono>
#include <thread>

namespace spark3d::ui::desktop::answers {

namespace {

constexpr auto kPause = std::chrono::milliseconds(50);
constexpr auto kLongestWait = std::chrono::seconds(150); // AI programs give up after about three minutes.

} // namespace

QString Tr(const char* text) {
    return DesktopWorkspace::tr(text);
}

QJsonObject Parse(const std::string& arguments) {
    return QJsonDocument::fromJson(QByteArray::fromStdString(arguments)).object();
}

ToolAnswer Failed(const QString& reason) {
    return {false, reason.toStdString(), {}};
}

ToolAnswer Done(const QJsonObject& answer) {
    return {true, QJsonDocument(answer).toJson(QJsonDocument::Compact).toStdString(), {}};
}

ToolAnswer Repeat(const Host& host, const Step& step, const std::function<void()>& giveUp) {
    const auto end = std::chrono::steady_clock::now() + kLongestWait;
    for (;;) {
        if (host.isStopped()) {
            if (giveUp) {
                static_cast<void>(host.run(giveUp));
            }
            return Failed(AssistantConnection::PausedReason());
        }
        std::optional<ToolAnswer> answer;
        if (!host.run([&]() { answer = step(); })) {
            return Failed(Tr("Spark Designer has stopped the connection"));
        }
        if (answer) {
            return *answer;
        }
        if (std::chrono::steady_clock::now() > end) {
            if (giveUp) {
                static_cast<void>(host.run(giveUp));
            }
            return Failed(Tr("The views of this model take too long to draw. Leave out hidden lines, or draw fewer parts"));
        }
        std::this_thread::sleep_for(kPause);
    }
}

QJsonObject About(const QString& file) {
    return {{"file", QDir::toNativeSeparators(file)}, {"bytes", QFileInfo(file).size()}};
}

QJsonArray ToJson(const QStringList& texts) {
    return QJsonArray::fromStringList(texts);
}

} // namespace spark3d::ui::desktop::answers
