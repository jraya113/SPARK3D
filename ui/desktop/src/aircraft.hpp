#pragma once

#include "spark3d/aircraft/flight_plan.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QObject>

#include <optional>
#include <string>
#include <vector>

class QDockWidget;

namespace spark3d::ui::desktop {

class FlightPlayer;
struct RibbonGroup;

/// The Aircraft tab: designs to start from, their data, their analysis, and flights that are played in
/// the 3D view.
class Aircraft final : public QObject {
    Q_OBJECT

public:
    explicit Aircraft(DesktopWorkspace& workspace);

    [[nodiscard]] std::vector<RibbonGroup> BuildRibbon(QWidget* parent);
    /// A flight ends when the tab is closed.
    void ShowTab(bool open);
    /// The browser calls this whenever it is filled again. A flight shows the model from before.
    void ModelChanged();

private:
    void OnNewDrone();
    void OnNewAirplane();
    void OnOpenDesign();
    void OnData();
    void OnAnalyze();
    void OnFly();

    [[nodiscard]] std::filesystem::path DesignsFolder() const;
    /// Opens an aircraft that was made from the user's own numbers.
    void OpenOwn(const std::string& data);
    /// Makes the bodies of the design in a document of its own.
    bool Open(const aircraft::ReadyDesign& design);
    /// The aircraft of the document. Empty after a message when there is none.
    [[nodiscard]] std::optional<aircraft::ReadyDesign> Current();
    /// Gives an airplane its airflow, which is calculated only when something has changed.
    bool AddAirflow(aircraft::ReadyDesign& design);
    bool AskForPlan(const aircraft::ReadyDesign& design);
    void Play(const aircraft::ReadyDesign& design, aircraft::PlannedFlight flight);
    void StopFlight();

    DesktopWorkspace& workspace_;
    std::optional<aircraft::Aerodynamics> airflow_;
    std::string airflowOf_; // What airflow_ was calculated for
    std::optional<aircraft::FlightPlan> plan_; // Of the last flight of this kind of aircraft
    bool planIsForDrone_ = false;
    QDockWidget* dock_ = nullptr; // Created with the first flight
    FlightPlayer* player_ = nullptr;
};

} // namespace spark3d::ui::desktop
