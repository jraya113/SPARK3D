#pragma once

#include "spark3d/ui/desktop/spacemouse_controller.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QByteArray>
#include <QObject>
#include <QString>

class QTimer;

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// Moves the model, the sheet or the picture with a SpaceMouse, and runs the commands of its buttons.
class SpaceMouseInput final : public QObject {
    Q_OBJECT

public:
    /// Belongs to the workspace.
    explicit SpaceMouseInput(DesktopWorkspace& workspace);

    void OnSpaceMouseReport(const SpaceMousePacket& packet);
    void OnShowSpaceMouseSettings();
    /// Asks Windows for the reports of the device. Does nothing elsewhere.
    void RegisterSpaceMouseRawInput();
    /// Takes the reports of the device out of a message of Windows.
    void ReadNativeEvent(const QByteArray& eventType, void* message);

private:
    /// Moves the view once for the time since the last step.
    void MoveBySpaceMouse();
    void DispatchSpaceMouseCommand(const QString& commandId);

    DesktopWorkspace& workspace_;
    SpaceMouseController spaceMouse_;
    QTimer* spaceMouseTimer_ = nullptr; // Runs while the cap is held
    double spaceMouseMovedAt_ = 0.0;
    kernel::Vec3 spaceMousePivot_{};
    bool spaceMousePivotKnown_ = false;
};

} // namespace spark3d::ui::desktop
