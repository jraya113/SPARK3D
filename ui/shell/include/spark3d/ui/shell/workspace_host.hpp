#pragma once

#include <string>
#include <vector>

class QPainter;

namespace spark3d::ui::shell {

/// A command that the desktop workspace offers in its ribbon.
struct HostCommand {
    std::string name; // The object name of its button, such as "holeButton", else its tab and label
    std::string label;
    std::string group; // The ribbon tab that it is on
};

/// The sketch that is open for drawing.
struct HostSketchState {
    bool open = false;
    std::string id;   // Empty while the sketch is new
    std::string tool; // The command that chose the active tool, such as "sketch.line"
    bool construction = false;
    bool hasSelection = false;
    std::string constraintStatus;
};

enum class SketchTouch { Tap, DoubleTap, DragStart, DragMove, DragEnd, DragCancel };

/// Gives the tablet interface the commands, files and sketches of the desktop workspace, so that
/// both work on the same document in the same way and every command is written only once.
class WorkspaceHost {
public:
    virtual ~WorkspaceHost() = default;

    [[nodiscard]] virtual std::vector<HostCommand> Commands() const = 0;
    /// Runs a command by its ribbon name or its registry id, such as "file.save". False when
    /// there is no such command or it is switched off.
    virtual bool RunCommand(const std::string& name) = 0;

    /// True while a command panel is open and waits for picks in the 3D view. Taps on the model
    /// then belong to the panel.
    [[nodiscard]] virtual bool WantsPicks() const = 0;

    // --- Steps of the history, by feature ID. Each asks the person when other steps are affected. ---
    /// Opens the panel or the sketch that the step was made with.
    virtual void EditStep(const std::string& featureId) = 0;
    virtual void DeleteStep(const std::string& featureId) = 0;
    /// Leaves the step out of the model, or brings it back.
    virtual void SuppressStep(const std::string& featureId) = 0;
    /// Puts a step right before another one, or at the end when `beforeId` is empty. Without a
    /// `featureId`, rolls the model back to right before `beforeId`, or forward to the end.
    virtual void MoveStep(const std::string& featureId, const std::string& beforeId) = 0;

    /// Starts a sketch on an origin plane, given as a document::StandardPlane.
    virtual void StartSketch(int standardPlane) = 0;
    virtual void EditSketch(const std::string& featureId) = 0;
    [[nodiscard]] virtual HostSketchState SketchState() const = 0;
    /// The sketch that was finished last. Empty before the first one.
    [[nodiscard]] virtual std::string LastSketchId() const = 0;

    /// With `on`, the open sketch is shown by PaintSketch and fingers hit things from further away.
    virtual void UseSketchByTouch(bool on) = 0;
    /// Draws the open sketch at this size. Touch input uses the same coordinates.
    virtual void PaintSketch(QPainter& painter, int width, int height) = 0;
    virtual void TouchSketch(SketchTouch touch, double x, double y) = 0;
    virtual void PanSketch(double dx, double dy) = 0;
    virtual void ZoomSketch(double x, double y, double factor) = 0;

    /// The appearance of all bodies, which is saved with the document.
    [[nodiscard]] virtual std::string Appearance() const = 0;
    virtual void SetAppearance(const std::string& presetId) = 0;
};

} // namespace spark3d::ui::shell
