#pragma once

#include "spark3d/sketch/sketch_conflict.hpp"

#include <QObject>
#include <QString>

#include <optional>

class QStatusBar;
class QToolButton;

namespace spark3d::ui::desktop {

class SketchCanvas;

/// Finds what is wrong with the open sketch and helps to put it right: constraints that contradict
/// each other, and outlines that are not closed. Belongs to the canvas.
class SketchDiagnosticsController final : public QObject {
    Q_OBJECT

public:
    SketchDiagnosticsController(SketchCanvas* canvas, QStatusBar* bar);

    /// Shows the button in the status bar while there is a conflict.
    void Refresh();
    /// Asks which of the conflicting constraints gives way.
    void FixConflict();
    void CheckProfile();
    /// The sketch was closed.
    void Clear();

signals:
    void Message(const QString& text);
    void Failed(const QString& reason);

private:
    /// The conflict after the answer of the user, or nothing when the panel was canceled.
    [[nodiscard]] std::optional<document::SketchData> Ask(const sketch::SketchConflict& conflict);
    void Mark(const sketch::SketchConflict& conflict, int chosen);
    [[nodiscard]] QString NameOf(const document::SketchConstraint& constraint) const;

    SketchCanvas* canvas_;
    QToolButton* button_;
    std::optional<sketch::SketchConflict> conflict_;
};

} // namespace spark3d::ui::desktop
