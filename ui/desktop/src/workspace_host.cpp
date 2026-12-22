#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "parameter_dialog.hpp"
#ifdef SPARK3D_HAS_SKETCH
#include "sketch_canvas.hpp"
#endif

#include <QComboBox>
#include <QPainter>
#include <QSignalBlocker>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>

namespace spark3d::ui::desktop {

namespace {

template <typename Canvas>
void Paint(Canvas& canvas, QPainter& painter, int width, int height) {
    // Telling anyone that the page looks different, while it is being painted, would never end.
    const QSignalBlocker quiet(&canvas);
    canvas.PaintCopy(painter, {width, height});
}

} // namespace

std::vector<shell::HostCommand> DesktopWorkspace::Commands() const {
    std::vector<shell::HostCommand> out;
    for (int i = 0; i < ribbon_->count(); ++i) {
        if (i == sketchTabIndex_) {
            continue; // These only work while a sketch is open.
        }
        const QString tab = ribbon_->tabText(i);
        for (const auto* button : ribbon_->widget(i)->findChildren<QToolButton*>()) {
            const QString label = button->text().simplified();
            // The buttons that stand for a folded panel have no name.
            if (!label.isEmpty() && !button->objectName().isEmpty()) {
                out.push_back({button->objectName().toStdString(), label.toStdString(), tab.toStdString()});
            }
        }
    }
    return out;
}

bool DesktopWorkspace::RunCommand(const std::string& name) {
    const QString wanted = QString::fromStdString(name);
    for (int i = 0; i < ribbon_->count(); ++i) {
        for (auto* button : ribbon_->widget(i)->findChildren<QToolButton*>()) {
            if (button->objectName() == wanted) {
                const bool usable = button->isEnabledTo(ribbon_);
                button->click();
                return usable;
            }
        }
    }
    if (name.find('.') == std::string::npos) {
        return false;
    }
    ExecuteRegistryCommand(wanted);
    return true;
}

bool DesktopWorkspace::WantsPicks() const {
    return ParameterDialog::Current() != nullptr;
}

void DesktopWorkspace::EditStep(const std::string& featureId) {
    EditFeature(QString::fromStdString(featureId));
}

void DesktopWorkspace::DeleteStep(const std::string& featureId) {
    ParameterDialog::RunCommand(this, [this, id = QString::fromStdString(featureId)]() { DeleteFeature(id); });
}

void DesktopWorkspace::SuppressStep(const std::string& featureId) {
    ParameterDialog::RunCommand(this, [this, id = QString::fromStdString(featureId)]() { ToggleSuppressed(id); });
}

void DesktopWorkspace::MoveStep(const std::string& featureId, const std::string& beforeId) {
    ParameterDialog::RunCommand(this, [this, id = QString::fromStdString(featureId),
                                       before = QString::fromStdString(beforeId)]() { MoveInHistory(id, before); });
}

void DesktopWorkspace::SetAppearance(const std::string& presetId) {
    const QString id = QString::fromStdString(presetId);
    if (const int index = appearanceCombo_->findData(id); index >= 0) {
        appearanceCombo_->setCurrentIndex(index);
    }
    activeAppearanceId_ = id; // The list only has the usual ones for the chosen material.
    if (viewport_) {
        viewport_->ApplyAppearancePreset(presetId);
    }
    UpdateDocumentTitle();
    RefreshRender();
}

// --- The drawing sheet ---

shell::HostSheetState DesktopWorkspace::SheetState() const {
    if (!drawingShown_) {
        return {};
    }
    shell::HostSheetState state;
    state.open = true;
    for (const auto* button : drawingButtons_) {
        if (button->isChecked()) {
            state.tool = button->objectName().toStdString();
        }
    }
    state.hasSelection = drawingCanvas_->Selected() != 0;
    state.canUndo = drawing_.CanUndo();
    state.canRedo = drawing_.CanRedo();
    for (const auto& sheet : drawing_.Get().sheets) {
        state.sheets.push_back(sheet.name);
    }
    state.current = drawingCanvas_->SheetIndex();
    return state;
}

void DesktopWorkspace::OnSheet(shell::SheetAction action) {
    ParameterDialog::RunCommand(this, [this, action]() {
        if (action == shell::SheetAction::Open) {
            OnNewDrawing();
            return;
        }
        if (!drawingShown_) {
            return;
        }
        switch (action) {
        case shell::SheetAction::Open: break;
        case shell::SheetAction::Close: LeaveDrawing(); break;
        case shell::SheetAction::Select: drawingCanvas_->SetTool(DrawingCanvas::Tool::Select); break;
        case shell::SheetAction::Edit:
            if (const int id = drawingCanvas_->Selected(); id != 0) {
                OnEditDrawingItem(id);
            }
            break;
        case shell::SheetAction::Delete: drawingCanvas_->DeleteSelected(); break;
        }
    });
}

void DesktopWorkspace::ShowSheet(int index) {
    if (drawingShown_) {
        sheetTabs_->setCurrentIndex(index);
        emit SheetStateChanged();
    }
}

// --- The page under the fingers ---

void DesktopWorkspace::UseByTouch(bool on) {
    byTouch_ = on;
    PlaceSketchCanvas();
    PlaceDrawingCanvas();
}

void DesktopWorkspace::PaintPage(QPainter& painter, int width, int height) {
    if (width <= 0 || height <= 0) {
        return;
    }
    if (drawingShown_) {
        Paint(*drawingCanvas_, painter, width, height);
        return;
    }
#ifdef SPARK3D_HAS_SKETCH
    if (inSketch_) {
        Paint(*sketchCanvas_, painter, width, height);
    }
#endif
}

void DesktopWorkspace::TouchPage(shell::PageTouch touch, double x, double y) {
    const QPointF at(x, y);
    const auto pass = [&](auto& canvas) {
        switch (touch) {
        case shell::PageTouch::Tap: canvas.Tap(at); break;
        case shell::PageTouch::DoubleTap: canvas.DoubleTap(at); break;
        case shell::PageTouch::DragStart: canvas.DragStart(at); break;
        case shell::PageTouch::DragMove: canvas.DragMove(at); break;
        case shell::PageTouch::DragEnd: canvas.DragEnd(at); break;
        case shell::PageTouch::DragCancel: canvas.DragCancel(at); break;
        }
    };
    if (drawingShown_) {
        pass(*drawingCanvas_);
        return;
    }
#ifdef SPARK3D_HAS_SKETCH
    if (inSketch_) {
        pass(*sketchCanvas_);
        if (touch != shell::PageTouch::DragMove) {
            emit SketchStateChanged(); // The selection may be another one now.
        }
    }
#endif
}

void DesktopWorkspace::PanPage(double dx, double dy) {
    if (drawingShown_) {
        drawingCanvas_->PanBy({dx, dy});
        return;
    }
#ifdef SPARK3D_HAS_SKETCH
    if (inSketch_) {
        sketchCanvas_->PanBy({dx, dy});
    }
#endif
}

void DesktopWorkspace::ZoomPage(double x, double y, double factor) {
    if (drawingShown_) {
        drawingCanvas_->ZoomAt({x, y}, factor);
        return;
    }
#ifdef SPARK3D_HAS_SKETCH
    if (inSketch_) {
        sketchCanvas_->ZoomAt({x, y}, factor);
    }
#endif
}

} // namespace spark3d::ui::desktop
