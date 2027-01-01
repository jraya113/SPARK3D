#pragma once

#include "spark3d/services/plugins/plugin_folder.hpp"

#include <QObject>
#include <QString>
#include <QStringList>

#include <optional>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

class AddonHost;
class BuilderWork;
class DesktopWorkspace;
class PluginRun;
class RibbonPage;

/// Keeps the plugins, which people see as add-ons, and puts the commands of those that are on into the Addons tab of
/// the ribbon. Those with a program of their own run in AddonHost.
class PluginController final : public QObject {
    Q_OBJECT

public:
    /// Adds the tab. Belongs to the workspace.
    explicit PluginController(DesktopWorkspace& workspace);

    /// That one run of a command may add
    static constexpr int kMostFeatures = 500;

    using Entry = services::plugins::PluginFolder::Entry;
    /// Those that come with SPARK3D first, then those that were added, also when they are off or damaged.
    [[nodiscard]] const std::vector<Entry>& All() const { return all_; }
    [[nodiscard]] const services::plugins::Plugin* Find(const std::string& id) const;
    /// A command of a plugin that is on
    [[nodiscard]] std::optional<services::plugins::Command> CommandOf(const std::string& plugin, const std::string& command) const;
    /// The same, unless the plugin has a program. AI programs reach only what works on nothing but the open part.
    [[nodiscard]] std::optional<services::plugins::Command> ScriptOf(const std::string& plugin, const std::string& command) const;
    /// Why a command without a program cannot work on the open document, or an empty text.
    [[nodiscard]] QString WhyNotHere(services::plugins::Place place = services::plugins::Place::Part) const;
    [[nodiscard]] bool IsOn(const std::string& id) const;
    void SetOn(const std::string& id, bool on);

    /// Adds a plugin, or replaces the one with the same ID. It is off afterwards, because nobody has looked at it yet.
    [[nodiscard]] kernel::Result<bool> Add(const services::plugins::Plugin& plugin);
    [[nodiscard]] kernel::Result<bool> Remove(const std::string& id);
    /// Writes a small add-on with a script into Folder(), for whoever wants to make one. It is on at once, because it
    /// comes from SPARK3D. Returns its ID.
    [[nodiscard]] kernel::Result<std::string> MakeNew(const std::string& name);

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
    /// A button for the command in the ribbon, which the command search and the keys find too.
    [[nodiscard]] QWidget* ButtonFor(const services::plugins::Plugin& plugin, const services::plugins::Command& command);
    void Ask(const services::plugins::Command& command);
    void TakeOver(const PluginRun& run, const QString& title);
    /// Saves the parts that a builder made for the open assembly, and places them.
    void PlaceParts(const BuilderWork& work, const QString& title);
    void ShowCommands();

    DesktopWorkspace& workspace_;
    std::vector<Entry> all_;
    RibbonPage* page_ = nullptr;
    AddonHost* host_ = nullptr;
    QStringList shown_; // The commands in the ribbon
};

} // namespace spark3d::ui::desktop
