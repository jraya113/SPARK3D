#include "command_menu.hpp"

#include "spark3d/ui/shell/workspace_host.hpp"

#include <QCoreApplication>
#include <QStringList>

#include <algorithm>
#include <string_view>

namespace spark3d::ui::tablet {

namespace {

/// Where a desktop command goes on the tablet, and its icon there.
struct Place {
    std::string_view command;
    const char* icon;
    const char* menu; // Null: not in a menu, for example because the tablet has its own control for it
    const char* label = nullptr; // Where the ribbon's label only makes sense beside its group
};

constexpr Place kPlaces[] = {
    {"workPlaneButton", "work-plane", "Construct", QT_TRANSLATE_NOOP("TabletMenu", "Work Plane")},
    {"workAxisButton", "work-axis", "Construct", QT_TRANSLATE_NOOP("TabletMenu", "Work Axis")},
    {"workPointButton", "work-point", "Construct", QT_TRANSLATE_NOOP("TabletMenu", "Work Point")},
    {"rectangularPatternButton", "pattern-rect", "Transform", QT_TRANSLATE_NOOP("TabletMenu", "Rectangular Pattern")},
    {"circularPatternButton", "pattern-circ", "Transform", QT_TRANSLATE_NOOP("TabletMenu", "Circular Pattern")},
    {"mirrorButton", "mirror", "Transform"},
    {"extrudeButton", "extrude", "Tools"},
    {"revolveButton", "revolve", "Tools"},
    {"sweepButton", "sweep", "Tools"},
    {"loftButton", "loft", "Tools"},
    {"holeButton", "hole", "Tools"},
    {"threadButton", "thread", "Tools"},
    {"ribButton", "rib", "Tools"},
    {"draftButton", "draft", "Tools"},
    {"combineButton", "union", "Tools"},
    {"splitBodyButton", "split-body", "Tools", QT_TRANSLATE_NOOP("TabletMenu", "Split Body")},
    {"formButton", "form", "Insert", QT_TRANSLATE_NOOP("TabletMenu", "Freeform")},
    {"editFormButton", "edit-form", "Insert"},
    {"findFeaturesButton", "find-features", "Tools"},
    {"splitFaceButton", "split-face", "Tools"},
    {"coilButton", "coil", "Tools"},
    {"embossButton", "emboss", "Tools"},
    {"moveBodyButton", "move-body", "Transform", QT_TRANSLATE_NOOP("TabletMenu", "Move by Values")},
    {"alignButton", "align", "Transform"},
    {"freeMoveButton", "free-move", "Transform"},
    {"freeRotateButton", "free-rotate", "Transform"},
    {"gridSnapButton", "grid-snap", "Transform"},
    {"cutSlotButton", "cut-slot", "More"},
    {"grillButton", "grill", "More"},
    {"ruleFilletButton", "rule-fillet", "More"},
    {"sculptButton", "sculpt", "More"},
    {"latticeButton", "lattice", "More"},
    {"facePatternButton", "face-pattern", "More"},
    {"connectFacesButton", "connect-faces", "More"},
    {"copyObjectButton", "copy-object", "Transform"},
    {"bendPartButton", "bend-part", "Transform"},
    {"unwrapButton", "unwrap", "More"},
    {"markButton", "mark", "More"},
    {"finishButton", "finish", "More"},
    {"decalButton", "decal", "More"},
    {"scaleBodyButton", "scale", "Transform", QT_TRANSLATE_NOOP("TabletMenu", "Scale by Factor")},
    {"pathPatternButton", "pattern-path", "Transform", QT_TRANSLATE_NOOP("TabletMenu", "Pattern Along Path")},
    {"patternFollowButton", "pattern-follow", "Transform"},
    {"sketchPatternButton", "pattern-sketch", "Transform", QT_TRANSLATE_NOOP("TabletMenu", "Pattern at Points")},
    {"sectionButton", "section-view", "More", QT_TRANSLATE_NOOP("TabletMenu", "Section View")},
    {"placeButton", "insert-component", "Insert", QT_TRANSLATE_NOOP("TabletMenu", "Component")},
    {"updateComponentsButton", "update-parts", "More"},
    {"imateButton", "imate", "More"},
    {"connectIMatesButton", "imate-connect", "More", QT_TRANSLATE_NOOP("TabletMenu", "Connect iMates")},
    {"adaptSizeButton", "adapt-size", "More", QT_TRANSLATE_NOOP("TabletMenu", "Adapt Size")},
    {"cutPartsButton", "cut-parts", "More", QT_TRANSLATE_NOOP("TabletMenu", "Cut Parts")},
    {"replaceComponentButton", "replace-component", "More", QT_TRANSLATE_NOOP("TabletMenu", "Replace Part")},
    {"openPartButton", "open-part", "More", QT_TRANSLATE_NOOP("TabletMenu", "Open Part")},
    {"returnToAssemblyButton", "return-to-assembly", "More", QT_TRANSLATE_NOOP("TabletMenu", "Return to Assembly")},
    {"explodeButton", "explode", "More", QT_TRANSLATE_NOOP("TabletMenu", "Exploded View")},
    {"assemblyPatternButton", "", nullptr},
    {"assemblyCircularButton", "", nullptr},
    {"assemblyMirrorButton", "", nullptr},
    {"fastenerButton", "fastener", "Insert", QT_TRANSLATE_NOOP("TabletMenu", "Standard part")},
    {"boltedJointButton", "bolted-joint", "Insert"},
    {"gearsButton", "gear-pair", "Insert"},
    {"shaftButton", "shaft", "Insert"},
    {"bearingButton", "bearing", "Insert"},
    {"springButton", "spring", "Insert"},
    {"beltButton", "belt-drive", "Insert"},
    {"camButton", "cam", "Insert"},
    {"splineButton", "spline-shaft", "Insert"},
    {"oRingButton", "o-ring", "Insert"},
    {"frameButton", "frame", "Insert"},
    {"trimMemberButton", "trim-member", "Insert"},
    {"endCapButton", "end-cap", "Insert"},
    {"gussetButton", "gusset", "Insert"},
    {"pipeButton", "pipe", "Insert"},
    {"harnessButton", "harness", "Insert"},
    {"moldButton", "mold", "Insert"},
    {"moldCoolingButton", "mold-cooling", "Insert"},
    {"ejectorPinsButton", "ejector-pins", "Insert"},
    {"moldBaseButton", "mold-base", "Insert"},
    {"cutListButton", "cut-list", "More"},
    {"calculatorsButton", "calculator", "More"},
    {"noseConeButton", "nose-cone", "Insert"},
    {"bodyTubeButton", "body-tube", "Insert"},
    {"rocketTransitionButton", "rocket-transition", "Insert"},
    {"sideBoostersButton", "side-boosters", "Insert"},
    {"rocketFinsButton", "rocket-fins", "Insert"},
    {"motorMountButton", "motor-mount", "Insert"},
    {"launchLugButton", "launch-lug", "Insert"},
    {"rocketLoadButton", "parachute", "Insert"},
    {"rocketFlightButton", "rocket-flight", "More"},
    {"assembleButton", "assemble", "More"},
    {"constrainButton", "constrain", "More"},
    {"jointButton", "joint", "More"},
    {"motionButton", "motion", "More"},
    {"interferenceButton", "interference", "More"},
    {"loadPartsButton", "load-parts", "More"},
    {"pointCloudButton", "point-cloud", "More"},
    {"removalPathButton", "removal-path", "More"},
    {"bomButton", "bill-of-materials", "More"},
    {"showRelationsButton", "relations-show", "More", QT_TRANSLATE_NOOP("TabletMenu", "Show Relationships")},
    {"showSickButton", "relations-sick", "More", QT_TRANSLATE_NOOP("TabletMenu", "Show Broken Relationships")},
    {"hideRelationsButton", "relations-hide", "More", QT_TRANSLATE_NOOP("TabletMenu", "Hide Relationships")},
    {"freedomButton", "degrees-of-freedom", "More"},
    {"newDesignViewButton", "save-view", "More", QT_TRANSLATE_NOOP("TabletMenu", "New Design View")},
    {"newPositionButton", "position", "More"},
    {"simplifyButton", "simplify", "More"},
    {"parametersButton", "parameters", "More"},
    {"unitsButton", "units", "More", QT_TRANSLATE_NOOP("TabletMenu", "Document Units")},
    {"materialsButton", "material", "More"},
    {"bodyMaterialButton", "body-material", "More", QT_TRANSLATE_NOOP("TabletMenu", "Body Material")},
    {"massPropertiesButton", "mass-properties", "More", QT_TRANSLATE_NOOP("TabletMenu", "Mass Properties")},
    {"linkSheetButton", "parameter-sheet", "More", QT_TRANSLATE_NOOP("TabletMenu", "Link Spreadsheet")},
    {"sheetFaceButton", "sheet-face", "More", QT_TRANSLATE_NOOP("TabletMenu", "Sheet Metal Face")},
    {"sheetFlangeButton", "sheet-flange", "More"},
    {"sheetHemButton", "sheet-hem", "More"},
    {"sheetContourButton", "sheet-contour", "More", QT_TRANSLATE_NOOP("TabletMenu", "Contour Flange")},
    {"sheetFoldButton", "sheet-bend", "More", QT_TRANSLATE_NOOP("TabletMenu", "Fold at Line")},
    {"sheetJoinButton", "sheet-join", "More", QT_TRANSLATE_NOOP("TabletMenu", "Join Sheets")},
    {"sheetCutButton", "sheet-cut", "More", QT_TRANSLATE_NOOP("TabletMenu", "Sheet Metal Cut")},
    {"sheetRipButton", "sheet-rip", "More"},
    {"sheetCornerButton", "sheet-corner", "More", QT_TRANSLATE_NOOP("TabletMenu", "Sheet Metal Corner")},
    {"sheetConvertButton", "sheet-convert", "More", QT_TRANSLATE_NOOP("TabletMenu", "Convert to Sheet Metal")},
    {"sheetRollButton", "sheet-roll", "More", QT_TRANSLATE_NOOP("TabletMenu", "Contour Roll")},
    {"sheetLoftButton", "sheet-loft", "More", QT_TRANSLATE_NOOP("TabletMenu", "Lofted Flange")},
    {"sheetPunchButton", "sheet-punch", "More", QT_TRANSLATE_NOOP("TabletMenu", "Sheet Metal Punch")},
    {"sheetUnfoldButton", "sheet-unfold", "More"},
    {"sheetSideButton", "sheet-side", "More", QT_TRANSLATE_NOOP("TabletMenu", "Sheet Metal Front Side")},
    {"sheetMarkButton", "sheet-mark", "More", QT_TRANSLATE_NOOP("TabletMenu", "Center Line for Forming")},
    {"sheetRefoldButton", "sheet-refold", "More"},
    {"flatPatternButton", "flat-pattern", "More"},
    {"flatPatternDxfButton", "export-dxf", "More"},
    {"sheetDefaultsButton", "sheet-defaults", "More", QT_TRANSLATE_NOOP("TabletMenu", "Sheet Metal Defaults")},
    {"bossButton", "boss", "More", QT_TRANSLATE_NOOP("TabletMenu", "Screw Boss")},
    {"snapFitButton", "snap-fit", "More"},
    {"lipButton", "lip", "More", QT_TRANSLATE_NOOP("TabletMenu", "Lip and Groove")},
    {"restButton", "rest", "More"},
    {"moldedPartButton", "molded-part", "More"},
    {"glueJointButton", "glue-joint", "More"},
    {"moldedElementButton", "molded-element", "More"},
    {"compositeButton", "composite-layup", "More"},
    {"plyPatternsButton", "ply-patterns", "More"},
    {"sketch3dButton", "sketch-3d", "More"},
    {"helixCurveButton", "helix-curve", "More", QT_TRANSLATE_NOOP("TabletMenu", "Helical Curve")},
    {"projectSurfaceButton", "project-surface", "More", QT_TRANSLATE_NOOP("TabletMenu", "Project to Surface")},
    {"intersectionCurveButton", "intersection-curve", "More", QT_TRANSLATE_NOOP("TabletMenu", "Intersection Curve")},
    {"bridgeCurveButton", "bridge-curve", "More", QT_TRANSLATE_NOOP("TabletMenu", "Bridge Curve")},
    {"plasticRuleButton", "plastic-rule", "More"},
    {"patchButton", "boundary-patch", "More"},
    {"loftSurfaceButton", "loft-surface", "More"},
    {"extendButton", "extend-surface", "More", QT_TRANSLATE_NOOP("TabletMenu", "Extend Surface")},
    {"trimButton", "trim-surface", "More", QT_TRANSLATE_NOOP("TabletMenu", "Trim Surface")},
    {"stitchButton", "stitch", "More"},
    {"untrimButton", "untrim", "More"},
    {"unstitchButton", "unstitch", "More"},
    {"reverseNormalButton", "reverse-normal", "More"},
    {"offsetSurfaceButton", "offset-surface", "More", QT_TRANSLATE_NOOP("TabletMenu", "Offset Surface")},
    {"ruledSurfaceButton", "ruled-surface", "More", QT_TRANSLATE_NOOP("TabletMenu", "Ruled Surface")},
    {"replaceFaceButton", "replace-face", "More"},
    {"blendSurfaceButton", "blend-surface", "More", QT_TRANSLATE_NOOP("TabletMenu", "Blend Surface")},
    {"matchSurfaceButton", "match-surface", "More", QT_TRANSLATE_NOOP("TabletMenu", "Match Surface")},
    {"controlPointsButton", "control-points", "More"},
    {"healButton", "heal-surfaces", "More", QT_TRANSLATE_NOOP("TabletMenu", "Heal Surfaces")},
    {"thickenButton", "thicken", "More"},
    {"meshButton", "mesh", "More"},
    {"exportDrawingButton", "export-pdf", "More", QT_TRANSLATE_NOOP("TabletMenu", "Export Drawing PDF")},
    {"exportDrawingDxfButton", "export-drawing-dxf", "More", QT_TRANSLATE_NOOP("TabletMenu", "Export Drawing DXF")},
    {"exportDrawingDwgButton", "export-drawing-dwg", "More", QT_TRANSLATE_NOOP("TabletMenu", "Export Drawing DWG")},
    {"measureButton", "measure", "More"},
    {"orthographicButton", "orthographic", "More"},
    {"perspectiveButton", "perspective", "More"},
    {"perspectiveOrthoFacesButton", "", nullptr}, // Depends on the desktop's view cube
    {"viewCubeButton", "", nullptr},
    {"previousViewButton", "previous-view", "More", QT_TRANSLATE_NOOP("TabletMenu", "Previous View")},
    {"validateButton", "validate", "More"},
    {"storyboardButton", "storyboard", "More"},
    {"mbomButton", "process-plan", "More"},
    {"exportHtmlButton", "export-html", "More"},
    {"exportPdfButton", "export-pdf", "More"},
    {"deriveButton", "derive", "Insert"},
    {"partFromDrawingButton", "part-from-drawing", "Insert", QT_TRANSLATE_NOOP("TabletMenu", "Part from Drawing")},
    {"createPartButton", "create-part", "Insert", QT_TRANSLATE_NOOP("TabletMenu", "New Part in Assembly")},
    {"editInPlaceButton", "edit-in-place", "More"},
    {"makePartButton", "make-part", "More"},
    {"makeComponentsButton", "make-components", "More"},
    {"saveFeatureButton", "save-feature", "More"},
    {"insertFeatureButton", "insert-feature", "More"},
    {"surroundingsButton", "show-assembly", "More"},
    {"copyWithJointsButton", "copy-with-joints", "More"},
    {"asBuiltJointButton", "as-built-joint", "More"},
    {"rigidGroupButton", "rigid-group", "More"},
    {"jointOriginButton", "joint-origin", "More"},
    {"contactSetButton", "contact-set", "More"},
    {"fastenerStackButton", "fastener-stack", "Insert"},
    {"modelSizeButton", "model-size", "More", QT_TRANSLATE_NOOP("TabletMenu", "Size on the Model")},
    {"modelNoteButton", "model-note", "More", QT_TRANSLATE_NOOP("TabletMenu", "Note on the Model")},
    {"modelDatumButton", "model-datum", "More", QT_TRANSLATE_NOOP("TabletMenu", "Datum on the Model")},
    {"modelToleranceButton", "model-tolerance", "More"},
    {"modelSurfaceButton", "model-surface", "More"},
    {"modelWeldButton", "model-weld", "More"},
    {"checkAnnotationsButton", "annotation-check", "More", QT_TRANSLATE_NOOP("TabletMenu", "Check Annotations")},
    {"stackUpButton", "stack-up", "More"},
    {"annotationSettingsButton", "annotation-settings", "More", QT_TRANSLATE_NOOP("TabletMenu", "Annotation Settings")},
    {"showAnnotationsButton", "annotations-show", "More", QT_TRANSLATE_NOOP("TabletMenu", "Show or Hide Annotations")},
    {"documentSettingsButton", "document-settings", "More"},
    {"configurationsButton", "configurations", "More"},
    {"rulesButton", "rules", "More"},
    {"formsButton", "forms", "More"},
    {"scriptsButton", "script", "More"},
    {"assistantButton", "assistant", "More"},
    {"voiceButton", "voice", "More"},
    {"objectVisibilityButton", "object-visibility", "More"},
    {"isolateButton", "isolate", "More"},
    {"hideBodyButton", "hide", "More", QT_TRANSLATE_NOOP("TabletMenu", "Hide Body")},
    {"showAllButton", "show", "More", QT_TRANSLATE_NOOP("TabletMenu", "Show All Bodies")},
    {"partColorsButton", "part-colors", "More"},
    {"visualStyleButton", "shaded-edges", "More"},
    {"shadowsButton", "shadows", "More"},
    {"groundPlaneButton", "ground-plane", "More"},
    {"reflectionsButton", "reflections", "More"},
    {"savePresentationButton", "new-presentation", "More"},
    {"openModelButton", "open-part", "More", QT_TRANSLATE_NOOP("TabletMenu", "Open Model of Presentation")},
    {"updatePresentationButton", "update-parts", "More", QT_TRANSLATE_NOOP("TabletMenu", "Update Presentation")},
    {"presentationExplodeButton", "explode", "More", QT_TRANSLATE_NOOP("TabletMenu", "Explode Presentation")},
    {"newViewButton", "new-view", "More", QT_TRANSLATE_NOOP("TabletMenu", "New Presentation View")},
    {"saveViewCameraButton", "save-view", "More", QT_TRANSLATE_NOOP("TabletMenu", "Save Camera of View")},
    {"animationButton", "animation", "More"},
    // The same as Measure
    {"toolsMeasureButton", "", nullptr},
    // Mouse, keys, ribbon and windows of the desktop
    {"optionsButton", "", nullptr},
    {"customizeButton", "", nullptr},
    {"sideBySideButton", "", nullptr},
    {"stackWindowsButton", "", nullptr},
    // The page of the vault is part of the desktop.
    {"pdmConnectButton", "", nullptr},
    {"pdmUsersButton", "", nullptr},
    {"pdmServerInfoButton", "", nullptr},
    {"pdmAddDocumentButton", "", nullptr},
    {"pdmAddFilesButton", "", nullptr},
    {"pdmNewFolderButton", "", nullptr},
    {"pdmCheckOutButton", "", nullptr},
    {"pdmCheckInButton", "", nullptr},
    {"pdmUndoCheckOutButton", "", nullptr},
    {"pdmGetLatestButton", "", nullptr},
    {"pdmGetVersionButton", "", nullptr},
    {"pdmOpenButton", "", nullptr},
    {"pdmPlaceButton", "", nullptr},
    {"pdmReleaseButton", "", nullptr},
    {"pdmNewRevisionButton", "", nullptr},
    {"pdmToReviewButton", "", nullptr},
    {"pdmToWorkButton", "", nullptr},
    {"pdmObsoleteButton", "", nullptr},
    {"pdmRenameButton", "", nullptr},
    {"pdmMoveButton", "", nullptr},
    {"pdmRefreshButton", "", nullptr},
    {"pdmDeleteButton", "", nullptr},
    {"pdmRestoreButton", "", nullptr},
    {"pdmRollBackButton", "", nullptr},
    // These color the 3D view of the desktop. The tablet has a view of its own.
    {"draftAnalysisButton", "", nullptr},
    {"wallThicknessButton", "", nullptr},
    {"zebraButton", "", nullptr},
    {"smoothnessButton", "", nullptr},
    {"curvatureButton", "", nullptr},
    {"combButton", "", nullptr},
    {"reflectionButton", "", nullptr},
    // These stand around an open drawing.
    {"baseViewsButton", "", nullptr},
    {"projectedViewButton", "", nullptr},
    {"auxiliaryViewButton", "", nullptr},
    {"drawingSectionButton", "", nullptr},
    {"detailViewButton", "", nullptr},
    {"drawingDimensionButton", "", nullptr},
    {"drawingTextButton", "", nullptr},
    {"leaderTextButton", "", nullptr},
    {"breakViewButton", "", nullptr},
    {"breakOutButton", "", nullptr},
    {"sliceViewButton", "", nullptr},
    {"cropViewButton", "", nullptr},
    {"overlayViewButton", "", nullptr},
    {"draftViewButton", "", nullptr},
    {"autoCentersButton", "", nullptr},
    {"retrieveDimensionsButton", "", nullptr},
    {"holeNoteButton", "", nullptr},
    {"chamferNoteButton", "", nullptr},
    {"bendNoteButton", "", nullptr},
    {"punchNoteButton", "", nullptr},
    {"ownSymbolButton", "", nullptr},
    {"magneticLineButton", "", nullptr},
    {"versionsTableButton", "", nullptr},
    {"drawingStylesButton", "", nullptr},
    {"drawingLayersButton", "", nullptr},
    {"surfaceTextureButton", "", nullptr},
    {"geometricToleranceButton", "", nullptr},
    {"datumButton", "", nullptr},
    {"weldSymbolButton", "", nullptr},
    {"balloonButton", "", nullptr},
    {"partsListButton", "", nullptr},
    {"holeTableButton", "", nullptr},
    {"weldTableButton", "", nullptr},
    {"revisionTableButton", "", nullptr},
    {"flatViewButton", "", nullptr},
    {"baselineDimensionButton", "", nullptr},
    {"chainDimensionButton", "", nullptr},
    {"ordinateDimensionButton", "", nullptr},
    {"autoDimensionButton", "", nullptr},
    {"arrangeDimensionsButton", "", nullptr},
    {"centerMarkButton", "", nullptr},
    {"centerLineButton", "", nullptr},
    {"holeCircleButton", "", nullptr},
    {"autoBalloonButton", "", nullptr},
    {"alignBalloonsButton", "", nullptr},
    {"sheetLineButton", "", nullptr},
    {"sheetRectangleButton", "", nullptr},
    {"sheetCircleButton", "", nullptr},
    {"sheetArcButton", "", nullptr},
    {"insertPictureButton", "", nullptr},
    {"bendTableButton", "", nullptr},
    {"customTableButton", "", nullptr},
    {"revisionCloudButton", "", nullptr},
    {"revisionMarkButton", "", nullptr},
    {"printDrawingsButton", "", nullptr},
    {"harnessSheetButton", "", nullptr},
    {"newSheetButton", "", nullptr},
    {"sheetSetupButton", "", nullptr},
    // These are around the picture. The tablet opens it beside Visualize.
    {"renderMaterialsButton", "", nullptr},
    {"renderLightingButton", "", nullptr},
    {"renderPhotoButton", "", nullptr},
    {"renderBackgroundButton", "", nullptr},
    {"renderCameraButton", "", nullptr},
    {"renderPictureButton", "", nullptr},
    {"meshToSolidButton", "mesh-to-solid", "Tools", QT_TRANSLATE_NOOP("TabletMenu", "Convert to Solid")},
    {"solidToMeshButton", "solid-to-mesh", "Tools"},
    {"meshCombineButton", "mesh-combine", "More", QT_TRANSLATE_NOOP("TabletMenu", "Combine Meshes")},
    {"meshCutButton", "mesh-cut", "More", QT_TRANSLATE_NOOP("TabletMenu", "Cut Mesh")},
    {"meshShellButton", "mesh-shell", "More", QT_TRANSLATE_NOOP("TabletMenu", "Shell Mesh")},
    {"meshSmoothButton", "mesh-smooth", "More", QT_TRANSLATE_NOOP("TabletMenu", "Smooth Mesh")},
    {"meshRemeshButton", "mesh-even", "More"},
    {"meshReduceButton", "mesh-reduce", "More", QT_TRANSLATE_NOOP("TabletMenu", "Reduce Mesh")},
    {"meshRepairButton", "mesh-repair", "More", QT_TRANSLATE_NOOP("TabletMenu", "Repair Mesh")},
    // These need clicks on places of the mesh, which the tablet view cannot take yet.
    {"meshFillButton", "", nullptr},
    {"meshBridgeButton", "", nullptr},
    {"meshTextureButton", "", nullptr},
    {"importButton", "", nullptr},
    {"openKicadBoardButton", "", nullptr},
    {"newPlcButton", "plc", "More", QT_TRANSLATE_NOOP("TabletMenu", "New PLC")},
    {"deviceContentsButton", "device-contents", "More"},
    {"simulateCircuitButton", "simulate-circuit", "More"},
    {"wiringButton", "wiring", "More"},
    {"newDroneButton", "aircraft-new-drone", "More", QT_TRANSLATE_NOOP("TabletMenu", "New Drone")},
    {"newAirplaneButton", "aircraft-new-airplane", "More", QT_TRANSLATE_NOOP("TabletMenu", "New Airplane")},
    {"openAircraftButton", "aircraft-open", "More", QT_TRANSLATE_NOOP("TabletMenu", "Open Aircraft Design")},
    {"aircraftDataButton", "aircraft-data", "More", QT_TRANSLATE_NOOP("TabletMenu", "Aircraft Data")},
    {"analyzeAircraftButton", "aircraft-analyze", "More", QT_TRANSLATE_NOOP("TabletMenu", "Analyze Aircraft")},
    {"flyAircraftButton", "", nullptr}, // Plays in the 3D view of the desktop
    {"exportButton", "", nullptr},
    {"openTemplateButton", "", nullptr},
    {"saveTemplateButton", "", nullptr},
    {"titleBlockButton", "", nullptr},
    // The tablet cannot show loads and results on the model yet.
    {"newStudyButton", "", nullptr},
    {"editStudyButton", "", nullptr},
    {"copyStudyButton", "", nullptr},
    {"deleteStudyButton", "", nullptr},
    {"studyMaterialButton", "", nullptr},
    {"studyPrintingButton", "", nullptr},
    {"printDirectionButton", "", nullptr},
    {"reinforceButton", "", nullptr},
    {"slicerFileButton", "", nullptr},
    {"fixedSupportButton", "", nullptr},
    {"frictionlessSupportButton", "", nullptr},
    {"pinSupportButton", "", nullptr},
    {"displacementSupportButton", "", nullptr},
    {"forceLoadButton", "", nullptr},
    {"pressureLoadButton", "", nullptr},
    {"bearingLoadButton", "", nullptr},
    {"momentLoadButton", "", nullptr},
    {"gravityLoadButton", "", nullptr},
    {"spinLoadButton", "", nullptr},
    {"warmingLoadButton", "", nullptr},
    {"temperatureLoadButton", "", nullptr},
    {"heatFlowLoadButton", "", nullptr},
    {"convectionLoadButton", "", nullptr},
    {"heatSourceLoadButton", "", nullptr},
    {"heatSpotLoadButton", "", nullptr},
    {"windButton", "", nullptr},
    {"flowSpeedButton", "", nullptr},
    {"flowVolumeButton", "", nullptr},
    {"flowPressureButton", "", nullptr},
    {"fluidButton", "", nullptr},
    {"meshSettingsButton", "", nullptr},
    {"localSizeButton", "", nullptr},
    {"solveButton", "", nullptr},
    {"showResultsButton", "", nullptr},
    {"animateButton", "", nullptr},
    {"extremesButton", "", nullptr},
    {"meshLinesButton", "", nullptr},
    {"reportButton", "", nullptr},
    {"startSketchButton", "", nullptr},
    {"sheetSketchButton", "", nullptr},
    {"boxButton", "", nullptr},
    {"cylinderButton", "", nullptr},
    {"filletButton", "", nullptr},
    {"chamferButton", "", nullptr},
    {"shellButton", "", nullptr},
    {"deleteFaceButton", "", nullptr},
    {"exportStlButton", "", nullptr},
    {"undoButton", "", nullptr},
    {"redoButton", "", nullptr},
    {"fitButton", "", nullptr},
    {"shadedEdgesButton", "", nullptr},
    {"wireframeButton", "", nullptr},
    {"appearanceButton", "", nullptr},
    {"shortcutsButton", "", nullptr},
    {"spaceMouseButton", "", nullptr},
    {"shadedButton", "", nullptr},
    {"homeButton", "", nullptr},
    {"lookAtButton", "", nullptr},
    {"directEditButton", "", nullptr},
    {"exportStepButton", "", nullptr},
    {"zoomWindowButton", "", nullptr},
    {"reverseZoomButton", "", nullptr},
    {"lightThemeButton", "", nullptr},
    {"darkThemeButton", "", nullptr},
};

QString Tr(const char* text) {
    return QCoreApplication::translate("TabletMenu", text);
}

const Place* PlaceOf(const std::string& command) {
    const auto it = std::find_if(std::begin(kPlaces), std::end(kPlaces),
                                 [&](const Place& place) { return place.command == command; });
    return it == std::end(kPlaces) ? nullptr : it;
}

QVariantMap Group(const QString& title, const QVariantList& commands) {
    return {{QStringLiteral("title"), title}, {QStringLiteral("commands"), commands}};
}

} // namespace

QVariantMap MenuEntry(const QString& id, const QString& label, const QString& icon) {
    return {{QStringLiteral("id"), id}, {QStringLiteral("label"), label}, {QStringLiteral("icon"), icon}};
}

QVariantList MenuGroups(const QString& menu, const std::vector<shell::HostCommand>& desktop) {
    QVariantList groups;
    if (menu == QLatin1String("Sketch") && !desktop.empty()) {
        groups << Group(Tr("New sketch on"),
                        {MenuEntry(QStringLiteral("sketch:2"), Tr("Top plane (XY)"), QStringLiteral("plane-xy")),
                         MenuEntry(QStringLiteral("sketch:1"), Tr("Front plane (XZ)"), QStringLiteral("plane-xz")),
                         MenuEntry(QStringLiteral("sketch:0"), Tr("Side plane (YZ)"), QStringLiteral("plane-yz")),
                         MenuEntry(QStringLiteral("sketch.on_face"), Tr("Face or work plane"), QStringLiteral("face"))});
    } else if (menu == QLatin1String("Insert")) {
        groups << Group(Tr("Bodies"),
                        {MenuEntry(QStringLiteral("add:box"), Tr("Box"), QStringLiteral("box")),
                         MenuEntry(QStringLiteral("add:cylinder"), Tr("Cylinder"), QStringLiteral("cylinder")),
                         MenuEntry(QStringLiteral("add:sphere"), Tr("Sphere"), QStringLiteral("sphere"))});
    }

    // One group for each ribbon tab, in the order of the ribbon
    QStringList tabs;
    QList<QVariantList> commands;
    for (const auto& command : desktop) {
        const Place* place = PlaceOf(command.name);
        if (place && !place->menu) {
            continue;
        }
        if (menu != QLatin1String(place ? place->menu : "More")) {
            continue;
        }
        const QString tab = QString::fromStdString(command.group);
        if (!tabs.contains(tab)) {
            tabs << tab;
            commands.emplace_back();
        }
        commands[tabs.indexOf(tab)] << MenuEntry(QString::fromStdString(command.name),
                                                 place && place->label ? Tr(place->label)
                                                                       : QString::fromStdString(command.label),
                                                 QLatin1String(place ? place->icon : "feature"));
    }
    for (qsizetype i = 0; i < tabs.size(); ++i) {
        groups << Group(tabs[i], commands[i]);
    }
    return groups;
}

QVariantList AllMenuEntries(const std::vector<shell::HostCommand>& desktop) {
    QVariantList out;
    for (const char* menu : {"Sketch", "Insert", "Construct", "Transform", "Tools", "More"}) {
        for (const auto& group : MenuGroups(QLatin1String(menu), desktop)) {
            const QString title = group.toMap().value(QStringLiteral("title")).toString();
            for (const auto& command : group.toMap().value(QStringLiteral("commands")).toList()) {
                auto entry = command.toMap();
                entry[QStringLiteral("group")] = title;
                if (QLatin1String(menu) == QLatin1String("Sketch")) {
                    entry[QStringLiteral("label")] =
                        Tr("Sketch: %1").arg(entry.value(QStringLiteral("label")).toString());
                }
                out << entry;
            }
        }
    }
    return out;
}

} // namespace spark3d::ui::tablet
