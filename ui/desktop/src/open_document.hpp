#pragma once

#include "document_window.hpp"
#include "drawing_canvas.hpp"
#include "drawing_file_models.hpp"
#include "drawing_panel.hpp"
#include "material_catalog.hpp"
#include "render_settings.hpp"
#include "view_cube_controller.hpp"

#ifdef SPARK3D_HAS_SIMULATION
#include "simulation.hpp"
#endif

#include "spark3d/document/component.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

class QAction;
class QToolButton;

namespace spark3d::ui::desktop {

/// An open document with its tab. What it holds is set aside while another one is shown.
struct DesktopWorkspace::OpenDocument {
    QToolButton* tab = nullptr;
    QToolButton* close = nullptr;
    QAction* place = nullptr; // Of the tab in the toolbar, with its cross
    bool isModified = false;      // While it is set aside
    bool hasOldParts = false;     // Files of its parts can have changed since it was set aside

    // Exchanged with the members of the workspace that have the same names. Empty while it is shown.
    std::unique_ptr<document::SetAsideDocument> content;
    std::optional<std::map<QString, bool>> openRows; // Of the model browser
    ExplodedView exploded;
    QString savedExploded;
    std::optional<Presentation> presentation;
    bool isRecovered = false;
    bool isReplaceable = true;
    QString recoveryKey;
    QStringList returnTo;
    std::shared_ptr<const Surroundings> surroundings;
    DocumentView documentView;
    DocumentView savedDocumentView;
    std::optional<ViewCenter> viewLock;
    std::string lastSketchId;
    int selectedAnnotation = 0;
#ifdef SPARK3D_HAS_SIMULATION
    Simulation::Content simulation;
#endif
    std::string unusedSimulation;
    drawing::DrawingEditor drawing;
    std::uint64_t savedDrawingId = 0;
    bool drawingStarted = false;
    std::optional<DrawingCanvas::Look> sheetLook; // For the time that another document is shown
    std::shared_ptr<DrawingFile> drawingFile;
    std::optional<electronics::Device> device;
    std::string boardRecord;
    std::string circuitSetup;
    std::string savedCircuitSetup;
    std::string wiring;
    std::string savedWiring;
    std::string aircraftData;
    std::string savedAircraftData;
    std::shared_ptr<const RenderSettings> render = std::make_shared<const RenderSettings>();
    std::shared_ptr<const RenderSettings> savedRender = render;
    std::string rocketSetup;
    std::string savedRocketSetup;
    materials::Material material = *materials::Find("Generic");
    std::optional<materials::Material> documentMaterial;
    std::vector<materials::Material> materialsInFile;
    bool showsCenterOfMass = false;
    std::set<std::string> hiddenBodies;
    std::pair<int, std::set<std::string>> takenView;
    std::set<int> openEnvironments;
    bool isAssembly = false;
    bool partColors = false;
    QString appearanceId = QStringLiteral("default");
    materials::Material savedMaterial = material;
    QString savedAppearanceId = appearanceId;
    QString path;
    QString name;
    QString sheetPath;
    QString savedSheetPath;
    QByteArray sheetContent;
    std::set<std::string> sheetNames;
    std::uint64_t savedContentId = 0;
    viewport::ObjectVisibility objectVisibility;
    std::optional<viewport::CameraState> camera;
    std::optional<viewport::SectionView> section;
    DocumentPicture picture; // For the time that another document is worked on
};

} // namespace spark3d::ui::desktop
