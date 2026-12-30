#pragma once

#include "spark3d/simulation/probe.hpp"
#include "spark3d/simulation/results.hpp"
#include "spark3d/viewport/study_scene.hpp"

#include <QObject>
#include <QPointF>
#include <QString>

#include <optional>
#include <vector>

class QLabel;

namespace spark3d::ui::desktop {

class Simulation;

/// Reads results at places that the user points to. While it is on, the value follows the pointer,
/// and a click keeps the place as a probe of the study.
class ResultProbes final : public QObject {
public:
    /// Belongs to the simulation and must not live longer.
    explicit ResultProbes(Simulation& simulation);

    void SetOn(bool on);
    [[nodiscard]] bool IsOn() const noexcept { return on_; }

    /// Adds the probes of the study to what is drawn, as points that move with the body.
    /// `values` has one value for each node of the result.
    void AddTo(viewport::ResultSurface& surface, const std::vector<double>& values, std::size_t step, double scale, const QString& symbol) const;
    /// What is drawn now, and where its points are on the body before it moves.
    void SetShown(viewport::ResultSurface surface, std::vector<kernel::Vec3> rest);
    void ForgetShown();

    /// "42.3 MPa", or an empty text when the shown quantity has no value there.
    [[nodiscard]] QString ValueOf(const simulation::Probe& probe) const;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    struct Found {
        kernel::Vec3 rest;
        double value = 0.0;
    };
    /// What the pointer is over, in pixels of the view.
    [[nodiscard]] std::optional<Found> At(const QPointF& pointer) const;
    void Keep(const Found& found);
    void Hint(const QPointF& pointer, const std::optional<Found>& found);

    Simulation& simulation_;
    bool on_ = false;
    viewport::ResultSurface shown_;
    std::vector<kernel::Vec3> rest_;
    QLabel* hint_ = nullptr; // Beside the pointer
    std::optional<QPointF> pressed_;
};

} // namespace spark3d::ui::desktop
