#pragma once

#include <QObject>

#include <string>

class QDockWidget;

namespace spark3d::ui::desktop {

class DesktopWorkspace;
class FlightPlayer;
class RocketPanel;

/// The Rocket tab, the panel with the flight of a model rocket, and the player that shows it in the 3D view.
class RocketTab final : public QObject {
    Q_OBJECT

public:
    /// Adds the tab. Belongs to the workspace.
    explicit RocketTab(DesktopWorkspace& workspace);
    /// Once the docks before it are there
    void BuildRocketPanel();

    [[nodiscard]] int Index() const { return rocketTabIndex_; }
    /// The launch and the motors, as the document keeps them
    [[nodiscard]] std::string SetupText() const;
    void SetSetupText(const std::string& text);
    void Refresh();
    void HidePanel();
    void OnRocketFlight();
    void StopRocketFlight();

private:
    void PlayRocketFlight();
    void OnFinStrength();
    void OnRocketAirflow();

    DesktopWorkspace& workspace_;
    QDockWidget* rocketDock_ = nullptr;
    RocketPanel* rocketPanel_ = nullptr;
    int rocketTabIndex_ = -1;
    QDockWidget* rocketFlightDock_ = nullptr; // Created with the first flight that is shown
    FlightPlayer* rocketPlayer_ = nullptr;
};

} // namespace spark3d::ui::desktop
