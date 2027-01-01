#pragma once

#include "spark3d/simulation/study_answers.hpp"
#include "spark3d/simulation/study_steps.hpp"

#include <QWidget>

#include <functional>
#include <vector>

class QDockWidget;
class QLabel;
class QVBoxLayout;

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// The Study Guide beside the model: what the study has, what to do next, and what its results mean.
class StudyGuide final : public QWidget {
    Q_OBJECT

public:
    explicit StudyGuide(DesktopWorkspace& workspace);

    void Show(const std::vector<simulation::StudyStep>& steps, const simulation::StudyAnswer& answer, bool outOfDate);
    /// Only while the Simulate tab is open, and only when the user has not closed it.
    void SetTabOpen(bool open);
    void SetWanted(bool wanted);
    [[nodiscard]] bool IsWanted() const { return wanted_; }

signals:
    /// The user has clicked a step.
    void StepPicked(simulation::StudyStepKind kind);
    void WantedChanged(bool wanted);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    QDockWidget* dock_ = nullptr;
    QVBoxLayout* steps_ = nullptr;
    QLabel* answer_ = nullptr;
    bool open_ = false;
    bool wanted_ = true;
};

} // namespace spark3d::ui::desktop
