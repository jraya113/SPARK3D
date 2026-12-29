#pragma once

#include "parameter_dialog.hpp"
#include "spark3d/services/plugins/plugin.hpp"

#include <QJsonValue>
#include <QString>

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

/// Texts of a plugin are shown as they are. Qt would read tags in them, and a tag can name a picture on another computer.
[[nodiscard]] QString PlainText(const std::string& text);

/// Fills a command panel with the questions of a plugin's command.
class PluginPanel {
public:
    PluginPanel(ParameterDialog& panel, const services::plugins::Command& command);

    /// What the person has entered, as a JSON object with the names of the fields.
    [[nodiscard]] QString Answers() const;
    /// Gives the selected items to the first field that takes them, and activates the next one that is empty.
    void Use(const std::vector<viewport::SelectionInfo>& selected);

private:
    void Add(const services::plugins::Field& field);

    ParameterDialog& panel_;
    std::vector<std::pair<QString, std::function<QJsonValue()>>> answers_;
    std::vector<PickField*> picks_;
};

} // namespace spark3d::ui::desktop
