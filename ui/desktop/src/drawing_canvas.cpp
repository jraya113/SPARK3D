#include "drawing_canvas.hpp"

#include "drawing_canvas_parts.hpp"
#include "spark3d/drawing/arrange.hpp"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>

#include <algorithm>
#include <cmath>
#include <functional>
#include <map>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using drawing::AnchorKind;
using drawing::Drawing;
using drawing::Sheet;
using drawing::View;
using drawing::ViewKind;
using kernel::Vec2;

namespace {

constexpr double kMargin = 18.0;     // Around the paper, in pixels

} // namespace

DrawingCanvas::DrawingCanvas(drawing::DrawingEditor& editor, QWidget* parent)
    : QWidget(parent),
      editor_(editor),
      model_(std::make_shared<drawing::Model>(std::vector<drawing::ModelBody>{})) {
    setObjectName(QStringLiteral("drawingCanvas"));
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(200, 150);

    progress_ = new QFrame(this);
    progress_->setObjectName(QStringLiteral("drawingProgress"));
    progress_->setFrameShape(QFrame::StyledPanel);
    progress_->setAutoFillBackground(true);
    progress_->setCursor(Qt::ArrowCursor);
    auto* row = new QHBoxLayout(progress_);
    row->setContentsMargins(12, 6, 8, 6);
    progressText_ = new QLabel(progress_);
    row->addWidget(progressText_);
    progressButton_ = new QPushButton(progress_);
    progressButton_->setObjectName(QStringLiteral("drawingProgressButton"));
    progressButton_->setFocusPolicy(Qt::NoFocus);
    row->addWidget(progressButton_);
    progress_->hide();
    connect(progressButton_, &QPushButton::clicked, this, [this]() {
        model_->IsStopped() ? model_->Continue() : model_->Stop();
        Compose();
    });
    connect(this, &DrawingCanvas::ViewFinished, this, &DrawingCanvas::Compose);
    Compose();
}

DrawingCanvas::~DrawingCanvas() {
    model_->OnFinished(nullptr);
}

const Sheet& DrawingCanvas::CurrentSheet() const {
    return editor_.Get().sheets[static_cast<std::size_t>(sheet_)];
}

void DrawingCanvas::SetModel(std::shared_ptr<const drawing::Model> model, drawing::DocumentInfo info) {
    model_->OnFinished(nullptr);
    model_ = std::move(model);
    info_ = std::move(info);
    // The call comes from another thread.
    model_->OnFinished([this]() { QMetaObject::invokeMethod(this, &DrawingCanvas::ViewFinished, Qt::QueuedConnection); });
    model_->Continue();
    ResetTool();
    AfterEdit();
}

void DrawingCanvas::ShowSheet(int index) {
    sheet_ = std::clamp(index, 0, static_cast<int>(editor_.Get().sheets.size()) - 1);
    selected_ = 0;
    ResetTool();
    AfterEdit();
    if (fitted_) {
        FitAll();
    }
}

void DrawingCanvas::Edit(const QString& name, const std::function<void(Drawing&, Sheet&)>& change) {
    preview_.reset();
    editor_.Change(name.toStdString(), [&](Drawing& drawing) {
        change(drawing, drawing.sheets[static_cast<std::size_t>(sheet_)]);
        for (auto& sheet : drawing.sheets) {
            for (auto& dimension : sheet.dimensions) {
                if (const View* view = drawing::FindView(std::as_const(sheet), dimension.view)) {
                    drawing::RememberPlaces(*model_->Geometry(sheet, *view), dimension.anchors); // Changes nothing while the view is pending
                }
            }
            for (auto& note : sheet.notes) {
                if (const View* view = drawing::FindView(std::as_const(sheet), note.view); view && !note.anchors.empty()) {
                    drawing::RememberPlaces(*model_->Geometry(sheet, *view), note.anchors);
                }
            }
            for (auto& center : sheet.centers) {
                if (const View* view = drawing::FindView(std::as_const(sheet), center.view)) {
                    drawing::RememberPlaces(*model_->Geometry(sheet, *view), center.anchors);
                }
            }
        }
    });
    AfterEdit();
}

void DrawingCanvas::AfterEdit() {
    const double width = graphics_.width;
    const double height = graphics_.height;
    sheet_ = std::clamp(sheet_, 0, static_cast<int>(editor_.Get().sheets.size()) - 1);
    const auto exists = [this](int id) { return drawing::HasItem(CurrentSheet(), id); };
    selected_ = exists(selected_) ? selected_ : 0;
    hovered_ = exists(hovered_) ? hovered_ : 0;
    if (toolView_ != 0 && !exists(toolView_)) {
        ResetTool();
    }
    Compose();
    if (fitted_ && (width != graphics_.width || height != graphics_.height)) {
        FitAll();
    }
    emit Changed();
}

void DrawingCanvas::SetPreview(std::optional<Drawing> preview) {
    preview_ = std::move(preview);
    Compose();
}

void DrawingCanvas::Redraw() {
    update();
    emit Redrawn();
}

void DrawingCanvas::Compose() {
    const Drawing& shown = preview_ ? *preview_ : editor_.Get();
    graphics_ = drawing::Compose(shown, static_cast<std::size_t>(sheet_), *model_, info_);
    ShowProgress();
    Redraw();
}

void DrawingCanvas::ShowProgress() {
    const int waiting = model_->Waiting();
    const bool isStopped = model_->IsStopped();
    progressText_->setText(isStopped ? tr("Stopped. Some views are not finished.") : waiting == 1 ? tr("Drawing 1 view…")
                                                                                                  : tr("Drawing %1 views…").arg(waiting));
    progressButton_->setText(isStopped ? tr("Continue") : tr("Cancel"));
    progress_->setVisible(!byTouch_ && (isStopped ? graphics_.pending : waiting > 0)); // The tablet shows a copy, without buttons.
    PlaceProgress();
}

void DrawingCanvas::PlaceProgress() {
    progress_->adjustSize();
    progress_->move((width() - progress_->width()) / 2, 12);
}

// --- Tools ---

void DrawingCanvas::ResetTool() {
    toolView_ = 0;
    sourceView_ = 0;
    isLineDone_ = false;
    clicks_.clear();
    picked_.clear();
    hoveredAnchor_.reset();
    preview_.reset();
}

void DrawingCanvas::SetTool(Tool tool) {
    ResetTool();
    tool_ = tool;
    const View* chosen = drawing::FindView(CurrentSheet(), selected_);
    if (chosen && (CutsView(tool) ? WhyNotCut(tool, *chosen).isEmpty()
                                  : (tool == Tool::Projected || tool == Tool::Section || tool == Tool::Break) && WhyNotFrom(*chosen).isEmpty())) {
        toolView_ = chosen->id;
    }
    if (tool == Tool::Overlay && chosen && WhyNotFrom(*chosen).isEmpty()) {
        tool_ = Tool::Select;
        emit ToolChanged();
        emit OverlayWanted(chosen->id);
        return;
    }
    if (tool != Tool::Select) {
        selected_ = 0;
    }
    setCursor(tool == Tool::Select ? Qt::ArrowCursor : Qt::CrossCursor);
    setFocus();
    Prompt();
    Compose();
    emit ToolChanged();
}

void DrawingCanvas::Cancel() {
    if (tool_ == Tool::Select) {
        dragging_ = false;
        pressed_.reset();
        preview_.reset();
        selected_ = 0;
        Compose();
        return;
    }
    if (toolView_ == 0 && picked_.empty() && clicks_.empty()) {
        SetTool(Tool::Select);
        return;
    }
    if (clicks_.size() > 1 || ((tool_ == Tool::Section || tool_ == Tool::Break || tool_ == Tool::HoleTable || CutsView(tool_)) && !clicks_.empty())) {
        clicks_.pop_back();
        isLineDone_ = false;
        sourceView_ = 0;
        preview_.reset();
    } else if (picked_.size() > 1) {
        picked_.pop_back();
        preview_.reset();
    } else {
        ResetTool();
    }
    Prompt();
    Compose();
}

QString DrawingCanvas::WhyNotFrom(const View& view) const {
    const bool usesSides = tool_ == Tool::Projected || tool_ == Tool::Auxiliary || tool_ == Tool::Section;
    const bool usesModel = usesSides || tool_ == Tool::Detail || tool_ == Tool::Break || tool_ == Tool::HoleTable || tool_ == Tool::Overlay;
    if (view.kind == ViewKind::Draft && usesModel) {
        return tr("A draft view shows no model. Use another view.");
    }
    if (tool_ == Tool::Overlay && (view.kind == ViewKind::Section || view.kind == ViewKind::Detail || !view.flat.empty())) {
        return tr("Only base, projected and auxiliary views can show another position.");
    }
    if (view.pictorial && tool_ != Tool::Leader && tool_ != Tool::Detail && tool_ != Tool::Overlay) {
        return tr("Use a straight view for this, not an isometric one.");
    }
    if (!view.flat.empty() && usesSides) {
        return tr("A flat pattern has no other sides. Use a view of the folded part.");
    }
    return {};
}

bool DrawingCanvas::GoesOnCutting(const Vec2& at) const {
    const View* view = ToolView();
    if (!view || clicks_.size() < 2) {
        return true;
    }
    if (isLineDone_) {
        return false;
    }
    constexpr double kAround = 15.0; // mm. The line ends a little outside the part.
    const auto geometry = GeometryOf(*view);
    const Vec2 low = drawing::ToSheet(*view, geometry->low);
    const Vec2 high = drawing::ToSheet(*view, geometry->high);
    return at.u > low.u - kAround && at.v > low.v - kAround && at.u < high.u + kAround && at.v < high.v + kAround;
}

bool DrawingCanvas::FinishCuttingLine() {
    if (!CanFinishCuttingLine()) {
        return false;
    }
    isLineDone_ = true;
    Prompt();
    UpdatePreview(cursor_);
    return true;
}

void DrawingCanvas::SetRectangularDetails(bool on) {
    rectangularDetails_ = on;
    if (tool_ == Tool::Detail) {
        SetTool(Tool::Detail);
    }
}

const View* DrawingCanvas::ToolView() const {
    return drawing::FindView(CurrentSheet(), toolView_);
}

void DrawingCanvas::PlaceBuilt(const Vec2& at) {
    static const std::map<Tool, QString> kNames{{Tool::Projected, tr("Projected View")},
                                                {Tool::Auxiliary, tr("Auxiliary View")},
                                                {Tool::Section, tr("Section View")},
                                                {Tool::Detail, tr("Detail View")},
                                                {Tool::Break, tr("Break View")},
                                                {Tool::HoleTable, tr("Hole Table")}};
    if (Drawing trial = editor_.Get(); tool_ == Tool::Break && !Build(trial, at)) {
        emit Message(tr("The part to leave out is too short."));
        return;
    }
    int added = 0;
    Edit(kNames.at(tool_), [&](Drawing& drawing, Sheet& sheet) {
        if (Build(drawing, at)) {
            added = tool_ == Tool::Break ? toolView_ : tool_ == Tool::HoleTable ? sheet.tables.back().id
                                                                                : sheet.views.back().id;
        }
    });
    if (const auto* view = drawing::FindView(CurrentSheet(), added)) {
        if (const auto geometry = GeometryOf(*view); !geometry->error.empty()) {
            emit Message(QString::fromStdString(geometry->error));
        }
    }
    if (tool_ == Tool::Projected) { // Usually more than one is wanted.
        Prompt();
        return;
    }
    SetTool(Tool::Select);
    SelectItem(added);
}

bool DrawingCanvas::FinishTool() {
    if (tool_ == Tool::SheetLine && clicks_.size() > 1) {
        drawing::SheetSketch sketch;
        sketch.view = toolView_;
        sketch.points = clicks_;
        PlaceSketch(std::move(sketch));
        return true;
    }
    if (tool_ == Tool::HoleCircle && picked_.size() > 2) {
        PlaceCenter();
        return true;
    }
    return FinishCuttingLine() || FinishCut();
}

bool DrawingCanvas::ClickWithTool(const Vec2& at) {
    if (SetOf(tool_)) {
        ClickSet(at);
        UpdatePreview(at);
        return true;
    }
    if (CenterOf(tool_)) {
        ClickCenter(at);
        return true;
    }
    if (SketchOf(tool_)) {
        ClickSketch(at);
        UpdatePreview(at);
        return true;
    }
    if (CutsView(tool_)) {
        ClickCut(at);
        return true;
    }
    if (MeasuresFeature(tool_)) {
        ClickFeature(at);
        UpdatePreview(at);
        return true;
    }
    if (tool_ == Tool::Dimension) {
        ClickDimension(at);
        UpdatePreview(at);
        return true;
    }
    if (tool_ == Tool::Magnet || tool_ == Tool::SymbolFrame) {
        ClickCorners(at);
        return true;
    }
    if (PlacesSymbol(tool_)) {
        ClickSymbol(at);
        UpdatePreview(at);
        return true;
    }
    if (tool_ == Tool::Text) {
        drawing::Note note;
        note.at = at;
        note.height = 0.0; // As its style says
        SetTool(Tool::Select);
        emit NotePlaced(note);
        return true;
    }
    if (tool_ == Tool::Leader && !clicks_.empty()) {
        drawing::Note note;
        note.view = toolView_;
        note.tip = clicks_.front();
        note.at = at;
        note.height = 0.0;
        SetTool(Tool::Select);
        emit NotePlaced(note);
        return true;
    }
    return false;
}

bool DrawingCanvas::PickView(const View*& view, const Vec2& at) {
    view = ViewAt(at);
    if (!view) {
        emit Message(CurrentSheet().views.empty() ? tr("Add a base view first.") : tr("There is no view here."));
        return true;
    }
    if (const QString why = WhyNotFrom(*view); !why.isEmpty()) {
        emit Message(why);
        return true;
    }
    if (tool_ == Tool::Overlay) {
        const int id = view->id;
        SetTool(Tool::Select);
        SelectItem(id);
        emit OverlayWanted(id);
        return true;
    }
    if (tool_ == Tool::HoleTable && GeometryOf(*view)->holes.empty()) {
        emit Message(tr("This view shows no round holes from the front."));
        return true;
    }
    if (tool_ == Tool::Projected || tool_ == Tool::Section || tool_ == Tool::Break || tool_ == Tool::HoleTable) {
        toolView_ = view->id;
        Prompt();
        return true;
    }
    return false;
}

bool DrawingCanvas::PickEdge(const View* view, const Vec2& at) {
    if (clicks_.empty()) {
        const auto geometry = GeometryOf(*view);
        const auto anchor = drawing::PickAnchor(*geometry, drawing::FromSheet(*view, at), Reach() / view->scale, view->hiddenLines);
        const auto* edge = anchor ? geometry->Find(anchor->body, anchor->edge) : nullptr;
        if (!edge || edge->kind != drawing::SourceEdge::Kind::Line) {
            emit Message(tr("Click a straight edge."));
            return true;
        }
        toolView_ = view->id;
        clicks_ = {edge->start, edge->end};
        Prompt();
        return true;
    }
    return false;
}

bool DrawingCanvas::AddCut(const Vec2& at, const View* view) {
    if (GoesOnCutting(at)) {
        const Vec2 next = SnapCut(*view, at);
        if (!clicks_.empty() && Length(Minus(next, clicks_.back())) * view->scale < 1.0) {
            return true;
        }
        if (!clicks_.empty() && !drawing::MayCutTo(clicks_, next)) {
            emit Message(tr("The cutting line cannot turn back. Click further along it."));
            return true;
        }
        clicks_.push_back(next);
        if (clicks_.size() > 2) {
            SetPreview(std::nullopt);
        }
        Prompt();
        Redraw();
        return true;
    }
    return false;
}

bool DrawingCanvas::AddPlace(const View* view, const Vec2& at) {
    if (clicks_.size() < 2) {
        Vec2 next = drawing::FromSheet(*view, at);
        if (tool_ == Tool::Leader) {
            if (const auto anchor = AnchorAt(*view, at)) {
                next = anchor->last;
            }
        } else if (!clicks_.empty()) {
            const Vec2 way = Minus(next, clicks_.front());
            if ((rectangularDetails_ ? std::min(std::abs(way.u), std::abs(way.v)) : Length(way)) * view->scale < 1.0) {
                return true;
            }
        }
        toolView_ = view->id;
        clicks_.push_back(next);
        Prompt();
        Redraw();
        return true;
    }
    return false;
}

void DrawingCanvas::Click(const Vec2& at) {
    if (ClickWithTool(at)) {
        return;
    }
    const View* view = ToolView();
    if (!view) {
        if (PickView(view, at)) {
            return;
        }
    }
    switch (tool_) {
    case Tool::Auxiliary:
        if (PickEdge(view, at)) {
            return;
        }
        break;
    case Tool::Section:
        if (AddCut(at, view)) {
            return;
        }
        break;
    case Tool::Break:
    case Tool::HoleTable:
        if (clicks_.empty()) {
            const auto anchor = tool_ == Tool::HoleTable ? AnchorAt(*view, at) : std::nullopt;
            clicks_.push_back(anchor && anchor->kind != AnchorKind::Whole ? anchor->last : drawing::FromSheet(*view, at));
            Prompt();
            Redraw();
            return;
        }
        break;
    case Tool::Detail:
    case Tool::Leader:
        if (AddPlace(view, at)) {
            return;
        }
        break;
    default:
        break;
    }
    PlaceBuilt(at);
}

void DrawingCanvas::UpdatePreview(const Vec2& at) {
    if (tool_ == Tool::Select || tool_ == Tool::Break || CutsView(tool_) || (toolView_ == 0 && !SketchOf(tool_) && tool_ != Tool::OwnSymbol)) {
        return; // A view that gets shorter under the cursor would be hard to click on.
    }
    if (tool_ == Tool::Section && GoesOnCutting(at)) {
        if (preview_) {
            SetPreview(std::nullopt);
        }
        return;
    }
    Drawing next = editor_.Get();
    bool built = false;
    if (tool_ == Tool::Dimension) {
        if (const auto made = BuildDimension(at)) {
            drawing::AddDimension(next, next.sheets[static_cast<std::size_t>(sheet_)], InDefaultStyle(made.value));
            built = true;
        }
    } else if (const auto kind = SetOf(tool_)) {
        const View& view = *ToolView();
        if (const auto made = drawing::MakeDimensionSet(view, *GeometryOf(view), picked_, drawing::FromSheet(view, at), *kind)) {
            for (const auto& each : made.value) {
                drawing::AddDimension(next, next.sheets[static_cast<std::size_t>(sheet_)], InDefaultStyle(each));
            }
            built = true;
        }
    } else if (const auto note = BuildFeatureNote(at)) {
        drawing::AddNote(next, next.sheets[static_cast<std::size_t>(sheet_)], *note);
        built = true;
    } else if (auto sketch = BuildSketch(at)) {
        drawing::AddSketch(next, next.sheets[static_cast<std::size_t>(sheet_)], std::move(*sketch));
        built = true;
    } else {
        built = Build(next, at);
    }
    if (built || preview_) {
        SetPreview(built ? std::optional(std::move(next)) : std::nullopt);
    }
}

// --- Selecting and moving ---

void DrawingCanvas::SelectItem(int id) {
    selected_ = id;
    Redraw();
    emit ToolChanged();
}

void DrawingCanvas::DeleteSelected() {
    if (selected_ == 0 || preview_) {
        return; // An open panel may be working on it.
    }
    const int id = std::exchange(selected_, 0);
    Edit(tr("Delete"), [id](Drawing&, Sheet& sheet) { drawing::Remove(sheet, id); });
}

// --- What of the sheet is shown ---

QPointF DrawingCanvas::ToScreen(const Vec2& at) const {
    return origin_ + scale_ * QPointF(at.u, graphics_.height - at.v);
}

Vec2 DrawingCanvas::FromScreen(const QPointF& at) const {
    const QPointF paper = (at - origin_) / scale_;
    return {paper.x(), graphics_.height - paper.y()};
}

void DrawingCanvas::FitAll() {
    // The tablet has its buttons over the sides and the top of the sheet.
    const double side = byTouch_ ? std::min(160.0, 0.2 * width()) : kMargin;
    const double top = byTouch_ ? 80.0 : kMargin;
    const double wide = std::max(50.0, width() - 2.0 * side);
    const double high = std::max(50.0, height() - top - (byTouch_ ? 72.0 : kMargin));
    scale_ = std::min(wide / graphics_.width, high / graphics_.height);
    origin_ = {0.5 * (width() - scale_ * graphics_.width), top + 0.5 * (high - scale_ * graphics_.height)};
    fitted_ = true;
    Redraw();
}

void DrawingCanvas::ShowLook(const std::optional<Look>& look) {
    // The drawing of the document before could have had more sheets.
    sheet_ = std::clamp(sheet_, 0, static_cast<int>(editor_.Get().sheets.size()) - 1);
    if (!look) {
        FitAll();
        return;
    }
    scale_ = look->scale;
    origin_ = look->origin;
    fitted_ = false;
    Redraw();
}

} // namespace spark3d::ui::desktop
