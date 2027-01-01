#pragma once

#include "line_actor.hpp"
#include "scene_state.hpp"
#include "shared_looks.hpp"
#include "spark3d/viewport/model_scene.hpp"

#include <TopoDS_Shape.hxx>

#include <vtkActor.h>
#include <vtkActor2D.h>
#include <vtkMatrix4x4.h>
#include <vtkSmartPointer.h>
#include <vtkTexture.h>

#include <array>
#include <memory>
#include <optional>
#include <string>
#include <unordered_set>
#include <vector>

namespace spark3d::viewport {

class AnnotationLayer;
class BodyGroups;
class BodyLooks;
class CloudLayer;
class DatumLayer;
class GridLayer;
class GroundLayer;
class HandleLayer;
class LineLayer;
class PartLayer;
class ScenePicker;
class SectionHandle;
class SelectionHighlight;
class ShadowMaps;
class StandInLayer;

inline constexpr double kEmptyReach = 50.0; // How far a part without a body is shown around the origin, in mm

/// Turns and moves something from the origin and the axes of the model to this place.
[[nodiscard]] vtkSmartPointer<vtkMatrix4x4> MatrixOf(const kernel::Plane3& place);

/// What a scene keeps, and the steps that several of its files share.
struct ModelScene::Impl : SceneState {
    SharedLooks sharedLooks;
    std::unique_ptr<BodyLooks> looks;
    std::unique_ptr<SelectionHighlight> highlight;
    std::unique_ptr<ScenePicker> picker;
    std::unordered_set<std::string> askedToHide;
    std::string replaced;
    std::vector<BodyShift> exploded;
    bool showsTrails = true; // Of the exploded view
    LineActor trails; // Of the exploded view
    std::vector<BodyRenderEntry> surroundings;
    std::vector<BodyRenderEntry> hanging; // On the pointer
    std::unique_ptr<HandleLayer> handles;

    LineActor sketchLines;
    std::array<double, 3> sketchColor{0.15, 0.39, 0.92};
    LineActor previewLines; // Of a 3D sketch
    LineActor helperLines;
    LineActor chosenLines;
    LineActor guideDots;
    LineActor chosenDots;
    std::unique_ptr<AnnotationLayer> annotations;
    std::unique_ptr<DatumLayer> datums;
    std::unique_ptr<LineLayer> bodyLines;
    std::unique_ptr<BodyGroups> faceGroups;
    std::unique_ptr<BodyGroups> edgeGroups;
    std::unique_ptr<GroundLayer> ground;
    std::unique_ptr<CloudLayer> clouds;
    std::unique_ptr<PartLayer> coloredParts;
    std::unique_ptr<SectionHandle> handle;
    std::unique_ptr<ShadowMaps> maps;
    GroundAndShadows shadows;
    bool layersChanged = true; // The lines and the ground have to follow the bodies
    vtkSmartPointer<vtkTexture> paper;
    unsigned long beforeRender = 0;
    vtkSmartPointer<vtkActor> painting; // Null without one
    std::vector<drawing::ModelAnnotation> annotated; // What the layer shows without a stand-in
    std::unique_ptr<StandInLayer> standIn;
    std::unique_ptr<GridLayer> grid;
    bool datumsVisible = true;
    double backdrop[2][3]{};
    bool backdropGradient = false;

    SelectionInfo selection{};
    std::vector<SelectionInfo> items; // Everything selected. `selection` is the last one.

    SelectionInfo hover;
    SelectionFilter filter = SelectionFilter::FacesAndEdges;
    std::array<vtkSmartPointer<vtkActor2D>, 2> centerMark; // Null without one
    vtkSmartPointer<vtkActor> frames;                      // The same
    std::vector<kernel::Plane3> framePlaces;
    vtkSmartPointer<vtkActor> previewFrame;

    /// Replaces the axes in `actor`.
    void DrawFrames(vtkSmartPointer<vtkActor>& actor, const std::vector<kernel::Plane3>& places);

    IVtk_IdType nextShapeId = 1;
    bool hasCamera = false;
    bool originFramed = false; // Of a scene without bodies

    void AddLineActors();
    void ColorSketches();
    void DrawSketches();
    void ShowDatumLayer();
    /// Makes the planes and axes of the origin a little larger than the model.
    void UpdateDatumReach();
    /// Moves the camera so that the model fits in the view, or the origin when there is no model.
    void FitCamera();
    /// Makes the grid reach well beyond the model.
    void UpdateGrid();
    void CutBody(BodyRenderEntry& entry);
    void RemoveActors(BodyRenderEntry& entry);
    static void DrawRipples(BodyRenderEntry& entry);
    void DrawThreads(BodyRenderEntry& entry) const;
    BodyRenderEntry BuildEntry(const BodyGeometry& body, const TopoDS_Shape& occt, const std::shared_ptr<const SharedLook>& shared = nullptr);
    void ClearPreview();
    void MakeGhost(const std::string& id);
    /// Follows a selected face or edge to its new index. False when it is gone.
    bool Follow(SelectionInfo& item, bool bodyRebuilt) const;
    void Select(std::vector<SelectionInfo> wanted);
    void ApplyDisplayMode(const std::string& bodyId, BodyRenderEntry& entry);
    void ApplyVisibility(const std::string& bodyId, BodyRenderEntry& entry);
    void UpdateHidden();
    /// Symbols and beads of welds are left out while the welds are.
    void ShowAnnotationKinds();
    void UpdateLayers();
    /// The box around the bodies in the picture. Empty without one.
    [[nodiscard]] std::optional<std::array<double, 6>> ModelBox() const;
    void BeforeRender();
    void UpdateHighlightForSelection();
    void UpdateHover();
    /// Takes the sketches that are no longer drawn out of the selection. True when there was one.
    bool DropLostSketches();
};

} // namespace spark3d::viewport
