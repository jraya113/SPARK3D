#pragma once

#include "circuit_graph.hpp"
#include "flight_units.hpp"
#include "spark3d/aircraft/flight_plan.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QElapsedTimer>
#include <QPointer>
#include <QTimer>
#include <QWidget>

#include <string>
#include <vector>

class QComboBox;
class QLabel;
class QSlider;
class QToolButton;

namespace spark3d::viewport {
class ViewportWidget;
}

namespace spark3d::ui::desktop {

/// Plays a flight: moves the model in the 3D view along its path, and shows its values as graphs.
class FlightPlayer final : public QWidget {
    Q_OBJECT

public:
    explicit FlightPlayer(QWidget* parent);

    /// Bodies that leave the vehicle. They disappear at that time.
    struct Drop {
        double time = 0.0;
        std::vector<std::string> bodies;
    };

    /// `center` is the center of gravity of the bodies in mm. `toFlight` turns the axes of the model to
    /// those of the flight, with X to the nose, Y left and Z up. A drone has them already.
    void Play(viewport::ViewportWidget* view, std::vector<std::string> bodies, const kernel::Vec3& center,
              aircraft::PlannedFlight flight, const flight::Quaternion& toFlight = {}, std::vector<Drop> drops = {});
    /// For the values that it shows from the next flight on.
    void SetUnits(const FlightUnits& units) { units_ = units; }
    /// Puts the model and the view back to where they were.
    void Stop();
    [[nodiscard]] bool IsShown() const noexcept { return shown_; }

signals:
    void CloseRequested();

private:
    struct Values {
        std::vector<double> time;
        std::vector<double> height, groundSpeed, airspeed, climb;
        std::vector<double> pitch, bank, angleOfAttack;
        std::vector<double> voltage, current;
        std::vector<std::vector<double>> motors;
    };

    void FillValues();
    void ShowGraph();
    void ShowPath();
    void SetPlaying(bool playing);
    void Tick();
    void GoTo(double seconds);
    void ChangeView();

    QToolButton* play_;
    QSlider* place_;
    QComboBox* rate_;
    QComboBox* view_;
    QComboBox* choice_;
    QLabel* text_;
    CircuitGraph* graph_;
    QTimer timer_;
    QElapsedTimer clock_;

    QPointer<viewport::ViewportWidget> viewport_;
    std::vector<std::string> bodies_;
    std::vector<Drop> drops_;
    kernel::Vec3 center_{};
    flight::Quaternion toFlight_{};
    aircraft::PlannedFlight flight_;
    Values values_; // In `units_`
    FlightUnits units_{document::LengthUnit::Millimeter};
    std::vector<std::string> hiddenBefore_;
    viewport::CameraState before_; // The view when the flight was started
    kernel::Vec3 cameraAt_{};      // Where the aircraft was when the camera last followed it, in mm
    double time_ = 0.0;
    double markSize_ = 0.0; // Of the dot that marks the aircraft when the whole path is shown, in mm
    bool shown_ = false;
};

} // namespace spark3d::ui::desktop
