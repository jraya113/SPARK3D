#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "render_canvas.hpp"
#include "render_building.hpp"
#include "render_page.hpp"
#include "ribbon_builder.hpp"
#include "view_cube_controller.hpp"
#include "spark3d/ui/desktop/view_cube_widget.hpp"
#ifdef SPARK3D_HAS_BUILDINGS
#include "building_controller.hpp"
#endif

#include <QFrame>
#include <QTabWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace spark3d::ui::desktop {

using Panel = RenderPage::Panel;

void DesktopWorkspace::BuildRenderTab() {
    const auto command = [this](const char* name, const QString& text, const char* icon, const QString& tip, Panel panel) {
        return MakeLargeButton(this, {QString::fromLatin1(name), text, QString::fromLatin1(icon),
                                      [this, panel]() { OpenRenderPanel(static_cast<int>(panel)); }, tip});
    };
    auto* materials = command("renderMaterialsButton", tr("Materials"), "render-materials",
                              tr("Gives each part, body or face the look of a real material"), Panel::Materials);
    auto* lighting = command("renderLightingButton", tr("Lighting"), "render-lighting",
                             tr("Chooses the lights: studios, sun and sky, or a photo"), Panel::Lighting);
    auto* photo = MakeLargeButton(this, {QStringLiteral("renderPhotoButton"), tr("Open\nSurroundings"), QStringLiteral("render-surroundings"),
                                         [this]() {
                                             OpenRenderPanel(static_cast<int>(Panel::Lighting));
                                             renderPage_->OpenPhoto();
                                         },
                                         tr("Lights the model with a photo of a real place")});
    auto* background = command("renderBackgroundButton", tr("Background"), "render-background",
                               tr("Sets the floor and what is behind the model"), Panel::Background);
    auto* camera = command("renderCameraButton", tr("Camera"), "render-camera",
                           tr("Sets the view angle, depth blur, exposure and colors"), Panel::Camera);
    auto* save = command("renderPictureButton", tr("Save\nPicture"), "render-picture",
                         tr("Makes the finished picture and saves it as PNG or JPG"), Panel::Picture);
    renderTabIndex_ = ribbon_->addTab(MakeRibbonTab(ribbon_, {{tr("Look"), {materials}, true},
                                                              {tr("Scene"), {lighting, photo, background}},
                                                              {tr("Camera"), {camera}},
                                                              {tr("Output"), {save}, true}}),
                                      tr("Render"));
}

void DesktopWorkspace::OpenRenderPanel(int panel) {
    ribbon_->setCurrentIndex(renderTabIndex_);
    ShowRender(true);
    renderPage_->ShowPanel(static_cast<Panel>(panel));
}

void DesktopWorkspace::ShowRender(bool show) {
    if (show == renderShown_) {
        return;
    }
    if (auto* panel = ParameterDialog::Current()) {
        panel->reject();
    }
    if (show && !renderPage_) {
        renderPage_ = new RenderPage(session_, viewportHost_);
        renderPage_->NameBodies([this](const std::string& id) { return NameOfPart(id); });
        renderPage_->Reset(*render_);
        viewportLayout_->addWidget(renderPage_);
        connect(renderPage_, &RenderPage::Message, this, &DesktopWorkspace::StatusMessage);
        connect(renderPage_, &RenderPage::Refused, this, &DesktopWorkspace::Refuse);
        connect(renderPage_, &RenderPage::SettingsChanged, this, [this]() {
            ClearError();
            render_ = std::make_shared<const RenderSettings>(renderPage_->Settings());
            UpdateDocumentTitle();
        });
        connect(renderPage_, &RenderPage::Changed, this, [this](shell::RenderChange what) {
            if (renderShown_) {
                emit RenderChanged(what);
            }
        });
        renderPage_->UseByTouch(byTouch_);
    }
    renderShown_ = show;
    const bool hasViewport = viewport_ && viewport_->parentWidget() == viewportHost_;
    viewCube_->ShowViewCube();
    navBar_->setVisible(!show);
    miniToolbar_->hide();
    for (auto* action : modelShortcuts_) {
        action->setEnabled(!show && !inSketch_);
    }
    if (show) {
        if (hasViewport) {
            viewport_->hide();
        }
        if (viewport_ && viewport_->HasFramedCamera()) { // Also while the tablet has it
            renderPage_->TakeCamera(viewport_->CaptureCameraState());
        }
        renderPage_->show();
        viewportHost_->setFocusProxy(&renderPage_->Canvas());
        RefreshRender();
        renderPage_->SetActive(true);
        renderPage_->Canvas().setFocus();
    } else {
        renderPage_->SetActive(false);
        renderPage_->hide();
        if (hasViewport) {
            viewport_->show();
            viewportHost_->setFocusProxy(viewport_);
        }
        if (viewport_ && (renderPage_->HasBuilding() || !session_.ListBodies().empty())) {
            viewport_->RestoreCameraState(renderPage_->Canvas().Camera());
        }
    }
    PositionOverlays();
    emit RenderChanged(shell::RenderChange::State);
}

void DesktopWorkspace::RefreshRender() {
    if (renderShown_) {
#ifdef SPARK3D_HAS_BUILDINGS
        if (auto* building = BuildingController::Of(*this)) {
            renderPage_->ShowBuilding(building->ForPictures());
        }
#endif
        if (renderPage_->HasBuilding() && *render_ == RenderSettings{} && renderPage_->Settings() == RenderSettings{}) {
            renderPage_->Reset(BuildingRenderSettings()); // The studio for small parts does not suit a house.
            if (viewport_ && viewport_->HasFramedCamera()) {
                renderPage_->TakeCamera(viewport_->CaptureCameraState());
            }
        }
        renderPage_->SyncDocument(activeAppearanceId_.toStdString());
    }
}

void DesktopWorkspace::ResetRender(const RenderSettings& settings) {
    render_ = std::make_shared<const RenderSettings>(settings);
    if (renderPage_) {
        renderPage_->Reset(settings);
    }
}

} // namespace spark3d::ui::desktop
