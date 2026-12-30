#pragma once

#include "addon_edit.hpp"
#include "addon_process.hpp"
#include "spark3d/services/plugins/plugin.hpp"

#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>

#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>

class QDockWidget;
class QProgressDialog;

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// Runs the add-ons that have a program of their own, and gives them the functions that addon-kit describes. Each one
/// starts with its first command, and nothing that goes wrong in it reaches SPARK3D.
class AddonHost final : public QObject {
    Q_OBJECT

public:
    AddonHost(DesktopWorkspace& workspace, QObject* parent);
    ~AddonHost() override;

    /// Asks for the fields of a command and runs it. Its changes are one undo step.
    void Run(const services::plugins::Plugin& addon, const services::plugins::Command& command, const std::filesystem::path& program);
    /// Ends the add-on and closes its panels. Its files are free afterwards.
    void Stop(const std::string& id);
    [[nodiscard]] bool IsRunning(const std::string& id) const { return running_.contains(id); }

    /// Why the add-on cannot run on this computer, or an empty text.
    [[nodiscard]] static QString WhyNotOnThisComputer(const services::plugins::Plugin& addon);

private:
    using Answer = AddonProcess::Answer;

    /// A function that an add-on calls
    struct Call {
        QJsonValue id;
        QString function;
        QJsonObject arguments;
    };
    struct Running {
        Running(services::plugins::Plugin what, document::ICommandSession& session)
            : addon(std::move(what)),
              edit(session) {}

        services::plugins::Plugin addon;
        AddonEdit edit;
        AddonProcess* process = nullptr; // Belongs to the host
        std::map<QString, QPointer<QDockWidget>> panels;
        std::deque<Call> calls; // In the order in which they came
        bool isAnswering = false;
        bool isGone = false;
    };
    using Shared = std::shared_ptr<Running>; // One can end while it is answered.

    [[nodiscard]] QString WhyNotHere(const services::plugins::Command& command) const;
    /// The add-on, which starts when it is not running yet. Null after saying why it cannot.
    [[nodiscard]] Shared Started(const services::plugins::Plugin& addon, const std::filesystem::path& program);
    /// Lets the add-on do something that the person has asked for. All of it is one undo step, or nothing when it fails.
    void Perform(const Shared& running, const QString& method, const QJsonObject& what, const QString& title);
    /// Asks the add-on and waits, while the window still draws itself and the person can stop it. Returns why it did not
    /// work, or an empty text.
    [[nodiscard]] QString WaitFor(const Shared& running, const QString& method, const QJsonObject& what, const QString& title);
    /// Takes away what the last command has said, such as why it failed.
    void ClearMessages();
    void Ended(const Shared& running, const QString& problem);
    /// Forgets the add-on and closes its panels.
    void Forget(const Shared& running);
    void ShowDone(const document::CommandResult& result, bool changed, const QString& title);
    void TellChanges();
    /// Answers the calls that can be answered now.
    void AnswerCalls();

    // What the add-on calls
    [[nodiscard]] Answer Do(Running& from, const Call& call);
    [[nodiscard]] Answer CallModel(Running& from, const std::string& command, const QJsonObject& arguments);
    /// Runs `work` inside the open edit, or as an undo step of its own.
    [[nodiscard]] Answer Change(Running& from, const std::string& title, const std::function<Answer()>& work);
    [[nodiscard]] Answer BeginEdit(Running& from, const QJsonObject& arguments);
    [[nodiscard]] Answer EndEdit(Running& from, const QJsonObject& arguments);
    [[nodiscard]] Answer CancelEdit(Running& from, const QJsonObject& arguments);
    [[nodiscard]] Answer DocumentInfo(Running& from, const QJsonObject& arguments);
    [[nodiscard]] Answer Selection(Running& from, const QJsonObject& arguments);
    [[nodiscard]] Answer Export(Running& from, const QJsonObject& arguments);
    [[nodiscard]] Answer Import(Running& from, const QJsonObject& arguments);
    [[nodiscard]] Answer ShowStatus(Running& from, const QJsonObject& arguments);
    [[nodiscard]] Answer ShowMessage(Running& from, const QJsonObject& arguments);
    [[nodiscard]] Answer AskFields(Running& from, const QJsonObject& arguments);
    [[nodiscard]] Answer ChooseFile(Running& from, const QJsonObject& arguments);
    [[nodiscard]] Answer ShowPanel(Running& from, const QJsonObject& arguments);
    [[nodiscard]] Answer ClosePanel(Running& from, const QJsonObject& arguments);
    [[nodiscard]] QDockWidget* NewPanel(Running& from, const QString& id);
    /// The answers as JSON, or nothing when the person cancels.
    [[nodiscard]] std::optional<QString> Ask(const services::plugins::Command& questions);
    /// Why the model cannot be read or changed now, or an empty text.
    [[nodiscard]] QString WhyNoModel() const;
    [[nodiscard]] QString WhyBusy() const;

    DesktopWorkspace& workspace_;
    std::map<std::string, Shared> running_;
    Shared performing_;                           // The one that SPARK3D waits for
    std::function<void(const QString&)> tellEnd_; // What waits for it, and takes the problem or an empty text
    QPointer<QProgressDialog> waiting_;
    bool documentChanged_ = false;
    bool selectionChanged_ = false;
    QTimer telling_;
    QTimer answering_;
};

} // namespace spark3d::ui::desktop
