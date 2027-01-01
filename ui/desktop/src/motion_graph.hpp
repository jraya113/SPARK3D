#pragma once

#include "spark3d/motion/run_motion.hpp"

#include <QWidget>

#include <set>
#include <string>
#include <vector>

class QTreeWidget;

namespace spark3d::ui::desktop {

class CircuitGraph;

/// The Output Grapher: the values of a motion over time. Only curves in the same unit are drawn together.
class MotionGraph final : public QWidget {
    Q_OBJECT

public:
    explicit MotionGraph(QWidget* parent);

    /// The caller keeps both alive until the next call. Null takes everything away.
    void Show(const motion::MotionResult* result, const std::vector<motion::Curve>* curves);
    void SetMoment(double seconds);

signals:
    /// The user has double-clicked the row of a curve, to see when it is the largest.
    void MomentPicked(double seconds);

private:
    void Draw();

    QTreeWidget* list_ = nullptr;
    CircuitGraph* graph_ = nullptr;
    const std::vector<motion::Curve>* curves_ = nullptr;
    std::vector<double> seconds_;
    std::set<std::string> chosen_; // Names of the curves that are drawn
    bool isFilling_ = false;
};

} // namespace spark3d::ui::desktop
