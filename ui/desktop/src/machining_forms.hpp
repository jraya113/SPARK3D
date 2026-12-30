#pragma once

#include "spark3d/machining/job.hpp"
#include "value_box.hpp"

#include <QString>

#include <functional>
#include <optional>
#include <string>
#include <vector>

class QComboBox;

namespace spark3d::ui::desktop {

class DesktopWorkspace;
class ParameterDialog;

/// The panels of the CAM tab. Each one changes what it is given, and returns false when the user cancels.
class MachiningForms {
public:
    /// What the panels need from the window
    struct Host {
        DesktopWorkspace& workspace;
        ValueBox::Evaluator evaluate;
        std::function<QString(const std::string& bodyId)> nameOf;
        std::function<std::optional<double>(const std::string& bodyId)> thicknessOf; // Of something flat
        std::function<void(ParameterDialog&)> connectPicks;
        std::function<void()> endPicks;
        std::vector<std::string> selected; // Bodies
    };
    explicit MachiningForms(Host host) : host_(std::move(host)) {}

    /// `before` is the setup in front of this one, or null.
    [[nodiscard]] bool Ask(machining::MillSetup& setup, const machining::MillSetup* before);
    [[nodiscard]] bool Ask(machining::FlatSetup& setup, bool isNew);
    [[nodiscard]] bool Ask(machining::Machine& machine);
    [[nodiscard]] bool Ask(machining::Operation& operation, const std::vector<machining::Tool>& tools);
    [[nodiscard]] bool AskCutting(machining::FlatSetup& setup);

    /// The bodies that were selected when the forms were made
    [[nodiscard]] const std::vector<std::string>& Selected() const { return host_.selected; }

    [[nodiscard]] static QString NameOf(machining::OperationKind kind);
    [[nodiscard]] static QString NameOf(machining::Controller controller);
    [[nodiscard]] static QString NameOf(machining::PartSide side);
    /// "T2 Ball end mill, 3 mm"
    [[nodiscard]] static QString NameOf(const machining::Tool& tool, document::LengthUnit unit);

private:
    void Prepare(ParameterDialog& panel) const;
    /// A speed. It is kept in mm/min, and shown in the unit of the document.
    [[nodiscard]] std::function<double()> AddFeed(ParameterDialog& panel, const char* name, const QString& label, double value, double least = 1.0) const;
    /// The known machines of this kind. The data of each entry is its place in the list, or -1.
    [[nodiscard]] QComboBox* AddKnownMachines(ParameterDialog& panel, const machining::Machine& machine) const;
    void AddRouter(ParameterDialog& panel, machining::FlatProcess& process, std::vector<std::function<void()>>& take) const;
    void AddBeam(ParameterDialog& panel, machining::FlatSetup& setup, std::vector<std::function<void()>>& take) const;

    Host host_;
};

} // namespace spark3d::ui::desktop
