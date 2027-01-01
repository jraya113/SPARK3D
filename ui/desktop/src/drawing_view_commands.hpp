#pragma once

#include "spark3d/drawing/drawing.hpp"

#include <QObject>

#include <cstddef>
#include <vector>

class QMenu;
class QPoint;

namespace spark3d::ui::desktop {

class DesktopWorkspace;
struct OverlayChoice;

/// The panels and menus for the views on a sheet.
class DrawingViewCommands final : public QObject {
    Q_OBJECT

public:
    explicit DrawingViewCommands(DesktopWorkspace& workspace)
        : workspace_(workspace) {}

    void OnBaseView();
    void EditDrawingView(int id);
    /// Asks how deep a break-out of a view goes. An index past the last one adds it.
    void EditBreakOut(int viewId, std::size_t index, drawing::BreakOut breakOut);
    /// A view without a model, to draw in.
    void OnDraftView();
    /// What an overlay can move in the model with this drawing::Source.
    [[nodiscard]] std::vector<OverlayChoice> OverlayChoices(int source = 0) const;
    void OnOverlayView(int id);
    void OnAutoCenters();
    void OnFlatView();
    /// While a section or a detail view is being made.
    void ShowDrawingToolMenu(const QPoint& at);
    void ShowDrawingMenu(const QPoint& at);

private:
    friend class ViewEditing; // The panel of a view of a drawing
    friend class BaseViewPanel; // The panel of a base view
    /// What a view shows, and whether it stays beside its parent
    void AddViewSwitches(QMenu& menu, int id, const drawing::View* view, bool isFolded);
    void OnFreeView(int id, bool isFree);

    DesktopWorkspace& workspace_;
};

} // namespace spark3d::ui::desktop
