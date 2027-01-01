#pragma once

#include "spark3d/services/plugins/plugin_folder.hpp"

#include <QDialog>

#include <vector>

class QLabel;
class QListWidget;
class QListWidgetItem;
class QPushButton;

namespace spark3d::ui::desktop {

class PluginController;

/// The plugins that come with SPARK3D, to try them out and to learn from.
[[nodiscard]] std::vector<services::plugins::Plugin> PluginSamples();

/// The add-ons that are part of SPARK3D. They are off until the person switches them on.
[[nodiscard]] std::vector<services::plugins::PluginFolder::Entry> BundledPlugins();

/// The Add-On Manager: adds plugins, switches them on and off, and removes them.
class PluginWindow final : public QDialog {
    Q_OBJECT

public:
    PluginWindow(PluginController& plugins, QWidget* parent);

private:
    void AddButtons();
    void Show();
    void ShowDetails();
    void AddFrom(const QString& place);
    void Add(const services::plugins::Plugin& plugin);
    void Remove();
    void AskForNew();
    /// Reads the files again, after somebody has changed them.
    void Reload();
    void Choose(const std::string& id);
    /// Before a plugin with a program works for the first time. True when the person trusts it.
    [[nodiscard]] bool AskForTrust(const services::plugins::Plugin& plugin);
    void Switch(QListWidgetItem& item);
    [[nodiscard]] std::string Chosen() const;

    PluginController& plugins_;
    QListWidget* list_ = nullptr;
    QLabel* details_ = nullptr;
    QLabel* message_ = nullptr;
    QPushButton* remove_ = nullptr;
};

} // namespace spark3d::ui::desktop
