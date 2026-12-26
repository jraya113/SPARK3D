#include "drawing_canvas.hpp"

#include "sheet_painter.hpp"
#include "spark3d/drawing/arrange.hpp"
#include "theme.hpp"

#include <QApplication>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <utility>

namespace spark3d::ui::desktop {

using drawing::Anchor;
using drawing::AnchorKind;
using drawing::Drawing;
using drawing::Sheet;
using drawing::View;
using drawing::ViewKind;
using kernel::Vec2;

namespace {

constexpr double kReachPixels = 9.0;
constexpr double kMargin = 18.0;     // Around the paper, in pixels

Vec2 Minus(const Vec2& a, const Vec2& b) { return {a.u - b.u, a.v - b.v}; }
double Length(const Vec2& a) { return std::hypot(a.u, a.v); }

double DistanceToSegment(const Vec2& at, const Vec2& from, const Vec2& to) {
    const Vec2 along = Minus(to, from);
    const double square = along.u * along.u + along.v * along.v;
    const Vec2 way = Minus(at, from);
    const double t = square > 0.0 ? std::clamp((way.u * along.u + way.v * along.v) / square, 0.0, 1.0) : 0.0;
    return Length({way.u - t * along.u, way.v - t * along.v});
}

/// The unit vector at a right angle to a line, on the side where `at` is.
Vec2 Across(const Vec2& from, const Vec2& to, const Vec2& at) {
    const Vec2 along = Minus(to, from);
    const double length = std::max(Length(along), 1.0e-9);
    const Vec2 normal{-along.v / length, along.u / length};
    const Vec2 way = Minus(at, from);
    const double side = way.u * normal.u + way.v * normal.v >= 0.0 ? 1.0 : -1.0;
    return {side * normal.u, side * normal.v};
}

using Tool = DrawingCanvas::Tool;

bool PlacesSymbol(Tool tool) {
    return tool == Tool::Balloon || tool == Tool::Datum || tool == Tool::SurfaceTexture || tool == Tool::GeometricTolerance || tool == Tool::Weld ||
           tool == Tool::OwnSymbol;
}

std::optional<drawing::SetKind> SetOf(Tool tool) {
    switch (tool) {
    case Tool::Baseline: return drawing::SetKind::Baseline;
    case Tool::Chain: return drawing::SetKind::Chain;
    case Tool::Ordinate: return drawing::SetKind::Ordinate;
    default: return std::nullopt;
    }
}

std::optional<drawing::CenterKind> CenterOf(Tool tool) {
    switch (tool) {
    case Tool::CenterMark: return drawing::CenterKind::Mark;
    case Tool::CenterLine: return drawing::CenterKind::Line;
    case Tool::HoleCircle: return drawing::CenterKind::Pattern;
    default: return std::nullopt;
    }
}

std::optional<drawing::SketchKind> SketchOf(Tool tool) {
    switch (tool) {
    case Tool::SheetLine: return drawing::SketchKind::Line;
    case Tool::SheetRectangle: return drawing::SketchKind::Rectangle;
    case Tool::SheetCircle: return drawing::SketchKind::Circle;
    case Tool::SheetArc: return drawing::SketchKind::Arc;
    case Tool::Cloud: return drawing::SketchKind::Cloud;
    case Tool::RevisionTag: return drawing::SketchKind::Tag;
    default: return std::nullopt;
    }
}

bool IsSame(const Anchor& a, const Anchor& b) {
    return a.body == b.body && a.edge == b.edge && a.kind == b.kind;
}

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

void DrawingCanvas::Prompt() {
    const auto started = clicks_.size();
    QString text;
    switch (tool_) {
    case Tool::Select:
        text = tr("Ready");
        break;
    case Tool::Projected:
        text = toolView_ == 0 ? tr("Click the view to project from.")
                              : tr("Move to a side for a straight view, or to a corner for an isometric one, and click.");
        break;
    case Tool::Auxiliary:
        text = started == 0 ? tr("Click a straight edge. The new view looks at it squarely.") : tr("Click where the view goes.");
        break;
    case Tool::Section:
        text = toolView_ == 0 ? tr("Click the view to cut.")
               : started == 0 ? tr("Click where the cutting line starts.")
               : started == 1 ? tr("Click where the cutting line ends or bends.")
               : isLineDone_  ? tr("Click where the section view goes.")
                              : tr("Click where the section view goes. Clicks on this view give the line more bends.");
        break;
    case Tool::Overlay:
        text = tr("Click the view that should show the parts in another position too.");
        break;
    case Tool::Detail:
        text = started == 0   ? (byTouch_ ? tr("Click the middle of what to enlarge.") : tr("Click the middle of what to enlarge. Right-click for a circle or a rectangle."))
               : started == 1 ? (rectangularDetails_ ? tr("Click a corner of the rectangle.") : tr("Click how large the circle is."))
                              : tr("Click where the detail view goes.");
        break;
    case Tool::Dimension:
        text = picked_.empty()       ? tr("Click an edge, a corner or a center.")
               : picked_.size() == 1 ? tr("Click a second edge or point, or click where the dimension goes.")
                                     : tr("Click where the dimension goes.");
        break;
    case Tool::Baseline:
    case Tool::Ordinate:
        text = picked_.empty()       ? tr("Click the edge or point to measure from.")
               : picked_.size() == 1 ? tr("Click the edges and points to measure to.")
                                     : tr("Click more edges and points, or click beside the part where the dimensions go.");
        break;
    case Tool::Chain:
        text = picked_.size() < 2 ? tr("Click the edges and points to measure between.")
                                  : tr("Click more edges and points, or click beside the part where the dimensions go.");
        break;
    case Tool::CenterMark:
        text = tr("Click a circle or an arc.");
        break;
    case Tool::CenterLine:
        text = picked_.empty() ? tr("Click the first of two lines, circles or points.") : tr("Click the second one.");
        break;
    case Tool::HoleCircle:
        text = picked_.size() < 3 ? tr("Click the holes that lie on a circle, at least three.") : tr("Click more holes, or click beside them to finish.");
        break;
    case Tool::SheetLine:
        text = started == 0 ? tr("Click where the line starts. It moves with a view when it starts there.")
               : started == 1 ? tr("Click the next point.")
                              : tr("Click the next point. Double-click or press Enter to finish.");
        break;
    case Tool::SheetRectangle:
        text = started == 0 ? tr("Click one corner.") : tr("Click the opposite corner.");
        break;
    case Tool::SheetCircle:
        text = started == 0 ? tr("Click the middle of the circle.") : tr("Click how large it is.");
        break;
    case Tool::SheetArc:
        text = started == 0 ? tr("Click where the arc starts.") : started == 1 ? tr("Click where it ends.") : tr("Click a point on the arc.");
        break;
    case Tool::Cloud:
        text = started == 0 ? tr("Click one corner of what has changed.") : tr("Click the opposite corner.");
        break;
    case Tool::RevisionTag:
        text = tr("Click where the revision mark goes.");
        break;
    case Tool::Text:
        text = tr("Click where the text goes.");
        break;
    case Tool::Leader:
        text = started == 0 ? tr("Click what the arrow points at.") : tr("Click where the text goes.");
        break;
    case Tool::Break:
        text = toolView_ == 0 ? tr("Click the view to shorten.")
               : started == 0 ? tr("Click where the part to leave out starts.")
                              : tr("Click where the part to leave out ends.");
        break;
    case Tool::Balloon:
        text = started == 0 ? tr("Click an edge of the part to number.") : tr("Click where the balloon goes.");
        break;
    case Tool::Datum:
    case Tool::SurfaceTexture:
    case Tool::GeometricTolerance:
    case Tool::Weld:
        text = started == 0 ? tr("Click the edge that the symbol belongs to.") : tr("Click where the symbol goes.");
        break;
    case Tool::OwnSymbol:
        text = started == 0 ? tr("Click where the symbol goes, or click an edge first for a symbol with an arrow.") : tr("Click where the symbol goes.");
        break;
    case Tool::Magnet:
        text = started == 0 ? tr("Click where the line starts. Notes, balloons and symbols close to it will stick to it.") : tr("Click where the line ends.");
        break;
    case Tool::SymbolFrame:
        text = started == 0 ? tr("Click one corner around the lines and texts that make the symbol.") : tr("Click the opposite corner.");
        break;
    case Tool::HoleTable:
        text = toolView_ == 0 ? tr("Click the view with the holes.")
               : started == 0 ? tr("Click the corner to measure the holes from.")
                              : tr("Click where the upper left corner of the table goes.");
        break;
    case Tool::BreakOut:
        text = toolView_ == 0 ? tr("Click the view to open.")
               : started < 3  ? tr("Click points around what should show its inside.")
                              : tr("Click more points. Click the first one again or press Enter to finish.");
        break;
    case Tool::Slice:
        text = toolView_ == 0 ? tr("Click the view that should show the slices.")
               : started == 0 ? tr("In another view, click where the slicing line starts. Press Enter when all lines are drawn.")
                              : tr("Click where the slicing line ends.");
        break;
    case Tool::Crop:
        text = toolView_ == 0 ? tr("Click the view to crop.") : started == 0 ? tr("Click one corner of what stays.") : tr("Click the opposite corner.");
        break;
    case Tool::HoleNote:
        text = picked_.empty() ? tr("Click the circle of a hole or a thread.") : tr("Click where the note goes.");
        break;
    case Tool::BendNote:
        text = picked_.empty() ? tr("Click a bend line of a flat pattern.") : tr("Click where the note goes.");
        break;
    case Tool::PunchNote:
        text = picked_.empty() ? tr("Click an edge that a punch made, in a flat pattern.") : tr("Click where the note goes.");
        break;
    case Tool::ChamferNote:
        text = picked_.empty()       ? tr("Click the slanted edge of the chamfer.")
               : picked_.size() == 1 ? tr("Click the edge to measure along.")
                                     : tr("Click where the note goes.");
        break;
    }
    if (tool_ != Tool::Select || !byTouch_) { // There a message covers part of the sheet.
        emit Message(text);
    }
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

std::shared_ptr<const drawing::ViewGeometry> DrawingCanvas::GeometryOf(const View& view) const {
    return model_->Geometry(CurrentSheet(), view);
}

double DrawingCanvas::Reach() const { return reach_ * kReachPixels / scale_; }

const View* DrawingCanvas::ViewAt(const Vec2& at) const {
    constexpr double kAround = 4.0; // mm
    const auto& views = CurrentSheet().views;
    for (auto it = views.rbegin(); it != views.rend(); ++it) {
        const auto geometry = GeometryOf(*it);
        const Vec2 low = drawing::ToSheet(*it, geometry->low);
        const Vec2 high = drawing::ToSheet(*it, geometry->high);
        if (at.u > low.u - kAround && at.v > low.v - kAround && at.u < high.u + kAround && at.v < high.v + kAround) {
            return &*it;
        }
    }
    return nullptr;
}

int DrawingCanvas::ItemAt(const Vec2& at) const {
    const auto& sheet = CurrentSheet();
    const auto isView = [&](int id) { return drawing::FindView(sheet, id) != nullptr; };
    for (const auto& label : graphics_.labels) {
        if (label.owner == 0 || isView(label.owner)) {
            continue;
        }
        const Vec2 way = Minus(at, label.at);
        const double along = way.u * std::cos(label.angle) + way.v * std::sin(label.angle);
        const double above = way.v * std::cos(label.angle) - way.u * std::sin(label.angle);
        const double width = drawing::TextWidth(label.text, label.height, label.bold);
        const double start = label.align == drawing::Align::Left ? 0.0 : label.align == drawing::Align::Center ? -0.5 * width
                                                                                                               : -width;
        if (along > start - 1.0 && along < start + width + 1.0 && above > -1.5 && above < label.height + 1.0) {
            return label.owner;
        }
    }
    for (const auto& area : graphics_.areas) {
        if (at.u > area.low.u && at.v > area.low.v && at.u < area.high.u && at.v < area.high.v) {
            return area.owner;
        }
    }
    int best = 0;
    double closest = Reach();
    for (const auto& stroke : graphics_.strokes) {
        if (stroke.owner == 0 || isView(stroke.owner)) {
            continue;
        }
        const auto& points = stroke.curve.points;
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            if (const double distance = DistanceToSegment(at, points[i], points[i + 1]); distance < closest) {
                closest = distance;
                best = stroke.owner;
            }
        }
    }
    for (const auto& guide : graphics_.guides) {
        if (const double distance = DistanceToSegment(at, guide.from, guide.to); distance < closest) {
            closest = distance;
            best = guide.owner;
        }
    }
    if (best != 0) {
        return best;
    }
    for (const auto& picture : sheet.pictures) {
        if (at.u > picture.at.u && at.v > picture.at.v && at.u < picture.at.u + picture.width && at.v < picture.at.v + picture.height) {
            return picture.id;
        }
    }
    const View* view = ViewAt(at);
    return view ? view->id : 0;
}

std::optional<Anchor> DrawingCanvas::AnchorAt(const View& view, const Vec2& at) const {
    const auto geometry = GeometryOf(view);
    const Vec2 place = drawing::FromSheet(view, at);
    const double reach = Reach() / view.scale;
    const auto anchor = drawing::PickAnchor(*geometry, place, reach, view.hiddenLines);
    // The circle on which holes lie runs close to them. It only wins when the pointer is on it and not at a hole.
    if (view.pictorial || (anchor && Length(Minus(place, anchor->last)) < 0.5 * reach)) {
        return anchor;
    }
    const auto ring = drawing::PickHoleCircle(*geometry, place, 0.5 * reach);
    if (!ring) {
        return anchor;
    }
    // Only where the user sees it: as a setting of the view, or drawn by hand.
    const auto* circle = geometry->Find(ring->body, ring->edge);
    const auto& centers = CurrentSheet().centers;
    const bool isShown = (view.centerMarks && view.centers.patterns) || std::any_of(centers.begin(), centers.end(), [&](const drawing::CenterItem& item) {
                             const auto hole = item.kind == drawing::CenterKind::Pattern && item.view == view.id && !item.anchors.empty() ? drawing::Locate(*geometry, item.anchors.front()) : std::nullopt;
                             return hole && std::abs(Length(Minus(hole->from, circle->center)) - circle->radius) < 0.02;
                         });
    return isShown ? ring : anchor;
}

bool DrawingCanvas::IsOnLine(const View& view, const Vec2& at) const {
    const Vec2 place = drawing::FromSheet(view, at);
    const double reach = Reach() / view.scale;
    const auto geometry = GeometryOf(view);
    return std::any_of(geometry->curves.begin(), geometry->curves.end(), [&](const drawing::DrawnCurve& drawn) {
        if ((drawn.line == drawing::LineClass::Hidden && !view.hiddenLines) || (drawn.line == drawing::LineClass::Tangent && !view.tangentEdges)) {
            return false;
        }
        const auto& points = drawn.curve.points;
        for (std::size_t i = 0; i + 1 < points.size(); ++i) {
            if (DistanceToSegment(place, points[i], points[i + 1]) < reach) {
                return true;
            }
        }
        return false;
    });
}

Vec2 DrawingCanvas::SnapCut(const View& view, const Vec2& at) const {
    const auto geometry = GeometryOf(view);
    const double reach = Reach() / view.scale;
    Vec2 out = drawing::FromSheet(view, at);
    // A line that is nearly level or upright becomes exactly so.
    std::optional<double> level;
    std::optional<double> upright;
    if (!clicks_.empty()) {
        const Vec2 way = Minus(out, clicks_.back());
        const double lean = std::tan(4.0 * std::numbers::pi / 180.0);
        if (std::abs(way.v) < std::max(lean * std::abs(way.u), 0.5 * reach) && std::abs(way.u) > std::abs(way.v)) {
            level = clicks_.back().v;
        } else if (std::abs(way.u) < std::max(lean * std::abs(way.v), 0.5 * reach)) {
            upright = clicks_.back().u;
        }
    }
    const auto anchor = drawing::PickAnchor(*geometry, out, reach, view.hiddenLines);
    if (anchor && anchor->kind != AnchorKind::Whole && !level && !upright) {
        return anchor->last;
    }
    // In line with the middle of a hole or of the whole view, so that a cut goes through it.
    double bestU = reach;
    double bestV = reach;
    const Vec2 raw = out;
    const auto lineUp = [&](const Vec2& with) {
        if (std::abs(raw.u - with.u) < bestU) {
            bestU = std::abs(raw.u - with.u);
            out.u = with.u;
        }
        if (std::abs(raw.v - with.v) < bestV) {
            bestV = std::abs(raw.v - with.v);
            out.v = with.v;
        }
    };
    for (const auto& mark : geometry->marks) {
        lineUp(mark.at);
    }
    lineUp(geometry->Center());
    return {upright.value_or(out.u), level.value_or(out.v)};
}

bool DrawingCanvas::Build(Drawing& drawing, const Vec2& at) const {
    Sheet& sheet = drawing.sheets[static_cast<std::size_t>(sheet_)];
    const View* parent = ToolView();
    if (!parent) {
        return false;
    }
    if (tool_ == Tool::Break) {
        if (clicks_.empty()) {
            return false;
        }
        const bool isDone = drawing::AddBreak(*drawing::FindView(sheet, toolView_), clicks_[0], drawing::FromSheet(*parent, at));
        drawing::UpdateDependents(drawing, sheet);
        return isDone;
    }
    if (tool_ == Tool::HoleTable) {
        if (clicks_.empty()) {
            return false;
        }
        drawing::AddTable(drawing, sheet, {0, drawing::TableKind::Holes, at, toolView_, clicks_[0], {}});
        return true;
    }
    if (const auto symbol = BuildSymbol(at)) {
        drawing::AddSymbol(drawing, sheet, *symbol);
        return true;
    }
    View view;
    view.parent = parent->id;
    view.scaleOfParent = true;
    view.scale = parent->scale;
    view.tangentEdges = parent->tangentEdges;
    view.threads = parent->threads;
    switch (tool_) {
    case Tool::Projected: {
        view = drawing::ProjectedFrom(*parent, drawing::PlacementTowards(drawing::ToSheet(*parent, GeometryOf(*parent)->Center()), at));
        break;
    }
    case Tool::Auxiliary:
    case Tool::Section:
        if (clicks_.size() < 2) {
            return false;
        }
        if (tool_ == Tool::Section) {
            auto line = clicks_;
            view.kind = ViewKind::Section;
            view.direction = drawing::AcrossCut(line, drawing::FromSheet(*parent, at));
            const double side = drawing.projection == drawing::Projection::ThirdAngle ? 1.0 : -1.0;
            drawing::OpenTowards(line, {side * view.direction.u, side * view.direction.v});
            view.cutFrom = line.front();
            view.cutTo = line.back();
            view.cutBends.assign(line.begin() + 1, line.end() - 1);
            view.whole = model_->StayingWhole(drawing::SourceOf(sheet, *parent)); // Bolts and the like are never cut.
        } else {
            view.kind = ViewKind::Auxiliary;
            view.direction = Across(clicks_[0], clicks_[1], drawing::FromSheet(*parent, at));
            view.hiddenLines = parent->hiddenLines;
        }
        break;
    case Tool::Detail:
        if (clicks_.size() < 2) {
            return false;
        }
        view.kind = ViewKind::Detail;
        view.scaleOfParent = false;
        view.scale = drawing::DetailScale(parent->scale);
        view.detailCenter = clicks_[0];
        view.detailRadius = Length(Minus(clicks_[1], clicks_[0]));
        if (rectangularDetails_) {
            view.detailHalf = Vec2{std::abs(clicks_[1].u - clicks_[0].u), std::abs(clicks_[1].v - clicks_[0].v)};
        }
        view.hiddenLines = parent->hiddenLines;
        break;
    default:
        return false;
    }
    drawing::PlaceView(drawing, sheet, *model_, std::move(view), at);
    return true;
}

kernel::Result<drawing::Dimension> DrawingCanvas::BuildDimension(const Vec2& at) const {
    const View* view = ToolView();
    if (!view || picked_.empty()) {
        return kernel::Result<drawing::Dimension>::Failure({});
    }
    return drawing::MakeDimension(*view, *GeometryOf(*view), picked_, drawing::FromSheet(*view, at));
}

std::optional<drawing::Symbol> DrawingCanvas::BuildSymbol(const Vec2& at) const {
    drawing::Symbol symbol;
    if (tool_ == Tool::OwnSymbol && clicks_.empty()) { // Beside every edge it stands for itself.
        const View* view = ViewAt(at);
        if (view && AnchorAt(*view, at)) {
            return std::nullopt;
        }
        auto sign = ownSign_;
        sign.hasLeader = false;
        symbol.view = view ? view->id : 0;
        symbol.tip = view ? drawing::FromSheet(*view, at) : at;
        symbol.at = at;
        symbol.sign = std::move(sign);
        return symbol;
    }
    if (clicks_.empty() || !PlacesSymbol(tool_)) {
        return std::nullopt;
    }
    symbol.view = toolView_;
    symbol.tip = clicks_.front();
    symbol.at = at;
    switch (tool_) {
    case Tool::Balloon:
        symbol.sign = drawing::Balloon{pickedBody_, balloonShape_};
        break;
    case Tool::OwnSymbol:
        symbol.sign = ownSign_;
        break;
    case Tool::Datum:
        symbol.sign = drawing::Datum{};
        break;
    case Tool::SurfaceTexture:
        symbol.sign = drawing::SurfaceTexture{drawing::SurfaceProcess::Machined, "Ra 3.2"};
        break;
    case Tool::GeometricTolerance:
        symbol.sign = drawing::GeometricTolerance{drawing::Characteristic::Position, true, "0.1", {"A"}};
        break;
    default:
        symbol.sign = drawing::Weld{};
        break;
    }
    return symbol;
}

void DrawingCanvas::ClickSymbol(const Vec2& at) {
    if (const auto symbol = BuildSymbol(at)) {
        if (tool_ == Tool::Balloon || tool_ == Tool::Datum) { // There is nothing to ask, and usually more than one is wanted.
            Edit(tool_ == Tool::Balloon ? tr("Balloon") : tr("Datum"), [&](Drawing& drawing, Sheet& sheet) { Stick(sheet, drawing::AddSymbol(drawing, sheet, *symbol)); });
            ResetTool();
            Prompt();
            return;
        }
        SetTool(Tool::Select);
        emit SymbolPlaced(*symbol);
        return;
    }
    const View* view = ViewAt(at);
    const auto geometry = view ? GeometryOf(*view) : nullptr;
    auto anchor = view ? AnchorAt(*view, at) : std::nullopt;
    if (view && !anchor && tool_ == Tool::Balloon) { // It only needs to know the part, so any curve will do.
        const Vec2 place = drawing::FromSheet(*view, at);
        if (const auto* edge = drawing::PickEdge(*geometry, place, Reach() / view->scale, view->hiddenLines)) {
            anchor = Anchor{edge->body, edge->edge, AnchorKind::Middle, drawing::NearestOn(*edge, place)};
        }
    }
    if (!anchor) {
        emit Message(tr("There is no edge here."));
        return;
    }
    if (tool_ == Tool::Balloon && view->kind == ViewKind::Draft) {
        emit Message(tr("A draft view shows no parts to number."));
        return;
    }
    toolView_ = view->id;
    pickedBody_ = anchor->body;
    // On an edge, the arrow points at the place of the click.
    clicks_ = {anchor->kind == AnchorKind::Whole ? drawing::NearestOn(*geometry->Find(anchor->body, anchor->edge), drawing::FromSheet(*view, at))
                                                 : anchor->last};
    Prompt();
    Redraw();
}

std::optional<Vec2> DrawingCanvas::TipOf(int id) const {
    const auto& sheet = CurrentSheet();
    if (const auto* note = drawing::FindNote(sheet, id); note && note->tip) {
        return drawing::ToSheet(*drawing::FindView(sheet, note->view), *note->tip);
    }
    if (const auto* symbol = drawing::FindSymbol(sheet, id); symbol && symbol->view != 0) {
        if (const auto* own = std::get_if<drawing::OwnSign>(&symbol->sign); own && !own->hasLeader) {
            return std::nullopt;
        }
        return drawing::ToSheet(*drawing::FindView(sheet, symbol->view), symbol->tip);
    }
    return std::nullopt;
}

void DrawingCanvas::PlaceOwnSymbol(int symbol) {
    ownSign_ = drawing::OwnSign{symbol};
    SetTool(Tool::OwnSymbol);
}

void DrawingCanvas::ClickCorners(const Vec2& at) {
    const Vec2 next = tool_ == Tool::Magnet ? SnapSketch(at) : at;
    if (clicks_.empty()) {
        clicks_.push_back(at);
        Prompt();
        Redraw();
        return;
    }
    const Vec2 first = clicks_.front();
    if (Length(Minus(next, first)) < 1.0) {
        return; // The second click of a double-click
    }
    if (tool_ == Tool::Magnet) {
        ResetTool();
        Edit(tr("Magnetic Line"), [&](Drawing& drawing, Sheet& sheet) {
            const int added = drawing::AddMagnet(drawing, sheet, {0, first, next});
            for (const auto& note : std::vector(sheet.notes)) { // What is close already sticks to it at once.
                if (drawing::MagnetAt(sheet, note.at, 4.0) == added) {
                    drawing::StickTo(sheet, note.id, added);
                }
            }
            for (const auto& symbol : std::vector(sheet.symbols)) {
                if (drawing::MagnetAt(sheet, symbol.at, 4.0) == added) {
                    drawing::StickTo(sheet, symbol.id, added);
                }
            }
        });
        Prompt();
        return;
    }
    SetTool(Tool::Select);
    emit SymbolFramed(first, next);
}

drawing::Dimension DrawingCanvas::InDefaultStyle(drawing::Dimension dimension) const {
    dimension.decimals = editor_.Get().styles.dimensions.front().decimals;
    return dimension;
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

void DrawingCanvas::ClickDimension(const Vec2& at) {
    const View* view = ToolView();
    if (picked_.empty()) {
        view = ViewAt(at);
        const auto anchor = view ? AnchorAt(*view, at) : std::nullopt;
        if (!anchor) {
            emit Message(tr("There is no edge or point here."));
            return;
        }
        toolView_ = view->id;
        picked_ = {*anchor};
        Prompt();
        return;
    }
    if (picked_.size() == 1) {
        const auto anchor = AnchorAt(*view, at);
        const bool isSame = anchor && anchor->edge == picked_[0].edge && anchor->body == picked_[0].body && anchor->kind == picked_[0].kind;
        if (anchor && !isSame) {
            picked_.push_back(*anchor);
            if (const auto made = BuildDimension(at); !made) {
                picked_.pop_back();
                emit Message(QString::fromStdString(made.error));
                return;
            }
            Prompt();
            return;
        }
        if (!anchor && IsOnLine(*view, at)) { // The user meant this line, not a place for the number.
            emit Message(tr("A dimension cannot hold on to this line. Click another edge, or a place beside the lines for the number."));
            return;
        }
    }
    const auto made = BuildDimension(at);
    if (!made) {
        emit Message(QString::fromStdString(made.error));
        return;
    }
    Edit(tr("Dimension"), [&](Drawing& drawing, Sheet& sheet) { drawing::AddDimension(drawing, sheet, InDefaultStyle(made.value)); });
    ResetTool();
    Prompt();
}

void DrawingCanvas::ClickSet(const Vec2& at) {
    const View* view = ToolView() ? ToolView() : ViewAt(at);
    const auto anchor = view ? AnchorAt(*view, at) : std::nullopt;
    if (anchor) {
        if (view->pictorial) {
            emit Message(tr("Use a straight view for this, not an isometric one."));
            return;
        }
        const auto same = std::find_if(picked_.begin(), picked_.end(), [&](const Anchor& other) { return IsSame(*anchor, other); });
        if (same != picked_.end()) { // A second click takes it back.
            picked_.erase(same);
        } else {
            picked_.push_back(*anchor);
        }
        toolView_ = picked_.empty() ? 0 : view->id;
        Prompt();
        Redraw();
        return;
    }
    if (picked_.size() < 2) {
        emit Message(tr("There is no edge or point here."));
        return;
    }
    const auto made = drawing::MakeDimensionSet(*view, *GeometryOf(*view), picked_, drawing::FromSheet(*view, at), *SetOf(tool_));
    if (!made) {
        emit Message(QString::fromStdString(made.error));
        return;
    }
    const QString name = tool_ == Tool::Baseline ? tr("Baseline Dimensions") : tool_ == Tool::Chain ? tr("Chain Dimensions")
                                                                                                    : tr("Ordinate Dimensions");
    Edit(name, [&](Drawing& drawing, Sheet& sheet) {
        for (const auto& each : made.value) {
            drawing::AddDimension(drawing, sheet, InDefaultStyle(each));
        }
    });
    ResetTool();
    Prompt();
}

void DrawingCanvas::PlaceCenter() {
    const auto kind = *CenterOf(tool_);
    if (kind == drawing::CenterKind::Pattern) {
        std::vector<Vec2> middles;
        for (const auto& anchor : picked_) {
            middles.push_back(anchor.last);
        }
        if (!drawing::AreOnCircle(middles, 0.01)) {
            emit Message(tr("These holes do not lie on one circle."));
            return;
        }
    }
    const QString name = kind == drawing::CenterKind::Mark ? tr("Center Mark") : kind == drawing::CenterKind::Line ? tr("Center Line")
                                                                                                                   : tr("Hole Circle");
    Edit(name, [&](Drawing& drawing, Sheet& sheet) { drawing::AddCenter(drawing, sheet, {0, toolView_, kind, picked_}); });
    ResetTool();
    Prompt();
}

void DrawingCanvas::ClickCenter(const Vec2& at) {
    const View* view = ToolView() ? ToolView() : ViewAt(at);
    auto anchor = view ? AnchorAt(*view, at) : std::nullopt;
    if (!anchor) {
        if (!FinishTool()) {
            emit Message(tr("There is no edge or point here."));
        }
        return;
    }
    const auto* edge = GeometryOf(*view)->Find(anchor->body, anchor->edge);
    if (edge->kind == drawing::SourceEdge::Kind::Circle && (tool_ != Tool::CenterLine || anchor->kind == AnchorKind::Whole)) {
        anchor->kind = AnchorKind::Center;
        anchor->last = edge->center;
    }
    if (tool_ != Tool::CenterLine && anchor->kind != AnchorKind::Center) {
        emit Message(tr("Click a circle or an arc."));
        return;
    }
    if (std::any_of(picked_.begin(), picked_.end(), [&](const Anchor& other) { return IsSame(*anchor, other); })) {
        return;
    }
    toolView_ = view->id;
    picked_.push_back(*anchor);
    if (tool_ == Tool::CenterMark || (tool_ == Tool::CenterLine && picked_.size() == 2)) {
        PlaceCenter();
        return;
    }
    Prompt();
    Redraw();
}

Vec2 DrawingCanvas::SnapSketch(const Vec2& at) const {
    const View* view = ToolView();
    if (!view && clicks_.empty()) {
        view = ViewAt(at);
    }
    const double reach = Reach() / (view ? view->scale : 1.0);
    const Vec2 raw = view ? drawing::FromSheet(*view, at) : at;
    if (view) {
        const auto anchor = drawing::PickAnchor(*GeometryOf(*view), raw, reach, view->hiddenLines, drawing::PickFirst::Points);
        if (anchor && anchor->kind != AnchorKind::Whole) {
            return anchor->last;
        }
    }
    if (!clicks_.empty() && (tool_ == Tool::SheetLine || tool_ == Tool::SheetArc || tool_ == Tool::Magnet)) {
        if (tool_ == Tool::SheetLine && Length(Minus(raw, clicks_.front())) < reach) {
            return clicks_.front(); // Closes the shape
        }
        const Vec2 way = Minus(raw, clicks_.back());
        const double lean = std::tan(4.0 * std::numbers::pi / 180.0);
        if (std::abs(way.v) < lean * std::abs(way.u)) {
            return {raw.u, clicks_.back().v};
        }
        if (std::abs(way.u) < lean * std::abs(way.v)) {
            return {clicks_.back().u, raw.v};
        }
    }
    return raw;
}

std::optional<drawing::SheetSketch> DrawingCanvas::BuildSketch(const Vec2& at) const {
    const auto kind = SketchOf(tool_);
    if (!kind) {
        return std::nullopt;
    }
    drawing::SheetSketch sketch;
    sketch.kind = *kind;
    sketch.view = toolView_;
    sketch.points = clicks_;
    sketch.points.push_back(SnapSketch(at));
    if (sketch.kind == drawing::SketchKind::Arc) {
        if (sketch.points.size() == 2) {
            sketch.kind = drawing::SketchKind::Line; // The preview, until the third point says how round it is
        } else if (sketch.points.size() == 3) {
            std::swap(sketch.points[1], sketch.points[2]); // The end was clicked before the point on it.
        }
    }
    if (sketch.kind == drawing::SketchKind::Cloud || sketch.kind == drawing::SketchKind::Tag) {
        const auto& all = editor_.Get();
        const Sheet& on = CurrentSheet();
        sketch.text = on.revision.empty() ? drawing::LastRevision(all) : on.revision;
        if (sketch.text.empty()) {
            sketch.text = all.titleBlock.revision.empty() ? "A" : all.titleBlock.revision;
        }
    }
    const std::size_t needed = sketch.kind == drawing::SketchKind::Tag ? 1 : 2;
    return sketch.points.size() < needed ? std::nullopt : std::optional(std::move(sketch));
}

void DrawingCanvas::PlaceSketch(drawing::SheetSketch sketch) {
    static const std::map<drawing::SketchKind, QString> kNames{{drawing::SketchKind::Line, tr("Line")},
                                                               {drawing::SketchKind::Rectangle, tr("Rectangle")},
                                                               {drawing::SketchKind::Circle, tr("Circle")},
                                                               {drawing::SketchKind::Arc, tr("Arc")},
                                                               {drawing::SketchKind::Cloud, tr("Revision Cloud")},
                                                               {drawing::SketchKind::Tag, tr("Revision Mark")}};
    Edit(kNames.at(sketch.kind), [&](Drawing& drawing, Sheet& sheet) { drawing::AddSketch(drawing, sheet, sketch); });
    ResetTool();
    Prompt();
}

void DrawingCanvas::ClickSketch(const Vec2& at) {
    const Vec2 next = SnapSketch(at);
    if (clicks_.empty()) {
        const View* view = ViewAt(at);
        toolView_ = view ? view->id : 0;
    } else {
        const double scale = ToolView() ? ToolView()->scale : 1.0;
        if (Length(Minus(next, clicks_.back())) * scale < 0.3) {
            FinishTool(); // The second click of a double-click
            return;
        }
    }
    const std::size_t needed = tool_ == Tool::RevisionTag ? 1 : tool_ == Tool::SheetArc ? 3 : 2;
    if (tool_ == Tool::SheetLine) {
        const bool closes = clicks_.size() > 1 && Length(Minus(next, clicks_.front())) < 1.0e-9;
        clicks_.push_back(next);
        if (closes) {
            FinishTool();
            return;
        }
    } else if (clicks_.size() + 1 == needed) {
        PlaceSketch(*BuildSketch(at));
        return;
    } else {
        clicks_.push_back(next);
    }
    Prompt();
    Redraw();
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

void DrawingCanvas::Click(const Vec2& at) {
    if (SetOf(tool_)) {
        ClickSet(at);
        UpdatePreview(at);
        return;
    }
    if (CenterOf(tool_)) {
        ClickCenter(at);
        return;
    }
    if (SketchOf(tool_)) {
        ClickSketch(at);
        UpdatePreview(at);
        return;
    }
    if (CutsView(tool_)) {
        ClickCut(at);
        return;
    }
    if (MeasuresFeature(tool_)) {
        ClickFeature(at);
        UpdatePreview(at);
        return;
    }
    if (tool_ == Tool::Dimension) {
        ClickDimension(at);
        UpdatePreview(at);
        return;
    }
    if (tool_ == Tool::Magnet || tool_ == Tool::SymbolFrame) {
        ClickCorners(at);
        return;
    }
    if (PlacesSymbol(tool_)) {
        ClickSymbol(at);
        UpdatePreview(at);
        return;
    }
    if (tool_ == Tool::Text) {
        drawing::Note note;
        note.at = at;
        note.height = 0.0; // As its style says
        SetTool(Tool::Select);
        emit NotePlaced(note);
        return;
    }
    if (tool_ == Tool::Leader && !clicks_.empty()) {
        drawing::Note note;
        note.view = toolView_;
        note.tip = clicks_.front();
        note.at = at;
        note.height = 0.0;
        SetTool(Tool::Select);
        emit NotePlaced(note);
        return;
    }
    const View* view = ToolView();
    if (!view) {
        view = ViewAt(at);
        if (!view) {
            emit Message(CurrentSheet().views.empty() ? tr("Add a base view first.") : tr("There is no view here."));
            return;
        }
        if (const QString why = WhyNotFrom(*view); !why.isEmpty()) {
            emit Message(why);
            return;
        }
        if (tool_ == Tool::Overlay) {
            const int id = view->id;
            SetTool(Tool::Select);
            SelectItem(id);
            emit OverlayWanted(id);
            return;
        }
        if (tool_ == Tool::HoleTable && GeometryOf(*view)->holes.empty()) {
            emit Message(tr("This view shows no round holes from the front."));
            return;
        }
        if (tool_ == Tool::Projected || tool_ == Tool::Section || tool_ == Tool::Break || tool_ == Tool::HoleTable) {
            toolView_ = view->id;
            Prompt();
            return;
        }
    }
    switch (tool_) {
    case Tool::Auxiliary:
        if (clicks_.empty()) {
            const auto geometry = GeometryOf(*view);
            const auto anchor = drawing::PickAnchor(*geometry, drawing::FromSheet(*view, at), Reach() / view->scale, view->hiddenLines);
            const auto* edge = anchor ? geometry->Find(anchor->body, anchor->edge) : nullptr;
            if (!edge || edge->kind != drawing::SourceEdge::Kind::Line) {
                emit Message(tr("Click a straight edge."));
                return;
            }
            toolView_ = view->id;
            clicks_ = {edge->start, edge->end};
            Prompt();
            return;
        }
        break;
    case Tool::Section:
        if (GoesOnCutting(at)) {
            const Vec2 next = SnapCut(*view, at);
            if (!clicks_.empty() && Length(Minus(next, clicks_.back())) * view->scale < 1.0) {
                return;
            }
            if (!clicks_.empty() && !drawing::MayCutTo(clicks_, next)) {
                emit Message(tr("The cutting line cannot turn back. Click further along it."));
                return;
            }
            clicks_.push_back(next);
            if (clicks_.size() > 2) {
                SetPreview(std::nullopt);
            }
            Prompt();
            Redraw();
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
        if (clicks_.size() < 2) {
            Vec2 next = drawing::FromSheet(*view, at);
            if (tool_ == Tool::Leader) {
                if (const auto anchor = AnchorAt(*view, at)) {
                    next = anchor->last;
                }
            } else if (!clicks_.empty()) {
                const Vec2 way = Minus(next, clicks_.front());
                if ((rectangularDetails_ ? std::min(std::abs(way.u), std::abs(way.v)) : Length(way)) * view->scale < 1.0) {
                    return;
                }
            }
            toolView_ = view->id;
            clicks_.push_back(next);
            Prompt();
            Redraw();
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

void DrawingCanvas::DragTo(Sheet& sheet, const Vec2& at) const {
    const Vec2 by = Minus(at, dragFrom_);
    if (drawing::FindView(sheet, selected_)) {
        drawing::MoveView(sheet, selected_, by);
    } else if (auto* dimension = drawing::FindDimension(sheet, selected_)) {
        const View& view = *drawing::FindView(sheet, dimension->view);
        const Vec2 text = drawing::ToSheet(view, dimension->textAt);
        dimension->textAt = drawing::FromSheet(view, {text.u + by.u, text.v + by.v});
    } else if (auto* note = drawing::FindNote(sheet, selected_)) {
        if (dragTip_) {
            note->tip = drawing::FromSheet(*drawing::FindView(sheet, note->view), at);
        } else {
            note->at = {note->at.u + by.u, note->at.v + by.v};
            Stick(sheet, note->id);
        }
    } else if (auto* symbol = drawing::FindSymbol(sheet, selected_)) {
        if (dragTip_) {
            symbol->tip = drawing::FromSheet(*drawing::FindView(sheet, symbol->view), at);
        } else {
            symbol->at = {symbol->at.u + by.u, symbol->at.v + by.v};
            Stick(sheet, symbol->id);
        }
    } else if (auto* table = drawing::FindTable(sheet, selected_)) {
        table->at = {table->at.u + by.u, table->at.v + by.v};
    } else if (auto* line = drawing::FindMagnet(sheet, selected_)) {
        if (dragPoint_ != 1) {
            line->from = {line->from.u + by.u, line->from.v + by.v};
        }
        if (dragPoint_ != 0) {
            line->to = {line->to.u + by.u, line->to.v + by.v};
        }
        for (const int id : dragPoint_ < 0 ? line->items : std::vector<int>{}) { // They go along with the whole line.
            auto* text = drawing::FindNote(sheet, id);
            auto* sign = drawing::FindSymbol(sheet, id);
            if (Vec2* place = text ? &text->at : sign ? &sign->at : nullptr) {
                *place = {place->u + by.u, place->v + by.v};
            }
        }
        drawing::PutOnMagnets(sheet);
    } else if (auto* picture = drawing::FindPicture(sheet, selected_)) {
        picture->at = {picture->at.u + by.u, picture->at.v + by.v};
    } else if (auto* sketch = drawing::FindSketch(sheet, selected_)) {
        const View* view = drawing::FindView(std::as_const(sheet), sketch->view);
        for (std::size_t i = 0; i < sketch->points.size(); ++i) {
            if (dragPoint_ >= 0 && static_cast<int>(i) != dragPoint_) {
                continue;
            }
            auto& p = sketch->points[i];
            const Vec2 place = view ? drawing::ToSheet(*view, p) : p;
            const Vec2 moved{place.u + by.u, place.v + by.v};
            p = view ? drawing::FromSheet(*view, moved) : moved;
        }
    }
}

void DrawingCanvas::Stick(Sheet& sheet, int item) const {
    const auto* note = drawing::FindNote(std::as_const(sheet), item);
    const auto* symbol = drawing::FindSymbol(std::as_const(sheet), item);
    if (note || symbol) {
        constexpr double kPull = 4.0; // mm
        drawing::StickTo(sheet, item, drawing::MagnetAt(sheet, note ? note->at : symbol->at, std::max(kPull, Reach())));
    }
}

// --- Mouse and keyboard ---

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

void DrawingCanvas::mousePressEvent(QMouseEvent* event) {
    setFocus();
    const Vec2 at = FromScreen(event->position());
    if (event->button() == Qt::MiddleButton) {
        panFrom_ = event->position();
        return;
    }
    if (placing_) {
        if (event->button() == Qt::LeftButton) {
            PressPlacing(event->position());
        } else if (event->button() == Qt::RightButton) {
            emit PlacingEnded(true);
        }
        return;
    }
    if (event->button() == Qt::RightButton) {
        if (CanFinishCuttingLine() || tool_ == Tool::Detail) {
            emit ToolMenuRequested(event->globalPosition().toPoint());
            return;
        }
        if (tool_ != Tool::Select) {
            SetTool(Tool::Select);
            return;
        }
        SelectItem(ItemAt(at));
        emit MenuRequested(event->globalPosition().toPoint());
        return;
    }
    if (event->button() != Qt::LeftButton) {
        return;
    }
    if (tool_ != Tool::Select) {
        Click(at);
        return;
    }
    if (preview_) {
        return; // A panel shows what it would do. It has to be closed first.
    }
    Press(event->position());
}

void DrawingCanvas::Press(const QPointF& position) {
    const Vec2 at = FromScreen(position);
    SelectItem(ItemAt(at));
    pressed_ = position;
    dragFrom_ = at;
    const auto tip = TipOf(selected_);
    dragTip_ = tip && Length(Minus(at, *tip)) < 1.5 * Reach();
    dragPoint_ = -1;
    if (const auto* line = drawing::FindMagnet(CurrentSheet(), selected_)) {
        const double first = Length(Minus(at, line->from));
        const double second = Length(Minus(at, line->to));
        dragPoint_ = std::min(first, second) > 1.2 * Reach() ? -1 : first < second ? 0 : 1;
    }
    if (const auto* sketch = drawing::FindSketch(CurrentSheet(), selected_); sketch && sketch->points.size() > 1) {
        const View* view = drawing::FindView(CurrentSheet(), sketch->view);
        double closest = 1.2 * Reach();
        for (std::size_t i = 0; i < sketch->points.size(); ++i) {
            const Vec2 place = view ? drawing::ToSheet(*view, sketch->points[i]) : sketch->points[i];
            if (const double distance = Length(Minus(at, place)); distance < closest) {
                closest = distance;
                dragPoint_ = static_cast<int>(i);
            }
        }
    }
}

void DrawingCanvas::mouseMoveEvent(QMouseEvent* event) {
    if (panFrom_) {
        PanBy(event->position() - *panFrom_);
        panFrom_ = event->position();
        return;
    }
    Move(event->position());
}

void DrawingCanvas::PanBy(const QPointF& distance) {
    origin_ += distance;
    fitted_ = false;
    Redraw();
}

void DrawingCanvas::Move(const QPointF& position) {
    if (placing_) {
        MovePlacing(position);
        return;
    }
    cursor_ = FromScreen(position);
    if (pressed_ && selected_ != 0) {
        if (!dragging_ && (position - *pressed_).manhattanLength() < QApplication::startDragDistance()) {
            return;
        }
        dragging_ = true;
        Drawing moved = editor_.Get();
        DragTo(moved.sheets[static_cast<std::size_t>(sheet_)], cursor_);
        SetPreview(std::move(moved));
        return;
    }
    if (tool_ == Tool::Select) {
        if (const int now = preview_ ? 0 : ItemAt(cursor_); now != hovered_) {
            hovered_ = now;
            Redraw();
        }
        return;
    }
    hovered_ = 0;
    hoveredAnchor_.reset();
    const View* view = ToolView() ? ToolView() : ViewAt(cursor_);
    if (toolView_ == 0 && view) {
        hovered_ = view->id;
    }
    if (tool_ == Tool::Dimension || (tool_ == Tool::Auxiliary && clicks_.empty()) || ((tool_ == Tool::Leader || PlacesSymbol(tool_)) && clicks_.empty()) ||
        (tool_ == Tool::HoleTable && toolView_ != 0 && clicks_.empty())) {
        hoveredAnchor_ = view && picked_.size() < 2 ? AnchorAt(*view, cursor_) : std::nullopt;
    } else if (view && (SetOf(tool_) || CenterOf(tool_))) {
        hoveredAnchor_ = AnchorAt(*view, cursor_);
    } else if (view && MeasuresFeature(tool_) && !BuildFeatureNote(cursor_)) {
        hoveredAnchor_ = FeatureAt(*view, cursor_);
    }
    UpdatePreview(cursor_);
    Redraw();
}

void DrawingCanvas::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() == Qt::MiddleButton) {
        panFrom_.reset();
        return;
    }
    if (event->button() != Qt::LeftButton) {
        return;
    }
    Release(event->position());
}

void DrawingCanvas::Release(const QPointF& position) {
    if (placing_) {
        ReleasePlacing();
        return;
    }
    pressed_.reset();
    if (std::exchange(dragging_, false)) {
        const Vec2 at = FromScreen(position);
        Edit(tr("Move"), [&](Drawing&, Sheet& sheet) { DragTo(sheet, at); });
    }
}

void DrawingCanvas::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() == Qt::MiddleButton) {
        FitAll();
        return;
    }
    if (tool_ != Tool::Select || placing_) {
        mousePressEvent(event); // Two quick clicks are two clicks.
        return;
    }
    if (event->button() == Qt::LeftButton) {
        OpenAt(event->position());
    }
}

void DrawingCanvas::OpenAt(const QPointF& position) {
    if (preview_) {
        return;
    }
    const Vec2 at = FromScreen(position);
    if (const int id = ItemAt(at); id != 0) {
        emit EditRequested(id);
        return;
    }
    const auto [low, high] = drawing::TitleBlockArea(CurrentSheet());
    if (at.u > low.u && at.v > low.v && at.u < high.u && at.v < high.v) {
        emit EditRequested(0);
    }
}

void DrawingCanvas::wheelEvent(QWheelEvent* event) {
    ZoomAt(event->position(), std::pow(1.0015, event->angleDelta().y()));
}

void DrawingCanvas::ZoomAt(const QPointF& at, double factor) {
    const double next = std::clamp(scale_ * factor, 0.1, 200.0);
    origin_ = at - (at - origin_) * (next / scale_);
    scale_ = next;
    fitted_ = false;
    Redraw();
}

// --- Touch ---

void DrawingCanvas::SetByTouch(bool on) {
    byTouch_ = on;
    if (fitted_) {
        FitAll();
    }
}

void DrawingCanvas::Tap(const QPointF& at) {
    if (placing_) {
        PressPlacing(at);
        ReleasePlacing();
        return;
    }
    if (tool_ == Tool::Select) {
        if (!preview_) {
            SelectItem(ItemAt(FromScreen(at)));
        }
        return;
    }
    cursor_ = FromScreen(at);
    Click(cursor_);
    ForgetHover();
}

void DrawingCanvas::DoubleTap(const QPointF& at) {
    if (tool_ == Tool::Select) {
        OpenAt(at);
    } else {
        Tap(at); // Two quick taps are two taps.
    }
}

void DrawingCanvas::DragStart(const QPointF& at) {
    if (placing_) {
        const auto frames = FramesOfPlacing();
        if (std::any_of(frames.begin(), frames.end(), [&](const QRectF& frame) { return frame.contains(at); })) {
            PressPlacing(at);
        } else {
            panFrom_ = at;
        }
    } else if (tool_ != Tool::Select) {
        Move(at); // Shows what lifting the finger will do.
    } else if (!preview_ && ItemAt(FromScreen(at)) != 0) {
        Press(at);
    } else {
        panFrom_ = at;
    }
}

void DrawingCanvas::DragMove(const QPointF& at) {
    if (panFrom_) {
        PanBy(at - *panFrom_);
        panFrom_ = at;
    } else {
        Move(at);
    }
}

void DrawingCanvas::DragEnd(const QPointF& at) {
    if (std::exchange(panFrom_, std::nullopt)) {
        return;
    }
    if (placing_) {
        ReleasePlacing();
        return;
    }
    if (tool_ == Tool::Select) {
        Release(at);
    } else {
        Tap(at);
    }
}

void DrawingCanvas::DragCancel(const QPointF&) {
    panFrom_.reset();
    pressed_.reset();
    ReleasePlacing();
    if (std::exchange(dragging_, false)) {
        SetPreview(std::nullopt);
    }
    ForgetHover();
}

void DrawingCanvas::ForgetHover() {
    hovered_ = 0;
    hoveredAnchor_.reset();
    Redraw();
}

void DrawingCanvas::keyPressEvent(QKeyEvent* event) {
    if (KeyWhilePlacing(event->key())) {
        return;
    }
    switch (event->key()) {
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (!FinishTool()) {
            QWidget::keyPressEvent(event);
        }
        return;
    case Qt::Key_Escape:
        Cancel();
        return;
    case Qt::Key_Delete:
    case Qt::Key_Backspace:
        DeleteSelected();
        return;
    default:
        QWidget::keyPressEvent(event);
        return;
    }
}

void DrawingCanvas::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (fitted_) {
        FitAll();
    }
    PlaceProgress();
}

// --- Painting ---

void DrawingCanvas::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    Paint(painter);
}

void DrawingCanvas::PaintCopy(QPainter& painter, const QSize& wanted) {
    if (size() != wanted) {
        resize(wanted);
        if (fitted_) {
            FitAll(); // A hidden widget hears of its new size only when it is shown.
        }
    }
    painter.setFont(font());
    Paint(painter);
}

void DrawingCanvas::Paint(QPainter& painter) {
    const Theme& theme = CurrentTheme();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.fillRect(rect(), theme.dark ? QColor(0x2b, 0x2f, 0x36) : byTouch_ ? QColor(0xe4, 0xe7, 0xeb) : QColor(0xb4, 0xbb, 0xc4));
    const QRectF paper(origin_, scale_ * QSizeF(graphics_.width, graphics_.height));
    painter.fillRect(paper.translated(3, 3), QColor(0, 0, 0, 60));
    // The paper is light in the dark theme too. On the desktop it is cream, as in Inventor. It prints white.
    painter.fillRect(paper, byTouch_ ? QColor(Qt::white) : QColor(0xfb, 0xfa, 0xee));

    // The colors have to be readable on white, whatever the theme is.
    const QColor chosen(0x0a, 0x6e, 0xd1);
    const QColor under(0x3d, 0x8f, 0xdd);
    const QColor lost(0xc4, 0x12, 0x9c);
    SheetLook look;
    look.lines = QColor(0x15, 0x17, 0x1a);
    look.annotation = QColor(0x24, 0x3f, 0x5f);
    look.thinnest = 1.0 / scale_;
    look.highlight = [&](int owner) {
        if (owner == 0) {
            return QColor();
        }
        if (owner == selected_) {
            return chosen;
        }
        if (owner == hovered_) {
            return under;
        }
        const bool isLost = std::find(graphics_.lost.begin(), graphics_.lost.end(), owner) != graphics_.lost.end();
        return isLost ? lost : QColor();
    };
    painter.save();
    painter.translate(origin_);
    painter.scale(scale_, scale_);
    PaintSheet(painter, graphics_, look);
    painter.restore();

    painter.setBrush(Qt::NoBrush);
    if (const View* view = drawing::FindView(CurrentSheet(), selected_); view && !preview_) {
        const auto geometry = GeometryOf(*view);
        painter.setPen(QPen(chosen, 1.0, Qt::DashLine));
        painter.drawRect(QRectF(ToScreen(drawing::ToSheet(*view, geometry->low)), ToScreen(drawing::ToSheet(*view, geometry->high)))
                             .normalized()
                             .adjusted(-8, -8, 8, 8));
    }
    // The frame that a view is dragged with
    if (const View* view = drawing::FindView(CurrentSheet(), hovered_); view && view->id != selected_ && !preview_) {
        painter.setPen(QPen(under, 1.0, Qt::DotLine));
        painter.drawRect(FrameAround(*view));
    }
    if (const auto& sheet = CurrentSheet(); sheet.views.empty() && sheet.tables.empty() && sheet.sketches.empty() && sheet.pictures.empty() && !preview_) {
        painter.setPen(QColor(0x5b, 0x64, 0x70));
        painter.drawText(paper, Qt::AlignCenter, tr("Use Base View to put the model on this sheet."));
    }

    const View* view = ToolView();
    if (tool_ == Tool::Section && view && !clicks_.empty() && !preview_) {
        QPolygonF line;
        for (const auto& p : clicks_) {
            line << ToScreen(drawing::ToSheet(*view, p));
        }
        if (GoesOnCutting(cursor_)) {
            line << ToScreen(drawing::ToSheet(*view, SnapCut(*view, cursor_)));
        }
        painter.setPen(QPen(chosen, 1.5, Qt::DashLine));
        painter.drawPolyline(line);
    }
    for (const auto& draft : CurrentSheet().views) {
        const auto geometry = draft.kind == ViewKind::Draft ? GeometryOf(draft) : nullptr;
        if (geometry && geometry->edges.empty()) { // Only on the screen, to show where to draw
            const QRectF place = QRectF(ToScreen(drawing::ToSheet(draft, geometry->low)), ToScreen(drawing::ToSheet(draft, geometry->high))).normalized();
            painter.setPen(QPen(QColor(0x5b, 0x64, 0x70), 1.0, Qt::DashLine));
            painter.drawRect(place);
            painter.drawText(place.adjusted(6, 6, -6, -6), static_cast<int>(Qt::AlignCenter) | static_cast<int>(Qt::TextWordWrap), tr("Draw here with Line, Rectangle, Circle or Arc."));
        }
    }
    if (view && (tool_ == Tool::Detail || tool_ == Tool::Leader) && clicks_.size() == 1) {
        const QPointF first = ToScreen(drawing::ToSheet(*view, clicks_[0]));
        painter.setPen(QPen(chosen, 1.5, Qt::DashLine));
        if (tool_ == Tool::Detail) {
            const QPointF way = ToScreen(cursor_) - first;
            const double radius = std::hypot(way.x(), way.y());
            if (rectangularDetails_) {
                painter.drawRect(QRectF(first - way, first + way).normalized());
            } else {
                painter.drawEllipse(first, radius, radius);
            }
        } else {
            painter.drawLine(first, ToScreen(cursor_));
        }
    }
    if (tool_ == Tool::Break && view && !clicks_.empty()) { // Marks what is left out.
        const auto geometry = GeometryOf(*view);
        const QPointF first = ToScreen(drawing::ToSheet(*view, clicks_[0]));
        const QPointF now = ToScreen(cursor_);
        const QRectF whole = QRectF(ToScreen(drawing::ToSheet(*view, geometry->low)), ToScreen(drawing::ToSheet(*view, geometry->high))).normalized().adjusted(-8, -8, 8, 8);
        const bool upright = std::abs(now.x() - first.x()) >= std::abs(now.y() - first.y());
        const QRectF part = upright ? QRectF(QPointF(first.x(), whole.top()), QPointF(now.x(), whole.bottom()))
                                    : QRectF(QPointF(whole.left(), first.y()), QPointF(whole.right(), now.y()));
        QColor tint = chosen;
        tint.setAlpha(50);
        painter.fillRect(part.normalized(), tint);
    }
    if (tool_ == Tool::Section && view && GoesOnCutting(cursor_)) {
        painter.setPen(QPen(chosen, 1.5));
        painter.drawRect(QRectF(ToScreen(drawing::ToSheet(*view, SnapCut(*view, cursor_))) - QPointF(4, 4), QSizeF(8, 8)));
    }
    PaintCut(painter, chosen);
    for (const auto& guide : graphics_.guides) {
        const bool isMarked = guide.owner == selected_ || guide.owner == hovered_;
        painter.setPen(QPen(guide.owner == selected_ ? chosen : isMarked ? under : QColor(0x35, 0x9a, 0x59), isMarked ? 2.0 : 1.2, Qt::DashDotLine));
        painter.drawLine(ToScreen(guide.from), ToScreen(guide.to));
    }
    if ((tool_ == Tool::Magnet || tool_ == Tool::SymbolFrame) && !clicks_.empty()) {
        painter.setPen(QPen(chosen, 1.5, Qt::DashLine));
        const QPointF first = ToScreen(clicks_.front());
        tool_ == Tool::Magnet ? painter.drawLine(first, ToScreen(SnapSketch(cursor_))) : painter.drawRect(QRectF(first, ToScreen(cursor_)).normalized());
    }
    const auto showAnchor = [&](const View& on, const Anchor& anchor) {
        const auto geometry = GeometryOf(on);
        const auto place = drawing::Locate(*geometry, anchor);
        const auto* edge = geometry->Find(anchor.body, anchor.edge);
        if (!place || !edge) {
            return;
        }
        if (place->kind == drawing::AnchorPlace::Kind::Point) {
            painter.setPen(QPen(chosen, 2.0));
            painter.drawRect(QRectF(ToScreen(drawing::ToSheet(on, place->from)) - QPointF(5, 5), QSizeF(10, 10)));
            return;
        }
        QPolygonF line;
        for (const auto& p : edge->points) {
            line << ToScreen(drawing::ToSheet(on, p));
        }
        painter.setPen(QPen(chosen, 3.0));
        painter.drawPolyline(line);
    };
    if (view) {
        for (const auto& anchor : picked_) {
            showAnchor(*view, anchor);
        }
    }
    const View* hoverView = view ? view : ViewAt(cursor_);
    if (hoverView && hoveredAnchor_) {
        showAnchor(*hoverView, *hoveredAnchor_);
    }
    PaintPlacing(painter);
}

} // namespace spark3d::ui::desktop
