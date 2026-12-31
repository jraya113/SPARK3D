// Making dimensions, symbols, center marks and sketches with clicks.
#include "drawing_canvas.hpp"

#include "drawing_canvas_parts.hpp"
#include "spark3d/drawing/arrange.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using drawing::Anchor;
using drawing::AnchorKind;
using drawing::Drawing;
using drawing::Sheet;
using drawing::View;
using drawing::ViewKind;
using kernel::Vec2;

namespace {

/// The unit vector at a right angle to a line, on the side where `at` is.
Vec2 Across(const Vec2& from, const Vec2& to, const Vec2& at) {
    const Vec2 along = Minus(to, from);
    const double length = std::max(Length(along), 1.0e-9);
    const Vec2 normal{-along.v / length, along.u / length};
    const Vec2 way = Minus(at, from);
    const double side = way.u * normal.u + way.v * normal.v >= 0.0 ? 1.0 : -1.0;
    return {side * normal.u, side * normal.v};
}

bool IsSame(const Anchor& a, const Anchor& b) {
    return a.body == b.body && a.edge == b.edge && a.kind == b.kind;
}

} // namespace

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

} // namespace spark3d::ui::desktop
