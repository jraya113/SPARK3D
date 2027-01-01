#pragma once

#include <QObject>

#include <functional>

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// Commands that make or change curves of the open sketch, with a panel.
class SketchShapeCommands final : public QObject {
    Q_OBJECT

public:
    explicit SketchShapeCommands(DesktopWorkspace& workspace)
        : workspace_(workspace) {}

    void OnSketchPolygon();
    void OnSketchCorner(bool round);
    /// Asks for a text. `place` returns the anchor of a new one; null changes `textId` instead.
    void OnSketchText(int textId, const std::function<int()>& place);
    /// Asks for the formulas of a new curve, or of this one.
    void OnSketchEquation(int curveId);
    void OnSketchOffset();
    void OnSketchMove(bool copyByDefault);
    void OnSketchStretch();
    void OnSketchAutoDimension();
    void OnSketchRotate();
    void OnSketchPatternRectangular();
    void OnSketchPatternCircular();

private:
    DesktopWorkspace& workspace_;
};

} // namespace spark3d::ui::desktop
