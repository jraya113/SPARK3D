#include "title_label.hpp"

#include <QPainter>
#include <QStyle>

namespace spark3d::ui::desktop {

TitleLabel::TitleLabel(QWidget* parent) : QLabel(parent) {
    constexpr int kLeast = 100;
    setAlignment(Qt::AlignCenter);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    setMinimumWidth(kLeast);
}

void TitleLabel::SetTitle(const QString& whole, const QString& name) {
    name_ = name;
    setText(whole);
}

QString TitleLabel::Shown() const {
    const int room = contentsRect().width();
    return fontMetrics().horizontalAdvance(text()) <= room ? text() : fontMetrics().elidedText(name_, Qt::ElideMiddle, room);
}

void TitleLabel::paintEvent(QPaintEvent* /*event*/) {
    QPainter painter(this);
    style()->drawItemText(&painter, contentsRect(), static_cast<int>(alignment()), palette(), isEnabled(), Shown(), foregroundRole());
}

} // namespace spark3d::ui::desktop
