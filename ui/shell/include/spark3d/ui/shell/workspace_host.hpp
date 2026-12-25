#pragma once

#include <functional>
#include <string>
#include <vector>

class QImage;
class QPainter;

namespace spark3d::document {
struct FeatureNode;
}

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

/// The drawing sheet that is open.
struct HostSheetState {
    bool open = false;
    std::string tool; // The name of the ribbon button that chose the active tool
    bool hasSelection = false;
    bool canUndo = false;
    bool canRedo = false;
    std::vector<std::string> sheets; // Their names
    int current = 0;
};

enum class SheetAction {
    Open,
    Close,
    Select, // Puts the active tool away
    Edit,   // Opens the panel of what is selected
    Delete  // Deletes what is selected
};

/// The page with the photorealistic picture.
struct HostRenderState {
    bool open = false;
    bool canUndo = false;
    bool canRedo = false;
    std::string material; // Of what is selected. Empty: as in the model
    std::string progress;
    double saving = -1.0; // How much of the finished picture is made, from 0 to 1. Negative: none is being made
};

enum class RenderPanel { Materials, Lighting, Background, Camera, Picture };

/// Something to set in a panel of the render page.
struct HostControl {
    enum class Kind { Text, Choice, Number, Slider, Switch, Color, Button };
    Kind kind = Kind::Text;
    std::string id;
    std::string label;
    std::string text; // The value as it is shown. A color is #rrggbb
    double value = 0.0; // The index of a choice, or 1 for a switch that is on
    double least = 0.0;
    double most = 0.0;
    std::string unit;
    std::vector<std::string> choices;
    bool usable = true;
};

struct HostMaterial {
    std::string id;
    std::string name;
};

/// What is another one now on the render page.
enum class RenderChange {
    State,     // It was opened or closed, or its settings or selection changed
    Progress,
    Materials, // The list of them
    Pictures,  // Of the materials
    Look       // The picture itself
};

enum class PageTouch { Tap, DoubleTap, DragStart, DragMove, DragEnd, DragCancel };

/// What touches the page. A pen or a mouse hits what it points at. A finger
/// covers it.
enum class Pointer { Finger,
                     Fine };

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
    /// Adds a new step after the person has set its values in its panel, which begins with those of `start`.
    virtual void AddStep(const std::function<document::FeatureNode()>& start) = 0;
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

    [[nodiscard]] virtual HostSheetState SheetState() const = 0;
    virtual void OnSheet(SheetAction action) = 0;
    /// Shows another sheet of the drawing, counted from 0.
    virtual void ShowSheet(int index) = 0;

    // --- The photorealistic picture ---
    [[nodiscard]] virtual HostRenderState RenderState() const = 0;
    virtual void ShowRenderPage(bool show) = 0;
    [[nodiscard]] virtual std::vector<HostControl> RenderControls(RenderPanel panel) const = 0;
    /// Takes the value as in HostControl. Any value presses a button. A color is 0xrrggbb, and a
    /// negative one lets the person choose. Buttons, choices and colors may open a dialog.
    virtual void SetRenderControl(const std::string& id, double value) = 0;
    /// Those that fit the chosen group and the search.
    [[nodiscard]] virtual std::vector<HostMaterial> RenderMaterials() const = 0;
    virtual void SearchRenderMaterials(const std::string& text) = 0;
    /// Gives a material to what is selected.
    virtual void UseRenderMaterial(const std::string& id) = 0;
    /// Empty until it is made.
    [[nodiscard]] virtual QImage RenderMaterialPicture(const std::string& id) const = 0;
    /// The space around the picture that other things cover.
    virtual void SetRenderMargins(double left, double top, double right, double bottom) = 0;
    /// Turns the camera of the picture for a drag of this many pixels.
    virtual void TurnRender(double dx, double dy) = 0;

    // --- The page that takes the place of the 3D view: the picture, the drawing sheet or else the sketch ---
    /// With `on`, the page is shown by PaintPage and fingers hit things from further away.
    virtual void UseByTouch(bool on) = 0;
    /// What the next touches of the page come from.
    virtual void PointWith(Pointer pointer) = 0;
    /// Draws the page at this size. Touch input uses the same coordinates.
    virtual void PaintPage(QPainter& painter, int width, int height) = 0;
    virtual void TouchPage(PageTouch touch, double x, double y) = 0;
    virtual void PanPage(double dx, double dy) = 0;
    virtual void ZoomPage(double x, double y, double factor) = 0;

    /// The appearance of all bodies, which is saved with the document.
    [[nodiscard]] virtual std::string Appearance() const = 0;
    virtual void SetAppearance(const std::string& presetId) = 0;
};

} // namespace spark3d::ui::shell
