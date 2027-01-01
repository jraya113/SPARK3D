#include "sketch_canvas.hpp"

#include "theme.hpp"

#include "spark3d/sketch/sketch_first_size.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QLineEdit>
#include <QPainter>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using document::SketchConstraint;
using document::SketchConstraintKind;
using kernel::Vec2;

constexpr double kGap = 22.0; // Pixels between a line and its size, until the size is moved

QString InInches(double mm) {
    using document::LengthUnit;
    return viewport::NumberText(mm / document::MillimetersIn(LengthUnit::Inch), document::DecimalsFor(mm, LengthUnit::Inch));
}

Vec2 Plus(const Vec2& a, const Vec2& b) {
    return {a.u + b.u, a.v + b.v};
}
Vec2 Minus(const Vec2& a, const Vec2& b) {
    return {a.u - b.u, a.v - b.v};
}
Vec2 Times(const Vec2& a, double factor) {
    return {a.u * factor, a.v * factor};
}
double Dot(const Vec2& a, const Vec2& b) {
    return a.u * b.u + a.v * b.v;
}
double Length(const Vec2& a) {
    return std::hypot(a.u, a.v);
}
Vec2 Unit(const Vec2& a) {
    const double length = Length(a);
    return length > 1.0e-9 ? Times(a, 1.0 / length) : Vec2{1.0, 0.0};
}

/// Where two lines cross. Nothing for parallel ones.
std::optional<Vec2> Crossing(const std::vector<Vec2>& a, const std::vector<Vec2>& b) {
    const Vec2 p = Minus(a[1], a[0]);
    const Vec2 q = Minus(b[1], b[0]);
    const double across = p.u * q.v - p.v * q.u;
    if (std::abs(across) < 1.0e-9 * std::max(Length(p) * Length(q), 1.0e-9)) {
        return std::nullopt;
    }
    const Vec2 gap = Minus(b[0], a[0]);
    return Plus(a[0], Times(p, (gap.u * q.v - gap.v * q.u) / across));
}

} // namespace

Vec2 SketchCanvas::MiddleOf(const SketchConstraint& dimension) const {
    const auto& drawn = editor_.Data();
    const auto at = [&](std::size_t i) { return document::FindPoint(drawn, dimension.points[i])->at; };
    const auto shape = [&](std::size_t i) {
        return document::GeometryOf(drawn, *document::FindCurve(drawn, dimension.curves[i])).points;
    };
    switch (dimension.kind) {
    case SketchConstraintKind::PointLineDistance: {
        const auto line = shape(0);
        const Vec2 along = Unit(Minus(line[1], line[0]));
        const Vec2 foot = Plus(line[0], Times(along, Dot(Minus(at(0), line[0]), along)));
        return Times(Plus(at(0), foot), 0.5);
    }
    case SketchConstraintKind::LineDiameter: {
        const auto line = shape(0);
        const Vec2 along = Unit(Minus(line[1], line[0]));
        return Plus(line[0], Times(along, Dot(Minus(at(0), line[0]), along)));
    }
    case SketchConstraintKind::Angle: {
        const auto a = shape(0);
        const auto b = shape(1);
        return Crossing(a, b).value_or(Times(Plus(a[0], b[0]), 0.5));
    }
    case SketchConstraintKind::Radius:
    case SketchConstraintKind::Diameter: return shape(0)[0];
    default: return Times(Plus(at(0), at(1)), 0.5);
    }
}

namespace {

kernel::ProfileCurve Shape(std::size_t i, const document::SketchData& drawn, const SketchConstraint& dimension) {
    return document::GeometryOf(drawn, *document::FindCurve(drawn, dimension.curves[i]));
}

} // namespace

void SketchCanvas::LayOutAngle(const SketchConstraint& dimension, Vec2& label, const Vec2& middle, SketchCanvas::SizeDrawing& out,
                               const document::SketchData& drawn) const {
    const auto a = Shape(0, drawn, dimension).points;
    const auto b = Shape(1, drawn, dimension).points;
    if (!dimension.placed) {
        label = Times(Plus(Plus(a[0], a[1]), Plus(b[0], b[1])), 0.25);
    }
    const Vec2 away = Minus(label, middle);
    const double radius = Length(away);
    Vec2 from = Times(Unit(Minus(a[1], a[0])), dimension.flipped ? -1.0 : 1.0);
    Vec2 to = Unit(Minus(b[1], b[0]));
    if (Dot(away, Plus(from, to)) < 0.0) { // The same angle on the other side of the corner
        from = Times(from, -1.0);
        to = Times(to, -1.0);
    }
    const double start = std::atan2(from.v, from.u);
    const double sweep = std::remainder(std::atan2(to.v, to.u) - start, 2.0 * std::numbers::pi);
    constexpr int kSteps = 32;
    for (int i = 0; i <= kSteps; ++i) {
        const double angle = start + sweep * i / kSteps;
        const QPointF on = ToScreen(Plus(middle, {radius * std::cos(angle), radius * std::sin(angle)}));
        i == 0 ? out.lines.moveTo(on) : out.lines.lineTo(on);
    }
}

SketchCanvas::SizeDrawing SketchCanvas::LayOut(const SketchConstraint& dimension) const {
    const auto& drawn = editor_.Data();
    const auto at = [&](std::size_t i) { return document::FindPoint(drawn, dimension.points[i])->at; };
    SizeDrawing out;
    const Vec2 middle = MiddleOf(dimension);
    Vec2 label = Plus(middle, dimension.place);
    const auto line = [&](const Vec2& a, const Vec2& b) {
        out.lines.moveTo(ToScreen(a));
        out.lines.lineTo(ToScreen(b));
    };
    // The line between the arrows, `along` a direction and through the text, and the lines that
    // lead to it from what is measured.
    const auto between = [&](const Vec2& a, const Vec2& b, const Vec2& along) {
        const Vec2 footA = Plus(label, Times(along, Dot(Minus(a, label), along)));
        const Vec2 footB = Plus(label, Times(along, Dot(Minus(b, label), along)));
        line(a, footA);
        line(b, footB);
        line(footA, footB);
        const double from = Dot(Minus(footA, label), along);
        const double to = Dot(Minus(footB, label), along);
        if (from * to > 0.0) { // The text is beside the arrows.
            line(std::abs(from) < std::abs(to) ? footA : footB, label);
        }
    };
    switch (dimension.kind) {
    case SketchConstraintKind::Distance:
        if (!dimension.placed) {
            // Always the same distance on the screen, to the right of the way from one end to the other
            const QPointF from = ToScreen(at(0));
            const QPointF to = ToScreen(at(1));
            const QPointF way = to - from;
            const double length = std::max(std::hypot(way.x(), way.y()), 1.0);
            const QPointF side(way.y() / length, -way.x() / length);
            out.label = 0.5 * (from + to) + kGap * side;
            for (const QPointF& end : {from, to}) {
                out.lines.moveTo(end + 3.0 * side);
                out.lines.lineTo(end + (kGap + 4.0) * side);
            }
            out.lines.moveTo(from + kGap * side);
            out.lines.lineTo(to + kGap * side);
            return out;
        }
        between(at(0), at(1), Unit(Minus(at(1), at(0))));
        break;
    case SketchConstraintKind::HorizontalDistance: between(at(0), at(1), {1.0, 0.0}); break;
    case SketchConstraintKind::VerticalDistance: between(at(0), at(1), {0.0, 1.0}); break;
    case SketchConstraintKind::PointLineDistance: {
        const Vec2 foot = Minus(Times(middle, 2.0), at(0));
        between(at(0), foot, Unit(Minus(foot, at(0))));
        break;
    }
    case SketchConstraintKind::LineDiameter: {
        const Vec2 across = Minus(Times(middle, 2.0), at(0)); // The same place on the other side of the line
        between(at(0), across, Unit(Minus(across, at(0))));
        break;
    }
    case SketchConstraintKind::Angle: {
        LayOutAngle(dimension, label, middle, out, drawn);
        break;
    }
    case SketchConstraintKind::Radius:
    case SketchConstraintKind::Diameter: {
        if (!dimension.placed) {
            out.label = ToScreen(middle) + QPointF(0.0, -14.0);
            return out;
        }
        const auto round = Shape(0, drawn, dimension);
        const double radius = round.kind == kernel::SketchCurveKind::Circle ? round.radius
                                                                            : Length(Minus(round.points[1], round.points[0]));
        const Vec2 way = Unit(dimension.place);
        line(dimension.kind == SketchConstraintKind::Radius ? middle : Minus(middle, Times(way, radius)), Plus(middle, Times(way, std::max(radius, Length(dimension.place)))));
        break;
    }
    default: break;
    }
    out.label = ToScreen(label);
    return out;
}

QString SketchCanvas::SizeText(const SketchConstraint& dimension) const {
    const bool inInches = unit_ == document::LengthUnit::Inch && dimension.kind != SketchConstraintKind::Angle;
    QString text = inInches ? InInches(dimension.value) : QString::number(dimension.value, 'f', 2);
    if (dimension.kind == SketchConstraintKind::Diameter || dimension.kind == SketchConstraintKind::LineDiameter) {
        text.prepend(QChar(0x2300));
    } else if (dimension.kind == SketchConstraintKind::Radius) {
        text.prepend(QLatin1Char('R'));
    } else if (dimension.kind == SketchConstraintKind::Angle) {
        text.append(QChar(0x00B0));
    }
    if (!dimension.formula.empty()) {
        text.prepend(QStringLiteral("fx: ")); // As in the parameters
    }
    return dimension.driven ? QLatin1Char('(') + text + QLatin1Char(')') : text;
}

std::optional<SketchConstraint> SketchCanvas::DimensionAt(const Vec2& at) const {
    const auto found = editor_.DimensionOf(selection_);
    if (!found) {
        return std::nullopt;
    }
    SketchConstraint out = found->constraint;
    if (out.kind == SketchConstraintKind::Distance) {
        const Vec2 a = document::FindPoint(editor_.Data(), out.points[0])->at;
        const Vec2 b = document::FindPoint(editor_.Data(), out.points[1])->at;
        const double wide = std::abs(a.u - b.u);
        const double high = std::abs(a.v - b.v);
        const double least = 1.0e-4 * out.value;
        const bool isAbove = at.u > std::min(a.u, b.u) && at.u < std::max(a.u, b.u);
        const bool isBeside = at.v > std::min(a.v, b.v) && at.v < std::max(a.v, b.v);
        if (wide > least && high > least && isAbove != isBeside) {
            out.kind = isAbove ? SketchConstraintKind::HorizontalDistance : SketchConstraintKind::VerticalDistance;
            out.value = isAbove ? wide : high;
        }
    }
    out.driven = drivenMode_;
    out.placed = true;
    out.place = Minus(at, MiddleOf(out));
    return out;
}

void SketchCanvas::ClickDimension(const Snap& snap) {
    const std::size_t count = selection_.points.size() + selection_.curves.size();
    if ((snap.point != 0 || snap.curve != 0) && count < 2) {
        auto wider = selection_;
        if (snap.point != 0) {
            wider.points.push_back(snap.point);
        } else {
            wider.curves.push_back(snap.curve);
        }
        const bool isSame = count == 1 && (selection_.points == wider.points || selection_.curves == wider.curves) &&
                            (snap.point != 0 ? selection_.points == std::vector{snap.point} : selection_.curves == std::vector{snap.curve});
        if (!isSame && (count == 0 || editor_.DimensionOf(wider))) {
            selection_ = std::move(wider);
            emit Message(editor_.DimensionOf(selection_)
                             ? count == 0 ? tr("Click where the size goes, or click a second thing to measure between them.")
                                          : tr("Click where the size goes.")
                             : tr("Click a second thing to measure to."));
            return;
        }
    }
    const auto at = ToSketch(cursor_);
    const auto dimension = at ? DimensionAt(*at) : std::nullopt;
    if (!dimension) {
        emit Message(tr("Click a line, a circle, an arc, or two things to measure between them."));
        selection_ = {};
        return;
    }
    selection_ = {};
    const int added = editor_.AddDimension(*dimension);
    if (added == 0) {
        emit Message(tr("This dimension does not fit the sketch."));
        return;
    }
    freshSize_ = added;
    emit Changed();
    const auto& all = editor_.Data().constraints;
    const auto placed = std::find_if(all.begin(), all.end(), [&](const auto& c) { return c.id == added; });
    if (placed != all.end() && placed->driven) {
        emit Message(drivenMode_ ? tr("Added a driven dimension. It only shows the size.")
                                 : tr("The other constraints already set this size, so the dimension only shows it."));
    } else if (isVisible()) {
        EditSize(added);
    } else {
        emit DimensionActivated(added);
    }
}

void SketchCanvas::DrawDimensions(QPainter& painter) const {
    painter.setPen(QPen(CurrentTheme().faintText, 1.0));
    painter.setBrush(Qt::NoBrush);
    for (const auto& c : editor_.Data().constraints) {
        if (document::IsDimension(c.kind)) {
            painter.drawPath(LayOut(c).lines);
        }
    }
    const auto at = ToSketch(cursor_);
    if (tool_ != Tool::Dimension || !at) {
        return;
    }
    if (const auto next = DimensionAt(*at)) {
        painter.setPen(QPen(CurrentTheme().accent, 1.0, Qt::DashLine));
        const auto drawing = LayOut(*next);
        painter.drawPath(drawing.lines);
        painter.setPen(CurrentTheme().accent);
        painter.drawText(QRectF(drawing.label - QPointF(60.0, 20.0), QSizeF(120.0, 16.0)), Qt::AlignCenter, SizeText(*next));
    }
}

bool SketchCanvas::ScaleToFirstSize(const document::SketchData& wanted, int constraint) {
    if (!firstSizeScales_ || !model_.empty()) {
        return false; // Beside a model, the sketch is as large as it was drawn.
    }
    const auto scaled = sketch::ScaledToFirstSize(wanted, constraint);
    if (!scaled || !editor_.Replace(*scaled).empty()) {
        return false;
    }
    FitAll();
    emit Message(tr("The first dimension set the scale: the whole sketch has the new size."));
    return true;
}

sketch::EditError SketchCanvas::SetSize(int constraint, double value, const std::string& formula) {
    if (constraint == std::exchange(freshSize_, 0)) {
        auto wanted = editor_.Data();
        for (auto& c : wanted.constraints) {
            if (c.id == constraint) {
                c.value = value;
                c.formula = formula;
            }
        }
        if (ScaleToFirstSize(wanted, constraint)) {
            return {};
        }
    }
    return editor_.SetDimension(constraint, value, formula);
}

sketch::EditError SketchCanvas::AddSize(const SketchConstraint& dimension) {
    auto wanted = editor_.Data();
    wanted.constraints.push_back(dimension);
    wanted.constraints.back().id = wanted.nextId++;
    return ScaleToFirstSize(wanted, wanted.nextId - 1) ? sketch::EditError{} : editor_.Constrain(dimension);
}

// --- The box to type a size ---

void SketchCanvas::EditSize(int constraint) {
    const auto& all = editor_.Data().constraints;
    const auto found = std::find_if(all.begin(), all.end(), [&](const auto& c) { return c.id == constraint; });
    if (found == all.end() || !document::IsDimension(found->kind)) {
        return;
    }
    if (found->driven) {
        emit Message(tr("This dimension is driven: the other constraints set its size."));
        return;
    }
    if (!sizeBox_) {
        sizeBox_ = new QLineEdit(this);
        sizeBox_->setObjectName(QStringLiteral("sketchSize"));
        sizeBox_->setAlignment(Qt::AlignCenter);
        sizeBox_->setAccessibleName(tr("Size"));
        connect(sizeBox_, &QLineEdit::editingFinished, this, &SketchCanvas::TakeSizeBox);
        connect(sizeBox_, &QLineEdit::textChanged, this, [this]() { update(); }); // Its width follows the text.
    }
    sizeBoxFor_ = constraint;
    setFocusPolicy(Qt::TabFocus); // A click on another dimension must leave the box open.
    const bool inInches = unit_ == document::LengthUnit::Inch && found->kind != SketchConstraintKind::Angle;
    QString text = inInches ? InInches(found->value) : QString::number(found->value, 'g', 8);
    if (!found->formula.empty()) {
        // The formula gives millimeters. Without a parameter, it would now be read as inches.
        const QString formula = QString::fromStdString(found->formula);
        const bool isAngle = found->kind == SketchConstraintKind::Angle;
        text = (isAngle ? formula : evaluator_.Shown(formula, unit_).value_or(inInches ? text : formula));
    }
    sizeBox_->setText(text);
    sizeBox_->setModified(false);
    PlaceSizeBox();
    sizeBox_->show();
    sizeBox_->raise();
    sizeBox_->selectAll();
    sizeBox_->setFocus();
    emit Message(tr("Type a size or a formula and press Enter. Click another dimension to use it in the formula."));
}

void SketchCanvas::PlaceSizeBox() {
    if (sizeBoxFor_ == 0) {
        return;
    }
    for (const auto& c : editor_.Data().constraints) {
        if (c.id == sizeBoxFor_) {
            const int wanted = sizeBox_->fontMetrics().horizontalAdvance(sizeBox_->text()) + 24;
            const QSize size(std::clamp(wanted, 110, 280), sizeBox_->sizeHint().height());
            const QPoint corner = LayOut(c).label.toPoint() - QPoint(size.width() / 2, size.height() / 2);
            const QRect place(QPoint(std::clamp(corner.x(), 0, std::max(width() - size.width(), 0)),
                                     std::clamp(corner.y(), 0, std::max(height() - size.height(), 0))),
                              size);
            if (sizeBox_->geometry() != place) {
                sizeBox_->setGeometry(place);
            }
            return;
        }
    }
    CloseSizeBox(); // Undone meanwhile
}

void SketchCanvas::CloseSizeBox() {
    sizeBoxFor_ = 0;
    setFocusPolicy(Qt::StrongFocus);
    sizeBox_->hide();
}

void SketchCanvas::OfferNames(std::function<void(const QString&)> taker, int size) {
    nameTaker_ = std::move(taker);
    nameTakerFor_ = size;
    hover_ = {};
    update();
}

bool SketchCanvas::TakeSizeName(const QPointF& screen, double reach) {
    const bool inBox = sizeBoxFor_ != 0 && sizeBox_->isVisible();
    if (!inBox && !nameTaker_) {
        return false;
    }
    const int typed = inBox ? sizeBoxFor_ : nameTakerFor_;
    const auto labels = Labels();
    const auto hit = [&](double around) {
        return std::find_if(labels.begin(), labels.end(), [&](const auto& label) {
            return label.isDimension && label.box.adjusted(-around, -around, around, around).contains(screen);
        });
    };
    auto label = hit(0.0);
    if (label == labels.end()) {
        label = hit(reach);
    }
    if (label != labels.end()) {
        const auto& all = editor_.Data().constraints;
        const auto other = std::find_if(all.begin(), all.end(), [&](const auto& c) { return c.id == label->constraint; });
        if (label->constraint != typed && other != all.end()) {
            const QString name = QString::fromStdString(document::SizeName(*other));
            const auto value = evaluator_ ? evaluator_(name) : std::nullopt;
            if (value && std::abs(*value - other->value) > 1.0e-6) {
                emit Message(tr("A parameter of this document has the name %1 too, so a formula cannot use this dimension. Rename the parameter first.").arg(name));
            } else if (!inBox) {
                nameTaker_(name);
            } else {
                sizeBox_->insert(name);
                sizeBox_->setModified(true);
            }
        }
        return true;
    }
    return false;
}

void SketchCanvas::TakeSizeBox() {
    if (sizeBoxFor_ == 0) {
        return; // Closed, which ends the editing once more
    }
    const int constraint = sizeBoxFor_;
    const bool hadFocus = sizeBox_->hasFocus();
    if (sizeBox_->isModified()) {
        QString text = sizeBox_->text().trimmed();
        if (text.startsWith(QLatin1Char('='))) { // As in a spreadsheet
            text.remove(0, 1);
        }
        const auto& all = editor_.Data().constraints;
        const auto edited = std::find_if(all.begin(), all.end(), [&](const auto& c) { return c.id == constraint; });
        const auto size = ReadSize(text, edited != all.end() && edited->kind == SketchConstraintKind::Angle);
        if (!size || !(size->value > 0.0)) {
            emit Message(tr("\"%1\" is not a size.").arg(text));
            if (sizeBox_->hasFocus()) {
                return; // It can be corrected.
            }
        } else {
            CloseSizeBox();
            Done(SetSize(constraint, size->value, size->formula));
        }
    }
    CloseSizeBox();
    if (hadFocus) {
        setFocus();
    }
    update();
}

} // namespace spark3d::ui::desktop
