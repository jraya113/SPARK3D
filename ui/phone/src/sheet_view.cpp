#include "spark3d/ui/phone/sheet_view.hpp"

#include "spark3d/ui/sheets/sheet_painter.hpp"

#include <QPainter>

#include <algorithm>

namespace spark3d::ui::phone {

namespace {

constexpr double kMargin = 12.0;  // Around the whole sheet
constexpr double kCloser = 3.0;   // What a double tap does

} // namespace

SheetView::SheetView(QQuickItem* parent)
    : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    setFillColor(QColor(0xe4, 0xe8, 0xee));
}

void SheetView::SetModel(PhoneModel* model) {
    if (model_ == model) {
        return;
    }
    if (model_) {
        disconnect(model_, nullptr, this, nullptr);
    }
    model_ = model;
    if (model_) {
        connect(model_, &PhoneModel::Changed, this, [this]() {
            if (const void* now = model_->Sheet().get(); now != shown_) {
                shown_ = now;
                fit();
            }
        });
        shown_ = model_->Sheet().get();
    }
    emit ModelChanged();
    fit();
}

double SheetView::FitScale() const {
    const auto sheet = model_ ? model_->Sheet() : nullptr;
    if (!sheet || sheet->width <= 0.0 || sheet->height <= 0.0) {
        return 0.0;
    }
    return std::max(0.01, std::min((width() - 2.0 * kMargin) / sheet->width, (height() - 2.0 * kMargin) / sheet->height));
}

QRectF SheetView::Paper() const {
    const double scale = FitScale() * zoom_;
    if (scale <= 0.0) {
        return {};
    }
    const auto sheet = model_->Sheet();
    const QSizeF size(sheet->width * scale, sheet->height * scale);
    return {QPointF(0.5 * width() - middle_.x() * size.width(), 0.5 * height() - middle_.y() * size.height()), size};
}

void SheetView::Settle() {
    const QRectF paper = Paper();
    if (paper.isEmpty()) {
        return;
    }
    // A sheet that is smaller than the item stays in the middle of it. A larger one leaves no wide gap.
    const auto settle = [](double middle, double size, double room) {
        const double reach = std::max(0.0, 0.5 - (0.5 * room - kMargin) / size);
        return std::clamp(middle, 0.5 - reach, 0.5 + reach);
    };
    middle_ = {settle(middle_.x(), paper.width(), width()), settle(middle_.y(), paper.height(), height())};
    update();
    emit Moved();
}

void SheetView::fit() {
    zoom_ = 1.0;
    middle_ = {0.5, 0.5};
    update();
    emit Moved();
}

void SheetView::enlarge(double factor, double x, double y) {
    const QRectF paper = Paper();
    if (paper.isEmpty() || !(factor > 0.0)) {
        return;
    }
    const QPointF at((x - paper.x()) / paper.width(), (y - paper.y()) / paper.height());
    zoom_ = std::clamp(zoom_ * factor, 1.0, kMostZoom);
    const QRectF now = Paper();
    middle_ = {at.x() - (x - 0.5 * width()) / now.width(), at.y() - (y - 0.5 * height()) / now.height()};
    Settle();
}

void SheetView::move(double dx, double dy) {
    if (const QRectF paper = Paper(); !paper.isEmpty()) {
        middle_ -= QPointF(dx / paper.width(), dy / paper.height());
        Settle();
    }
}

void SheetView::toggleZoom(double x, double y) {
    if (zoom_ > 1.01) {
        fit();
    } else {
        enlarge(kCloser, x, y);
    }
}

void SheetView::geometryChange(const QRectF& now, const QRectF& before) {
    QQuickPaintedItem::geometryChange(now, before);
    if (now.size() != before.size()) {
        Settle();
    }
}

void SheetView::paint(QPainter* painter) {
    const QRectF paper = Paper();
    if (paper.isEmpty()) {
        return;
    }
    const auto sheet = model_->Sheet();
    const double scale = paper.width() / sheet->width;
    painter->setPen(QPen(QColor(0xb8, 0xc0, 0xcc), 1.0));
    painter->setBrush(Qt::white);
    painter->drawRect(paper);
    painter->setClipRect(paper);
    painter->translate(paper.topLeft());
    painter->scale(scale, scale);
    sheets::SheetLook look;
    look.thinnest = 0.8 / scale;
    sheets::PaintSheet(*painter, *sheet, look);
}

} // namespace spark3d::ui::phone
