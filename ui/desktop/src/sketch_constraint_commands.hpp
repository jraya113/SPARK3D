#pragma once

#include <QObject>

#include <string>

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// Constraints and dimensions of the open sketch.
class SketchConstraintCommands final : public QObject {
    Q_OBJECT

public:
    explicit SketchConstraintCommands(DesktopWorkspace& workspace)
        : workspace_(workspace) {}

    /// The command that the clicks in the sketch are for
    [[nodiscard]] const std::string& Current() const { return constraintTool_; }
    /// Puts a constraint on the selection, or asks for what it needs.
    void OnSketchConstraint(const std::string& id);
    void OnSketchPicked();
    void OnSketchDimension();
    void OnEditDimension(int constraintId);

private:
    /// Asks for the size of what is selected. False when it has none.
    bool AskDimension();

    DesktopWorkspace& workspace_;
    std::string constraintTool_; // The command that the clicks in the sketch are for
};

} // namespace spark3d::ui::desktop
