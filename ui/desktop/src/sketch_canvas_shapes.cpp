#include "sketch_canvas.hpp"

#include "theme.hpp"

#include "spark3d/viewport/measurement.hpp"

#include <QCoreApplication>
#include <QPainterPath>
#include <QKeyEvent>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <map>

namespace spark3d::ui::desktop {

namespace {

using kernel::Vec2;
using sketch::Shape;

constexpr double kTooNear = 2.0; // Pixels between two clicks that count as one
constexpr double kPointReach = 9.0;
constexpr double kArcStart = 12.0; // Pixels until the direction of a drag is clear

double Distance(const QPointF& a, const QPointF& b) {
    return std::hypot(a.x() - b.x(), a.y() - b.y());
}

QString Number(double value) {
    QString text = QString::number(value, 'f', 2);
    while (text.endsWith(QLatin1Char('0'))) {
        text.chop(1);
    }
    if (text.endsWith(QLatin1Char('.'))) {
        text.chop(1);
    }
    return text == QStringLiteral("-0") ? QStringLiteral("0") : text;
}

} // namespace

std::optional<double> SketchCanvas::PlainNumber(QString text) {
    bool isNumber = false;
    text = text.trimmed();
    const double value = text.replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&isNumber);
    return isNumber && std::isfinite(value) ? std::optional(value) : std::nullopt;
}

std::optional<Shape> SketchCanvas::ShapeOf(Tool tool) {
    switch (tool) {
    case Tool::Line: return Shape::Line;
    case Tool::Circle: return Shape::CircleCenter;
    case Tool::CircleTwoPoint: return Shape::CircleTwoPoint;
    case Tool::CircleThreePoint: return Shape::CircleThreePoint;
    case Tool::CircleTangent: return Shape::CircleTangent;
    case Tool::Ellipse: return Shape::Ellipse;
    case Tool::Arc: return Shape::ArcCenter;
    case Tool::ArcThrough: return Shape::ArcThreePoint;
    case Tool::ArcTangent: return Shape::ArcTangent;
    case Tool::Rect: return Shape::RectTwoPoint;
    case Tool::RectThreePoint: return Shape::RectThreePoint;
    case Tool::RectCenter: return Shape::RectCenter;
    case Tool::RectThreePointCenter: return Shape::RectThreePointCenter;
    case Tool::Slot: return Shape::SlotCenters;
    case Tool::SlotOverall: return Shape::SlotOverall;
    case Tool::SlotCenterPoint: return Shape::SlotCenterPoint;
    case Tool::SlotThreePointArc: return Shape::SlotThreePointArc;
    case Tool::SlotCenterArc: return Shape::SlotCenterArc;
    case Tool::Polygon: return Shape::Polygon;
    default: return std::nullopt;
    }
}

std::optional<Shape> SketchCanvas::CurrentShape() const {
    return arcDrag_ ? Shape::ArcTangent : ShapeOf(tool_);
}

void SketchCanvas::TryArcDrag() {
    if (tool_ != Tool::Line || arcDrag_ || drawingByDrag_ || clicks_.size() != 1 || HasTyped() ||
        Distance(ToScreen(clicks_[0].at), pressed_) > reach_ * kPointReach || Distance(cursor_, pressed_) < kArcStart) {
        return;
    }
    const auto beyond = sketch::DirectionBeyond(editor_.Data(), clicks_[0].point);
    const auto at = ToSketch(cursor_);
    if (!beyond || !at) {
        return;
    }
    const Vec2 way{at->u - clicks_[0].at.u, at->v - clicks_[0].at.v};
    const double along = way.u * beyond->u + way.v * beyond->v;
    const double across = way.v * beyond->u - way.u * beyond->v;
    arcDrag_ = true;
    options_.square = std::abs(across) > std::abs(along);
    emit Message(options_.square ? tr("Drag to the end of the arc. It leaves at a right angle.")
                                 : tr("Drag to the end of the arc. It continues the line smoothly."));
}

QString SketchCanvas::Prompt() const {
    const auto shape = CurrentShape();
    if (!shape) {
        return {};
    }
    const QString center = tr("Click the center.");
    const QString start = tr("Click the start.");
    const QString end = tr("Click the end.");
    const QString width = tr("Click a point on the side, for the width.");
    const QString startCenter = tr("Click the center of the first end.");
    const QString endCenter = tr("Click the center of the other end.");
    QStringList steps;
    switch (*shape) {
    case Shape::Line: steps = {start, tr("Click the end, or type a length and an angle.")}; break;
    case Shape::CircleCenter: steps = {center, tr("Click a point on the circle, or type the diameter.")}; break;
    case Shape::CircleTwoPoint: steps = {tr("Click a point on the circle."), tr("Click the point across from it.")}; break;
    case Shape::CircleThreePoint:
        steps = {tr("Click the first of three points on the circle."), tr("Click the second point."), tr("Click the third point.")};
        break;
    case Shape::CircleTangent:
        steps = {tr("Click the first of three lines that the circle touches."), tr("Click the second line."), tr("Click the third line.")};
        break;
    case Shape::Ellipse: steps = {center, tr("Click the end of one axis."), tr("Click a point at the other width.")}; break;
    case Shape::ArcThreePoint: steps = {start, end, tr("Click a point between them, or type the radius.")}; break;
    case Shape::ArcTangent: steps = {tr("Click the end of a line or an arc to continue it."), end}; break;
    case Shape::ArcCenter: steps = {center, start, end}; break;
    case Shape::RectTwoPoint: steps = {tr("Click a corner."), tr("Click the opposite corner, or type the width and height.")}; break;
    case Shape::RectThreePoint:
        steps = {tr("Click a corner."), tr("Click the next corner."), tr("Click a point on the opposite side.")};
        break;
    case Shape::RectCenter: steps = {center, tr("Click a corner, or type the width and height.")}; break;
    case Shape::RectThreePointCenter:
        steps = {center, tr("Click the middle of one side."), tr("Click a point on the side next to it.")};
        break;
    case Shape::SlotCenters: steps = {startCenter, endCenter, width}; break;
    case Shape::SlotOverall: steps = {tr("Click one end of the slot."), tr("Click the other end."), width}; break;
    case Shape::SlotCenterPoint: steps = {tr("Click the middle of the slot."), tr("Click the center of one end."), width}; break;
    case Shape::SlotThreePointArc: steps = {startCenter, endCenter, tr("Click a point on the arc between them."), width}; break;
    case Shape::SlotCenterArc: steps = {tr("Click the center of the arc."), startCenter, endCenter, width}; break;
    case Shape::Polygon:
        steps = {center, options_.circumscribed ? tr("Click the middle of a side.") : tr("Click a corner.")};
        break;
    }
    return steps.value(static_cast<int>(clicks_.size()));
}

// --- Sizes that are typed ---

std::vector<sketch::ShapeSize> SketchCanvas::NextSizes(const Vec2& at) const {
    std::vector<Vec2> places;
    for (const auto& click : clicks_) {
        places.push_back(click.at);
    }
    auto sizes = sketch::SizesOf(*CurrentShape(), places, at);
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        if (IsMirrored(i, sizes[i].isAngle)) {
            sizes[i].value = sizes[i].isAngle ? std::remainder(180.0 - sizes[i].value, 360.0) : 0.0 - sizes[i].value;
        }
    }
    return sizes;
}

bool SketchCanvas::IsMirrored(std::size_t size, bool isAngle) const {
    return fromBehind_ && (isAngle ? size == 1 : size == 0 && clicks_.empty());
}

bool SketchCanvas::HasTyped() const {
    return std::any_of(typed_.begin(), typed_.end(), [](const auto& text) { return !text.isEmpty(); });
}

std::optional<SketchCanvas::TypedSize> SketchCanvas::ReadSize(QString text, bool isAngle) const {
    using document::LengthUnit;
    text = text.trimmed();
    if (text.isEmpty()) {
        return std::nullopt;
    }
    if (isAngle && text.endsWith(QChar(0x00B0))) {
        text.chop(1);
    }
    if (const auto number = PlainNumber(text)) {
        return TypedSize{*number * (isAngle ? 1.0 : document::MillimetersIn(unit_)), {}};
    }
    QString formula = text;
    bool keepsFormula = true;
    if (!isAngle) {
        for (const auto unit : {LengthUnit::Millimeter, LengthUnit::Inch}) {
            const QString symbol = QLatin1String(document::SymbolOf(unit));
            if (const auto number = text.endsWith(symbol) ? PlainNumber(text.chopped(symbol.size())) : std::nullopt) {
                return TypedSize{*number * document::MillimetersIn(unit), {}};
            }
        }
        const auto length = document::ParseLength(text.toStdString(), unit_, evaluator_.KindOf());
        if (!length) {
            return std::nullopt;
        }
        formula = QString::fromStdString(length->formula);
        // Without a parameter, "1/2 in" is just a number.
        keepsFormula = length->isLinked || (unit_ == LengthUnit::Millimeter && !length->hasUnits);
    }
    const auto value = evaluator_ ? evaluator_(formula) : std::nullopt;
    return value ? std::optional(TypedSize{*value, keepsFormula ? formula.toStdString() : std::string()}) : std::nullopt;
}

std::vector<std::optional<SketchCanvas::TypedSize>> SketchCanvas::ReadSizes() const {
    std::vector<std::optional<TypedSize>> out;
    if (typed_.empty() || !ShapeOf(tool_)) {
        return out;
    }
    const auto sizes = NextSizes({});
    for (std::size_t i = 0; i < typed_.size(); ++i) {
        const bool isAngle = i < sizes.size() && sizes[i].isAngle;
        auto size = ReadSize(typed_[i], isAngle);
        if (size && IsMirrored(i, isAngle)) {
            size->value = (isAngle ? 180.0 : 0.0) - size->value;
            size->formula = size->formula.empty() ? std::string() : (isAngle ? "180-(" : "-(") + size->formula + ")";
        }
        out.push_back(std::move(size));
    }
    return out;
}

std::vector<std::optional<double>> SketchCanvas::TypedValues() const {
    std::vector<std::optional<double>> values;
    for (const auto& size : ReadSizes()) {
        values.push_back(size ? std::optional(size->value) : std::nullopt);
    }
    return values;
}

bool SketchCanvas::TakesKey(const QKeyEvent& event) const {
    if (!CurrentShape() || (event.modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))) {
        return false;
    }
    const bool hasSizes = !NextSizes({}).empty();
    switch (event.key()) {
    case Qt::Key_Tab:
    case Qt::Key_Backtab: return hasSizes;
    case Qt::Key_Return:
    case Qt::Key_Enter: return HasTyped();
    case Qt::Key_Backspace: return HasTyped();
    default: break;
    }
    const QString text = event.text();
    if (!hasSizes || text.isEmpty() || !text[0].isPrint()) {
        return false;
    }
    // A formula can go on with letters, but it starts with a digit, a sign or a bracket, because
    // letters alone start other tools.
    const bool goesOn = field_ < typed_.size() && !typed_[field_].isEmpty();
    return goesOn || text[0].isDigit() || QStringLiteral(".,-(=").contains(text[0]);
}

void SketchCanvas::TypeKey(const QKeyEvent& event) {
    const std::size_t count = NextSizes({}).size();
    typed_.resize(count);
    field_ = std::min(field_, count - 1);
    switch (event.key()) {
    case Qt::Key_Tab: field_ = (field_ + 1) % count; break;
    case Qt::Key_Backtab: field_ = (field_ + count - 1) % count; break;
    case Qt::Key_Return:
    case Qt::Key_Enter: TakeClick(cursor_); return;
    case Qt::Key_Backspace: typed_[field_].chop(1); break;
    default:
        if (typed_[field_].isEmpty() && event.text() == QStringLiteral("=")) {
            break; // As in a spreadsheet, but the sign is not needed.
        }
        if (!HasTyped()) {
            sizesAt_ = CornerOfSizes(Aim(cursor_).at);
        }
        typed_[field_] += event.text();
    }
    if (!HasTyped()) {
        sizesAt_.reset();
    }
    update();
}

QStringList SketchCanvas::ShownSizes() const {
    QStringList shown;
    if (!CurrentShape()) {
        return shown;
    }
    const auto sizes = NextSizes(Aim(cursor_).at);
    for (std::size_t i = 0; i < sizes.size(); ++i) {
        const bool isTyped = i < typed_.size() && !typed_[i].isEmpty();
        const QString number = sizes[i].isAngle                       ? Number(sizes[i].value) + QChar(0x00B0)
                               : unit_ == document::LengthUnit::Inch ? viewport::LengthText(sizes[i].value, unit_)
                                                                     : Number(sizes[i].value) + QStringLiteral(" mm");
        shown << QCoreApplication::translate("SketchSizes", sizes[i].label.c_str()) + QLatin1Char(' ') +
                     (isTyped ? typed_[i] : number);
    }
    return shown;
}

// --- Clicks ---

SketchCanvas::Snap SketchCanvas::Aim(const QPointF& screen) const {
    Snap snap = SnapAt(screen);
    const auto sizes = NextSizes(snap.at);
    if (clicks_.size() == 1 && sizes.size() == 2 && sizes[1].isAngle) {
        snap = Straightened(snap);
    }
    if (tool_ == Tool::CircleTangent) {
        return {ToSketch(screen).value_or(Vec2{}), 0, CurveAt(screen)};
    }
    const auto typed = TypedValues();
    if (std::none_of(typed.begin(), typed.end(), [](const auto& value) { return value.has_value(); })) {
        return snap;
    }
    std::vector<Vec2> places;
    for (const auto& click : clicks_) {
        places.push_back(click.at);
    }
    const auto place = sketch::PlaceOf(*CurrentShape(), places, snap.at, typed);
    if (!place) {
        return snap;
    }
    Snap out{*place};
    out.origin = clicks_.empty() && place->u == 0.0 && place->v == 0.0;
    return out;
}

void SketchCanvas::EndShape() {
    clicks_.clear();
    sizes_.clear();
    typed_.clear();
    sizesAt_.reset();
    field_ = 0;
    arcDrag_ = false;
    options_.square = false;
}

void SketchCanvas::TakeClick(const QPointF& screen) {
    const Shape shape = *CurrentShape();
    const auto values = TypedValues();
    const auto typedSizes = ReadSizes();
    std::vector<Vec2> places;
    for (const auto& click : clicks_) {
        places.push_back(click.at);
    }
    for (std::size_t i = 0; i < typed_.size(); ++i) {
        if (!typed_[i].isEmpty() && !values[i]) {
            emit Message(tr("\"%1\" is not a size.").arg(typed_[i]));
            field_ = i;
            update();
            return;
        }
    }
    if (HasTyped() && !sketch::PlaceOf(shape, places, SnapAt(screen).at, values)) {
        emit Message(tr("The shape cannot have this size."));
        return;
    }
    const Snap click = Aim(screen);
    if (!HasTyped() && !clicks_.empty() && tool_ != Tool::CircleTangent && Pixels(clicks_.back().at, click.at) < kTooNear) {
        return;
    }
    const auto* curve = document::FindCurve(editor_.Data(), click.curve);
    if (tool_ == Tool::CircleTangent && (!curve || curve->kind != kernel::SketchCurveKind::Line)) {
        emit Message(tr("Click a line."));
        return;
    }
    if (tool_ == Tool::ArcTangent && clicks_.empty() && click.point == 0) {
        emit Message(tr("Click the end of a line or an arc. The new arc continues it."));
        return;
    }
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (typedSizes[i]) {
            sizes_.push_back({clicks_.size(), i, typedSizes[i]->value, typedSizes[i]->formula});
        }
    }
    clicks_.push_back(click);
    typed_.clear();
    sizesAt_.reset();
    field_ = 0;
    if (clicks_.size() < sketch::ClicksOf(shape)) {
        emit Message(Prompt());
        update();
        return;
    }
    int last = 0;
    options_.construction = construction_;
    const bool wasClosed = document::IsClosedProfile(editor_.Data());
    if (!Done(sketch::DrawShape(editor_, shape, clicks_, options_, sizes_, &last))) {
        clicks_.pop_back(); // The last click can be made again.
        std::erase_if(sizes_, [&](const auto& size) { return size.click == clicks_.size(); });
        return;
    }
    EndShape();
    if (tool_ == Tool::Line && !drawingByDrag_ && click.point == 0 && last != 0) {
        // The next line continues here, until one ends on a point that was already there.
        clicks_.push_back({document::FindPoint(editor_.Data(), last)->at, last});
        emit Message(tr("Click the end of the next line, or drag from here for an arc. Press Esc to stop."));
    }
    if (!wasClosed && document::IsClosedProfile(editor_.Data())) {
        EnlargeSmallShape();
    }
    update();
    emit ShapePlaced();
}

void SketchCanvas::EnlargeSmallShape() {
    constexpr double kSmall = 120.0; // Pixels. In less room, the sizes and signs cover each other.
    if (!around_.empty() || !FacesSketch()) {
        return;
    }
    QPolygonF drawn;
    for (const auto& curve : editor_.Data().curves) {
        if (!sketch::SketchEditor::IsAxisLine(curve)) {
            for (const auto& at : kernel::SampleCurve(document::GeometryOf(editor_.Data(), curve), 24)) {
                drawn << ToScreen(at);
            }
        }
    }
    const QRectF room = drawn.boundingRect();
    if (std::max(room.width(), room.height()) < kSmall) {
        FitAll();
    }
}

// --- Painting ---

void SketchCanvas::DrawShapePreview(QPainter& painter, const Snap& end) const {
    if (clicks_.empty()) {
        return;
    }
    const Shape shape = *CurrentShape();
    auto clicks = clicks_;
    clicks.push_back(end);
    painter.setPen(QPen(CurrentTheme().accent, 1.5, Qt::DashLine));
    const auto draw = [&](Shape wanted) {
        // Only what the new arc or circle touches is needed of the sketch.
        document::SketchData around;
        if (wanted == Shape::ArcTangent || wanted == Shape::CircleTangent) {
            around = editor_.Data();
            around.constraints.clear();
        }
        const int firstNew = around.nextId;
        auto preview = sketch::SketchEditor::Preview(std::move(around));
        auto places = clicks;
        if (wanted != Shape::ArcTangent && wanted != Shape::CircleTangent) {
            for (auto& click : places) {
                click = {click.at};
            }
        }
        if (!sketch::DrawShape(preview, wanted, places, options_, sizes_).empty()) {
            return false;
        }
        for (const auto& curve : preview.Data().curves) {
            if (curve.id >= firstNew && (!curve.construction || options_.construction)) {
                DrawCurve(painter, document::GeometryOf(preview.Data(), curve));
            }
        }
        return true;
    };
    bool isDrawn = false;
    if (clicks.size() == sketch::ClicksOf(shape)) {
        isDrawn = draw(shape);
    } else if (clicks.size() == 3 && shape == Shape::SlotThreePointArc) {
        isDrawn = draw(Shape::ArcThreePoint);
    } else if (clicks.size() == 3 && shape == Shape::SlotCenterArc) {
        isDrawn = draw(Shape::ArcCenter);
    }
    if (!isDrawn && shape != Shape::CircleTangent) {
        std::vector<Vec2> through;
        for (const auto& click : clicks) {
            through.push_back(click.at);
        }
        painter.drawPath(PathThrough(through));
    }
    painter.setPen(Qt::NoPen);
    painter.setBrush(CurrentTheme().accent);
    for (const auto& click : clicks_) {
        painter.drawEllipse(ToScreen(click.at), 3.0, 3.0);
    }
    painter.setBrush(Qt::NoBrush);
}

QFont SketchCanvas::SizeFont() const {
    QFont bold = font(); // Typed sizes are bold, which is wider.
    bold.setBold(true);
    return bold;
}

QSizeF SketchCanvas::RoomOfSize() const {
    const QFontMetricsF metrics(SizeFont());
    double wide = 0.0;
    for (const auto& text : ShownSizes()) {
        wide = std::max(wide, metrics.horizontalAdvance(text) + 14.0);
    }
    return {wide, metrics.height() + 6.0};
}

QPointF SketchCanvas::CornerOfSizes(const Vec2& at) const {
    // Beside the pointer, and within the view.
    const QSizeF room = RoomOfSize();
    QPointF corner = ToScreen(at) + QPointF(18.0, 18.0);
    corner.setX(std::clamp(corner.x(), 2.0, std::max(width() - room.width() - 2.0, 2.0)));
    corner.setY(std::clamp(corner.y(), 2.0, std::max(height() - room.height() * static_cast<double>(ShownSizes().size()) - 2.0, 2.0)));
    return corner;
}

bool SketchCanvas::ChooseSize(const QPointF& screen) {
    if (!sizesAt_ || !CurrentShape()) {
        return false;
    }
    const QSizeF room = RoomOfSize();
    const QPointF inside = screen - *sizesAt_;
    const auto row = static_cast<std::size_t>(std::max(0.0, inside.y() / room.height()));
    if (inside.x() < 0.0 || inside.y() < 0.0 || inside.x() > room.width() || row >= typed_.size()) {
        return false;
    }
    field_ = row;
    update();
    return true;
}

void SketchCanvas::DrawSizes(QPainter& painter, const Vec2& at) const {
    if (clicks_.empty() && !underMouse() && !HasTyped()) {
        return; // Nothing points at a place yet.
    }
    const QStringList sizes = ShownSizes();
    const QSizeF room = RoomOfSize();
    const QPointF corner = sizesAt_.value_or(CornerOfSizes(at));
    const Theme& theme = CurrentTheme();
    for (qsizetype i = 0; i < sizes.size(); ++i) {
        const auto index = static_cast<std::size_t>(i);
        const bool isTyped = index < typed_.size() && !typed_[index].isEmpty();
        const bool isActive = index == field_ && !clicks_.empty();
        const QRectF box(corner.x(), corner.y() + room.height() * static_cast<double>(i), room.width(), room.height() - 2.0);
        painter.setPen(QPen(isActive ? theme.accent : theme.border, isActive ? 1.6 : 1.0));
        painter.setBrush(theme.field);
        painter.drawRect(box);
        QFont bold = font();
        bold.setBold(isTyped);
        painter.setFont(bold);
        painter.setPen(theme.text);
        painter.drawText(box.adjusted(6.0, 0.0, -2.0, 0.0), Qt::AlignVCenter | Qt::AlignLeft, sizes[i]);
        if (isActive && isTyped) {
            const double caret = box.left() + 7.0 + QFontMetricsF(bold).horizontalAdvance(sizes[i]);
            painter.drawLine(QPointF(caret, box.top() + 4.0), QPointF(caret, box.bottom() - 4.0));
        }
    }
    painter.setFont(font());
    painter.setBrush(Qt::NoBrush);
}

} // namespace spark3d::ui::desktop
