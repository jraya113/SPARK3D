#pragma once

#include "spark3d/rocketry/landing_spread.hpp"

#include <QDialog>
#include <QWidget>

class QLabel;
class QSpinBox;

namespace spark3d::ui::desktop {

/// Where a rocket came down in many launches, seen from above with north up.
class LandingMap final : public QWidget {
    Q_OBJECT
public:
    explicit LandingMap(QWidget* parent = nullptr) : QWidget(parent) { setMinimumSize(340, 340); }

    void Show(rocketry::LandingSpread spread);
    [[nodiscard]] const rocketry::LandingSpread& Spread() const { return spread_; }
    [[nodiscard]] QSize sizeHint() const override { return {520, 480}; }

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    rocketry::LandingSpread spread_;
};

/// Flies the rocket many times with small differences, and shows where it lands.
class LandingMapDialog final : public QDialog {
    Q_OBJECT
public:
    LandingMapDialog(rocketry::RocketDesign design, rocketry::MotorPlan motors, rocketry::RocketLaunch launch, QWidget* parent);

private:
    void Calculate();

    rocketry::RocketDesign design_;
    rocketry::MotorPlan motors_;
    rocketry::RocketLaunch launch_;
    rocketry::LaunchSpread spread_;
    QSpinBox* launches_ = nullptr;
    LandingMap* map_ = nullptr;
    QLabel* result_ = nullptr;
};

} // namespace spark3d::ui::desktop
