#pragma once

#include "spark3d/drawing/drawing.hpp"

#include <QObject>

#include <optional>

namespace spark3d::ui::desktop {

class DesktopWorkspace;

/// Symbols of the user's own, balloons and magnetic lines.
class DrawingSymbolCommands final : public QObject {
    Q_OBJECT

public:
    explicit DrawingSymbolCommands(DesktopWorkspace& workspace)
        : workspace_(workspace) {}

    void EditBalloon(drawing::Symbol symbol);
    void EditMagneticLine(int id);
    void OnOwnSymbol();
    /// Asks for the name of a new symbol, and lets the user place it. Refuses when there is no shape.
    void MakeOwnSymbol(std::optional<drawing::OwnTitleBlock> shape);
    void EditOwnSign(drawing::Symbol symbol);

private:
    DesktopWorkspace& workspace_;
};

} // namespace spark3d::ui::desktop
