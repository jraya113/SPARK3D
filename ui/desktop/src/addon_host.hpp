#pragma once

#include "addon_edit.hpp"
#include "spark3d/services/plugins/addon_library.hpp"
#include "spark3d/services/plugins/plugin.hpp"

#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>

class QDockWidget;
class QJsonObject;
class QWidget;

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// Runs the add-ons that have a library of their own, and gives them the functions that addon-kit describes. Each one
/// starts with its first command, so that one with a fault never keeps SPARK3D from starting.
class AddonHost final : public QObject {
    Q_OBJECT

public:
    AddonHost(DesktopWorkspace& workspace, QObject* parent);
    ~AddonHost() override;

    /// Asks for the fields of a command and runs it. Its changes are one undo step.
    void Run(const services::plugins::Plugin& addon, const services::plugins::Command& command, const std::filesystem::path& library);
    /// Ends the add-on and closes its panels.
    void Stop(const std::string& id);
    [[nodiscard]] bool IsRunning(const std::string& id) const { return running_.contains(id); }

    /// Why an add-on that was built with this version of Qt cannot use the one of SPARK3D, or an empty text.
    [[nodiscard]] static QString WhyNotWithQt(const std::string& version);

private:
    using Answer = kernel::Result<std::string>;

    struct Running {
        AddonHost* host = nullptr;
        services::plugins::Plugin addon;
        Spark3dHost functions{};
        std::map<QString, QPointer<QDockWidget>> panels;
        std::shared_ptr<services::plugins::AddonLibrary> library; // The first one to go, while the rest is still there
    };

    [[nodiscard]] QString WhyNotHere(const services::plugins::Command& command) const;
    /// The add-on, which starts when it is not running yet. Null after saying why it cannot.
    Running* Started(const services::plugins::Plugin& addon, const std::filesystem::path& library);
    void ShowDone(const document::CommandResult& result, bool changed, const QString& title);
    void TellChanges();

    // What the add-on calls
    [[nodiscard]] Answer Call(const Running& from, const std::string& function, const std::string& arguments);
    [[nodiscard]] bool ShowPanel(Running& from, const QString& id, const QString& title, QWidget* widget);
    [[nodiscard]] Answer CallModel(const Running& from, const std::string& command, const std::string& arguments);
    /// Runs `work` inside the open edit, or as an undo step of its own.
    [[nodiscard]] Answer Change(const std::string& title, const std::function<Answer()>& work);
    [[nodiscard]] Answer BeginEdit(const QJsonObject& arguments);
    [[nodiscard]] Answer EndEdit(const QJsonObject& arguments);
    [[nodiscard]] Answer CancelEdit(const QJsonObject& arguments);
    [[nodiscard]] Answer DocumentInfo(const QJsonObject& arguments);
    [[nodiscard]] Answer Selection(const QJsonObject& arguments);
    [[nodiscard]] Answer Export(const QJsonObject& arguments);
    [[nodiscard]] Answer Import(const QJsonObject& arguments);
    [[nodiscard]] Answer ShowStatus(const QJsonObject& arguments);
    [[nodiscard]] Answer ShowMessage(const QJsonObject& arguments);
    [[nodiscard]] Answer AskFields(const QJsonObject& arguments);
    [[nodiscard]] Answer ChooseFile(const QJsonObject& arguments);
    /// The answers as JSON, or nothing when the person cancels.
    [[nodiscard]] std::optional<QString> Ask(const services::plugins::Command& questions);
    /// Why the model cannot be read or changed now, or an empty text.
    [[nodiscard]] QString WhyNoModel() const;
    [[nodiscard]] QString WhyBusy() const;

    DesktopWorkspace& workspace_;
    AddonEdit edit_;
    std::map<std::string, std::unique_ptr<Running>> running_;
    bool runs_ = false;   // A command is under way.
    bool ending_ = false; // The window is being closed, so it must not be used any more.
    bool documentChanged_ = false;
    bool selectionChanged_ = false;
    QTimer telling_;
};

} // namespace spark3d::ui::desktop
