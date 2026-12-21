#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/ui/desktop/spacemouse_controller.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#ifdef SPARK3D_HAS_SKETCH
#include "spark3d/sketch/parametric_sketch.hpp"
#endif

#include <QMainWindow>

class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QTabWidget;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace spark3d::ui::desktop {

class ViewCubeWidget;
class MarkingMenuWidget;

/// Autodesk Inventor-style Qt 6 desktop workspace:
/// - Tabbed Ribbon toolbar (3D Model, Sketch, Inspect, Simulate, Presentation)
/// - Left-side collapsible Model Browser tree
/// - Top-right ViewCube navigation widget
/// - Right-side dockable Property Panel
class DesktopWorkspace : public QMainWindow {
    Q_OBJECT

public:
    explicit DesktopWorkspace(document::ICommandSession& session, QWidget* parent = nullptr);

    /// Moves the shared ViewportWidget into this workspace without recreating it.
    void AttachViewport(viewport::ViewportWidget* viewport);
    void RefreshFromDocument();

signals:
    void StatusMessage(const QString& message);
    void DocumentMutated();
    void ModeSwitchRequested();

private:
    void BuildQuickAccessToolbar();
    void BuildRibbon();
    void EnterContextualSketchTab();
    void ExitContextualSketchTab();
    void ExecuteRegistryCommand(const QString& commandId);
    void BuildModelBrowser();
    void BuildPropertyPanel();
    void ApplyInventorStyle();
    void PopulatePropertiesForSelection(const viewport::SelectionInfo& sel);
    void PositionViewCube();

    void OnAddBox();
    void OnAddCylinder();
    void OnNewPart();
    void OnNewAssembly();
    void OnNewDrawing();
    void OnNewPresentation();
    void OnMaterialChanged(int index);
    void OnAppearanceChanged(int index);
    void SelectRibbonTabByName(const QString& tabTitle);
    void OnHoleWizard();
    void OnShellSelected();
    void OnDeleteFaceHeal();
    void OnShowParameterTable();
    void OnPushPullSelected();
    void OnFilletSelected();
    void OnChamferSelected();
    void OnUndo();
    void OnRedo();
    void OnToggleSimulationPreview();
    void OnShowStoryboard();
    void OnShowMbomBop();
    void OnShowSpaceMouseSettings();
    void RegisterSpaceMouseRawInput();
    void DispatchSpaceMouseCommand(const QString& commandId);
    void OnPublishHtml();
    void OnPublishPdf();
    void OnStartFaceSketch();
    void OnProjectGeometry();
    void OnToggleConstruction(bool checked);
    void OnAddRectSketchPattern();
    void OnAddCircularSketchPattern();
    void UpdateSketchDofStatus();
    void OnBrowserItemClicked(QTreeWidgetItem* item, int column);

protected:
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    document::ICommandSession& session_;
    viewport::ViewportWidget* viewport_ = nullptr;
    QWidget* viewportHost_ = nullptr;
    QVBoxLayout* viewportLayout_ = nullptr;
    ViewCubeWidget* viewCube_ = nullptr;
    QWidget* navBar_ = nullptr;
    MarkingMenuWidget* markingMenu_ = nullptr;
    QWidget* contextualSketchTab_ = nullptr;
    int contextualSketchTabIndex_ = -1;
    bool inContextualSketch_ = false;

    QTabWidget* ribbon_ = nullptr;
    QTreeWidget* modelBrowser_ = nullptr;
    QToolButton* activeDocTab_ = nullptr;
    QComboBox* materialCombo_ = nullptr;
    QComboBox* appearanceCombo_ = nullptr;
    QString activeMaterialName_ = QStringLiteral("Generic");
    double activeMaterialDensityKgM3_ = 1000.0;
    QString activeAppearanceId_ = QStringLiteral("default");
    int docCounter_ = 1;
    QLabel* selectionLabel_ = nullptr;
    QLabel* metricsLabel_ = nullptr;
    QLabel* errorLabel_ = nullptr;
    QDoubleSpinBox* offsetSpin_ = nullptr;
    QDoubleSpinBox* filletSpin_ = nullptr;
    QDoubleSpinBox* chamferSpin_ = nullptr;
    QLabel* dofStatusLabel_ = nullptr;
    bool constructionMode_ = false;
    bool simulationShown_ = false;
    bool spaceMouseRegistered_ = false;
    SpaceMouseController spaceMouse_;
#ifdef SPARK3D_HAS_SKETCH
    sketch::FaceSketch activeSketch_;
#endif
};

} // namespace spark3d::ui::desktop
