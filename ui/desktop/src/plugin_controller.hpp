#pragma once

#include "spark3d/services/plugins/plugin_folder.hpp"

#include <QObject>
#include <QString>
#include <QStringList>

#include <optional>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

class DesktopWorkspace;
class PluginRun;
class RibbonPage;

/// Keeps the plugins, and puts the commands of those that are on into the Plugins tab of the ribbon.
class PluginController final : public QObject {
    Q_OBJECT

public:
    /// Adds the tab, which stays hidden while it is empty. Belongs to the workspace.
    explicit PluginController(DesktopWorkspace& workspace);

    /// That one run of a command may add
    static constexpr int kMostFeatures = 500;

    using Entry = services::plugins::PluginFolder::Entry;
    /// Those that were added, also when they are off or damaged.
    [[nodiscard]] const std::vector<Entry>& All() const { return all_; }
    [[nodiscard]] const services::plugins::Plugin* Find(const std::string& id) const;
    /// A command of a plugin that is on
    [[nodiscard]] std::optional<services::plugins::Command> CommandOf(const std::string& plugin, const std::string& command) const;
    /// Why plugins cannot work on the open document, or an empty text.
    [[nodiscard]] QString WhyNotHere() const;
    [[nodiscard]] bool IsOn(const std::string& id) const;
    void SetOn(const std::string& id, bool on);

    /// Adds a plugin, or replaces the one with the same ID. It is off afterwards, because nobody has looked at it yet.
    [[nodiscard]] kernel::Result<bool> Add(const services::plugins::Plugin& plugin);
    [[nodiscard]] kernel::Result<bool> Remove(const std::string& id);

    /// Where the copies of the plugins are.
    [[nodiscard]] static QString Folder();

    /// Reads the plugins again and shows the commands of those that are on.
    void Refresh();
    /// The window that adds plugins and switches them on.
    void ShowWindow();
    /// Asks the questions of a command, shows what comes out, and takes it over as one undo step.
    void Run(const std::string& plugin, const std::string& command);

signals:
    void Changed();

private:
    /// Waits until the script has run with these answers. Returns why it did not work, or nothing.
    [[nodiscard]] QString WaitFor(PluginRun& run, const QString& answers, const QString& title);
    void Ask(const services::plugins::Command& command);
    void TakeOver(const PluginRun& run, const QString& title);
    void ShowCommands();

    DesktopWorkspace& workspace_;
    std::vector<Entry> all_;
    RibbonPage* page_ = nullptr;
    QStringList shown_; // The commands in the ribbon
};

} // namespace spark3d::ui::desktop
