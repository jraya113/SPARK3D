#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/document/datums.hpp"
#include "spark3d/document/noted_threads.hpp"
#include "spark3d/kernel/weld_beads.hpp"
#include "spark3d/drawing/model_annotations.hpp"
#include "spark3d/viewport/pbr_materials.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <array>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class vtkActor;
class vtkRenderer;
class vtkScalarsToColors;

namespace spark3d::viewport {

class HandleLayer;

/// Everything the scene needs to draw and pick one body, copied out of the document.
/// Shapes are immutable handles, so a copy is cheap and safe to hand to a render thread.
struct BodyGeometry {
    std::string id;
    kernel::Shape shape;
    std::vector<document::FaceRef> faces;
    std::vector<document::EdgeRef> edges;
    kernel::Shape display; // See PrepareForDisplay. Of a copy: its original. Null: the scene makes it
    std::vector<document::NotedThread> threads{}; // Those without a groove in the solid are drawn on its faces
    std::vector<kernel::WeldSection> bead{};      // Of a weld, whose ripples are drawn on it
};

[[nodiscard]] std::vector<BodyGeometry> CaptureBodies(const document::ICommandSession& session);

/// Makes the triangles that the scene draws, which takes most of the time that a large model needs to
/// appear. The scene is quick with these bodies, so this can be done before, on any thread.
void PrepareForDisplay(std::vector<BodyGeometry>& bodies);

/// The lines of a sketch, as points in the model.
struct SketchGeometry {
    std::string id;
    std::vector<std::vector<kernel::Vec3>> lines;

    friend bool operator==(const SketchGeometry& a, const SketchGeometry& b);
};

/// An area of a sketch that a command can use.
struct AreaGeometry {
    std::string sketchId;
    int index = 0; // Among the areas of that sketch
    kernel::Shape face;
};

/// The item that stands for an area.
[[nodiscard]] SelectionInfo AreaItem(const std::string& sketchId, int index);
/// The item that stands for a corner point of a body. `index` counts the corners of the body from 0.
[[nodiscard]] SelectionInfo VertexItem(const std::string& bodyId, int index);
/// The item that stands for a finished sketch.
[[nodiscard]] SelectionInfo SketchItem(const std::string& sketchId);

/// Every sketch that no solid was made from yet. Construction lines are left out.
[[nodiscard]] std::vector<SketchGeometry> CaptureSketches(const document::ICommandSession& session);

/// What is annotated on the model, unless it is hidden.
[[nodiscard]] std::vector<drawing::ModelAnnotation> CaptureAnnotations(const document::ICommandSession& session);

/// `items` with `item` added, or taken out when it is there already. Commands work on items of one
/// kind, and on faces and edges of one body, so the items that no longer fit are dropped.
[[nodiscard]] std::vector<SelectionInfo> Toggled(std::vector<SelectionInfo> items, const SelectionInfo& item);

/// How the space around the bodies looks.
enum class SceneStyle {
    Backdrop, // The background that the owner of the renderer has set
    Paper,    // A plain light background with a grid on the ground plane
};

/// A body that is drawn away from its place in the document.
struct BodyShift {
    std::string bodyId;
    kernel::Plane3 motion{}; // Where the origin and the axes of the model go
    bool hidden = false;     // Not drawn, as a weld in an exploded view
    bool exploded = false;   // By an exploded view with its parts apart, which shows no symbols of welds either
};

/// How one body looks when it differs from the rest.
struct BodyLook {
    std::string bodyId;
    std::string preset;                          // See ModelScene::ApplyAppearance. Not used with a color
    std::optional<std::array<double, 3>> color{}; // Red, green and blue from 0 to 1, on the plain appearance
    std::map<int, std::array<double, 3>> faces{}; // Faces with a color of their own, by index in the body
    std::vector<DecalLook> decals{};              // The later ones cover the earlier ones
    double opacity = 1.0;                         // Below 1, what is behind the body shows through

    bool operator==(const BodyLook&) const = default;
};

/// Blends see-through surfaces directly into the picture. VTK's default collects them in textures
/// first, which needs more than OpenGL ES 3.0 offers: on an iPad, the first selected face turned
/// the whole view black. Overlapping see-through surfaces are not sorted.
void UseDirectBlending(vtkRenderer* renderer);

/// What a call to ModelScene::Sync did.
struct SceneSyncResult {
    int rebuilt = 0;   // New bodies and bodies whose shape changed
    int unchanged = 0; // Bodies that kept their actors
    int removed = 0;   // Bodies that left the document
    bool selectionChanged = false;
};

/// The CAD bodies, selection highlight and camera framing inside one vtkRenderer.
/// Shared by the desktop ViewportWidget and the tablet QuickVtkViewport. Has no Qt dependency
/// and must only be used on the thread that owns the renderer.
class ModelScene {
public:
    explicit ModelScene(vtkRenderer* renderer);
    ~ModelScene();

    ModelScene(const ModelScene&) = delete;
    ModelScene& operator=(const ModelScene&) = delete;

    /// Makes the scene match `bodies`. Bodies whose shape is the same object as last time keep
    /// their actors, material and simulation colors. The first bodies are framed isometrically.
    SceneSyncResult Sync(const std::vector<BodyGeometry>& bodies);

    /// Draws these sketches in place of the earlier ones. SelectionFilter::Sketches and Everything pick
    /// them. True when a selected sketch is no longer drawn, which takes it out of the selection.
    bool SetSketches(const std::vector<SketchGeometry>& sketches);
    /// Red, green and blue from 0 to 1. Visual styles on paper keep their own blue.
    void SetSketchColor(const std::array<double, 3>& color);
    /// Shades these areas, so that they can be picked with SelectionFilter::Areas. Empty takes them away.
    void SetAreas(const std::vector<AreaGeometry>& areas);
    /// Empty takes them away.
    void SetGuides(const Guides& guides);
    /// Draws these in place of the earlier ones. A section cuts them too.
    void SetPointClouds(const std::vector<PointCloudGeometry>& clouds);
    /// Draws these beside the bodies, in place of the earlier ones. A section cuts them too.
    void SetColoredParts(const ColoredParts& parts);
    /// The ID of the colored part at a point given in pixels from the bottom left. Empty for none.
    [[nodiscard]] std::string ColoredPartAt(double x, double y) const;
    /// Leaves this sketch out of the picture, because it is open for changes and drawn elsewhere.
    void SetOpenSketch(const std::string& id);
    /// Where the grid of the Paper style lies: on the plane of an open sketch, or else at the bottom.
    void SetGridPlane(const kernel::Plane3& plane);

    /// Draws these annotations in place of the earlier ones.
    void SetAnnotations(const std::vector<drawing::ModelAnnotation>& annotations);
    /// Shows one of them in another color, or none for 0.
    void SelectAnnotation(int id);
    /// The annotation under a point given in framebuffer pixels from the bottom left, unless a body
    /// covers it. 0 for none.
    [[nodiscard]] int PickAnnotation(double x, double y);
    /// The point of the plane of an annotation that is under such a point.
    [[nodiscard]] std::optional<kernel::Vec3> OnAnnotationPlane(int id, double x, double y) const;

    /// Draws the planes, axes and points of the origin and the work planes, as large as the model. Only
    /// SceneStyle::Backdrop has them.
    void SetDatums(const std::vector<document::Datum>& datums);
    /// While this is on, every plane is drawn, and only planes and faces can be picked.
    void SetChoosingPlane(bool on);
    /// False leaves all of them out, for example while a sketch draws its own axes.
    void SetDatumsVisible(bool on);
    [[nodiscard]] bool DatumsVisible() const noexcept;
    /// Shows one of them as selected, or none for an empty ID.
    void SelectDatum(const std::string& id);
    [[nodiscard]] const std::string& SelectedDatum() const noexcept;
    /// Outlines one that a click would select. False when it was outlined already.
    bool SetDatumHover(const std::string& id);
    [[nodiscard]] bool IsDatumDrawn(const std::string& id) const;
    /// The one under a point given in framebuffer pixels from the bottom left, where `item` is what
    /// Pick has found there. Empty when the model is in the way.
    [[nodiscard]] std::string PickDatum(double x, double y, const SelectionInfo& item);

    /// The arrows of the command that is open. See Handle.
    [[nodiscard]] HandleLayer& Handles() noexcept;

    /// Draws the result of a command that is not carried out yet. What it adds is green, what it
    /// takes away is red, and what it keeps of an overlap is blue. The bodies that it changes or
    /// removes turn into ghosts, which can still be picked, while the new shapes cannot.
    void ShowPreview(const document::FeaturePreview& preview);
    void ClearPreview();

    /// Draws these shapes faintly around the bodies, in place of the earlier ones, such as the assembly around a
    /// part. They cannot be picked.
    void SetSurroundings(const std::vector<kernel::Shape>& shapes);
    /// Draws these shapes at `place`, over and above the bodies, such as a part that hangs on the pointer. They
    /// cannot be picked. Empty takes them away.
    void SetHanging(const std::vector<kernel::Shape>& shapes, const kernel::Plane3& place = {});
    /// Moves them. `place` is where the origin and the axes of the shapes go.
    void MoveHanging(const kernel::Plane3& place);
    /// Draws three short axes at each place, red, green and blue for X, Y and Z.
    void SetFrames(const std::vector<kernel::Plane3>& frames);

    /// Leaves these bodies out of the picture and out of picking, now and in later syncs.
    void SetHiddenBodies(const std::vector<std::string>& bodyIds);
    [[nodiscard]] std::vector<std::string> HiddenBodies() const; // In alphabetical order

    /// Draws only the edges of the bodies, because something else is drawn in place of this one. An empty ID
    /// brings them back.
    void SetReplacedBody(const std::string& bodyId);
    /// Draws exactly these bodies at another place, until the next call or Sync. Their faces can be
    /// picked there, but not their edges.
    void SetBodyShifts(const std::vector<BodyShift>& shifts);
    /// The same for an exploded view. It stays through Sync, with a line from the place of each body to
    /// where it is drawn when `trails` is set. SetBodyShifts({}) goes back to it. Empty puts the parts
    /// together again.
    void SetExplodedView(const std::vector<BodyShift>& shifts, bool trails = true);
    /// The point of a body under a point given in framebuffer pixels from the bottom left, with the ID
    /// of the body.
    [[nodiscard]] std::optional<std::pair<std::string, kernel::Vec3>> BodyPointAt(double x, double y) const;
    /// The point under the pointer that is as far away as `depth`.
    [[nodiscard]] kernel::Vec3 PointAtDepthOf(double x, double y, const kernel::Vec3& depth) const;

    void SetStyle(SceneStyle style);
    [[nodiscard]] SceneStyle Style() const noexcept;

    /// Lights finishes with surroundings that a shader works out by itself, in place of those of
    /// ConfigureHdriEnvironment. VTK can't prepare the pictures that those need on phones and tablets
    /// (OpenGL ES), and without surroundings metal is black.
    void SetFinishLight(LightingPreset preset);

    /// Cuts the bodies open at a plane, and leaves out what lies on the side that its normal points
    /// to. The cut surfaces are drawn in a color of their own. This only changes the picture.
    void SetSection(const std::optional<kernel::Plane3>& plane);
    [[nodiscard]] const std::optional<kernel::Plane3>& Section() const noexcept;
    /// The same with one or two planes. Section() is the first of them.
    void SetSectionView(const std::optional<SectionView>& view);
    [[nodiscard]] const std::optional<SectionView>& CurrentSectionView() const noexcept;
    /// Draws a plane of a section with an arrow to move it, or with two knobs to turn it.
    void SetSectionHandle(const std::optional<kernel::Plane3>& plane, bool turns);
    /// The part of the handle under a point given in framebuffer pixels from the bottom left.
    [[nodiscard]] SectionGrip PickSectionHandle(double x, double y) const;
    /// Lights up a part of the handle. False when it was lit already.
    bool SetSectionHandleHover(SectionGrip grip);
    /// How far a drag between two such points moves the plane along its normal in mm, or turns it in
    /// degrees. Empty when that cannot be told from this side.
    [[nodiscard]] std::optional<double> SectionDrag(const kernel::Plane3& start, SectionGrip grip, const std::array<double, 2>& from,
                                                    const std::array<double, 2>& to) const;
    /// The area of the cut surfaces of a body. Zero without a section through it.
    [[nodiscard]] double CutArea(const std::string& bodyId) const;

    /// Returns the edge, else the face, under a point given in framebuffer pixels from the
    /// bottom left. Does not change the selection.
    [[nodiscard]] SelectionInfo Pick(double x, double y);
    /// The same with another filter than the current one.
    [[nodiscard]] SelectionInfo Pick(double x, double y, SelectionFilter filter);
    /// How far beside an edge a pick may land, in framebuffer pixels. Fingers need more than a mouse.
    void SetPickRadius(double pixels);
    /// Everything under such a point through the whole model, the nearest first and every item once.
    /// With Faces these are all faces that the line of sight meets, also the ones at the back, and
    /// with Bodies every body once. At the same depth the smaller target comes first: a corner, then
    /// an edge, then a line of a sketch, then a face.
    [[nodiscard]] std::vector<SelectionInfo> ItemsUnder(double x, double y, SelectionFilter filter);
    /// What a window on the screen selects, through the whole model. Without `touching`, the items that
    /// are drawn completely inside the rectangle. With it, also the ones that the rectangle touches or
    /// that it lies inside. FacesAndEdges and Everything give faces and edges, and Everything sketches
    /// as well. The corners of the rectangle are in framebuffer pixels from the bottom left.
    [[nodiscard]] std::vector<SelectionInfo> ItemsInWindow(double x0, double y0, double x1, double y1, bool touching,
                                                           SelectionFilter filter);
    /// Where a corner point of a body is drawn. Nothing when the item is not a corner of a body.
    [[nodiscard]] std::optional<kernel::Vec3> VertexPoint(const SelectionInfo& item) const;

    void SetSelection(const SelectionInfo& selection);
    /// Adds an item to the selection, or takes it out when it is selected already. The item
    /// picked last is the one that Selection() returns.
    void ToggleSelection(const SelectionInfo& item);
    /// Selects exactly these items, of any kinds and bodies.
    void SetSelectedItems(const std::vector<SelectionInfo>& items);
    /// Every selected item, in the order in which they were picked.
    [[nodiscard]] const std::vector<SelectionInfo>& SelectedItems() const noexcept;
    void SetSelectionFilter(SelectionFilter filter);
    [[nodiscard]] SelectionFilter CurrentSelectionFilter() const noexcept;

    /// Outlines the item that a click would select. False when it was outlined already.
    bool SetHover(const SelectionInfo& item);
    [[nodiscard]] const SelectionInfo& Hover() const noexcept;
    [[nodiscard]] const SelectionInfo& Selection() const noexcept;

    void SetDisplayMode(DisplayMode mode);
    [[nodiscard]] DisplayMode CurrentDisplayMode() const noexcept;

    /// Leaves whole kinds of things out of the picture. What is set for each one of them stays as it is.
    /// Returns true when selected sketches are no longer drawn, and so no longer selected.
    bool SetObjectVisibility(const ObjectVisibility& kinds);
    [[nodiscard]] const ObjectVisibility& CurrentObjectVisibility() const noexcept;

    void SetGroundAndShadows(const GroundAndShadows& wanted);
    [[nodiscard]] const GroundAndShadows& CurrentGroundAndShadows() const noexcept;

    /// Applies a preset from GetMaterialPresets() to every body, now and in later syncs.
    /// An empty ID or "default" restores the plain appearance. Unknown IDs return false.
    bool ApplyAppearance(const std::string& presetId);
    /// Gives single bodies a look of their own, now and in later syncs. All others have the common one.
    void SetBodyLooks(const std::vector<BodyLook>& looks);

    /// Marks a point such as the center of mass, over everything else and always with the same size.
    void SetCenterMark(const std::optional<kernel::Vec3>& at);

    /// Colors a body by one value per tessellated point. Returns the color table, or null when
    /// the body is unknown or the number of values does not match.
    vtkScalarsToColors* ShowOverlay(const std::string& bodyId, const std::vector<double>& pointScalars);
    void ClearOverlay();
    [[nodiscard]] bool HasOverlay() const noexcept;

    /// Draws a painted surface over the bodies, in place of the earlier one. It cannot be picked.
    void SetPainting(const std::optional<Painting>& painting);
    [[nodiscard]] bool HasPainting() const noexcept;

    /// Draws `standIn` in place of all bodies, sketches and annotations. Nothing brings them back.
    void SetStandIn(const std::optional<StandIn>& standIn);
    /// Moves its points, whose number stays the same.
    void MoveStandIn(const std::vector<std::array<float, 3>>& points, const std::vector<std::array<float, 3>>& normals);
    [[nodiscard]] bool HasStandIn() const noexcept;

    [[nodiscard]] CameraState Camera() const;
    void SetCamera(const CameraState& state);
    void SetStandardView(StandardView view);
    void FitAll();
    void OrbitBy(double azimuthDegrees, double elevationDegrees);
    /// Turns around the vertical axis and never tips over.
    void OrbitUpright(double azimuthDegrees, double elevationDegrees);
    /// Moves the camera so the model follows a drag of this many framebuffer pixels.
    void PanByPixels(double right, double up);
    /// Zooms by a factor while the model stays put under a point given in framebuffer pixels
    /// from the bottom left.
    void ZoomAt(double x, double y, double factor);
    /// Fills the view with a rectangle given in framebuffer pixels from the bottom left.
    void ZoomToWindow(double x0, double y0, double x1, double y1);
    /// This camera, moved so that everything fits in the view. The scene keeps its own.
    [[nodiscard]] CameraState FittedCamera(const CameraState& state) const;
    /// The box around everything that FitAll shows. Empty when there is nothing.
    [[nodiscard]] std::optional<kernel::BoundingBox> VisibleBox() const;
    /// True once the camera was aimed at bodies.
    [[nodiscard]] bool HasCamera() const noexcept;

    /// The shaded actor of a body, or null.
    [[nodiscard]] vtkActor* BodyActor(const std::string& bodyId) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace spark3d::viewport
