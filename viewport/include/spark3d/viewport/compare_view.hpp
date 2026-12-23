#pragma once

#include "spark3d/viewport/study_scene.hpp"

#include <QVTKOpenGLNativeWidget.h>

#include <memory>

class QColor;

namespace spark3d::viewport {

/// Simulation results side by side. All of them turn and move together.
class CompareView final : public QVTKOpenGLNativeWidget {
public:
    CompareView(int panes, QWidget* parent);
    ~CompareView() override;

    [[nodiscard]] int Panes() const;
    /// False when nothing can be drawn, as with StudyScene::ShowResult.
    bool ShowResult(int pane, const ResultSurface& surface);
    void ClearResult(int pane);
    [[nodiscard]] bool HasResult(int pane) const;
    /// Looks at all of the results from above and the front.
    void FitAll();
    void SetBackground(const QColor& top, const QColor& bottom);

private:
    void Refresh();

    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::viewport
