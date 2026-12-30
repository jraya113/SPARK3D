#pragma once

#include "spark3d/kernel/kernel_types.hpp"
#include "spark3d/simulation/body_cut.hpp"
#include "spark3d/simulation/results.hpp"
#include "spark3d/viewport/study_scene.hpp"

#include <QFrame>

#include <functional>
#include <map>
#include <optional>

class QComboBox;
class QLineEdit;
class QSlider;
class QToolButton;

namespace spark3d::ui::desktop {

/// The small panel over the 3D view that says how a result is shown: its colors, the ends of the
/// scale, and a cut through the body.
class ResultLegend final : public QFrame {
public:
    /// `changed` runs whenever the user changes something. `shows` runs when the user picks another quantity.
    ResultLegend(QWidget* host, std::function<void()> changed, std::function<void(int index)> shows);

    /// The same choices as in the ribbon.
    void SetQuantities(const QComboBox& like);
    /// Fits the scale of `surface` to the wishes of the user, and shows its ends.
    void Apply(viewport::ResultSurface& surface, simulation::Quantity quantity);
    /// The cut that the user wants through a body of this size.
    [[nodiscard]] std::optional<simulation::CutPlane> Cut(const kernel::BoundingBox& box) const;
    /// A cut only works where there are elements to cut.
    void SetCanCut(bool on);
    /// Forgets the ends of the scales, which belong to a result.
    void Forget();

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void Place();
    void TakeEnds();

    struct Ends {
        std::optional<double> low;
        std::optional<double> high;
    };

    std::function<void()> changed_;
    std::map<simulation::Quantity, Ends> ends_;
    simulation::Quantity quantity_ = simulation::Quantity::VonMises;
    QComboBox* quantities_ = nullptr;
    QComboBox* colors_ = nullptr;
    QLineEdit* low_ = nullptr;
    QLineEdit* high_ = nullptr;
    QToolButton* automatic_ = nullptr;
    QComboBox* cut_ = nullptr;
    QSlider* place_ = nullptr;
};

} // namespace spark3d::ui::desktop
