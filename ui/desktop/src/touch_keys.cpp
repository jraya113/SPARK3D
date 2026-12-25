#include "touch_keys.hpp"

#include "spark3d/ui/desktop/cad_icons.hpp"

#include <QApplication>
#include <QGridLayout>
#include <QKeyEvent>
#include <QLocale>
#include <QPushButton>

namespace spark3d::ui::desktop {

TouchKeys::TouchKeys(QWidget* parent)
    : QWidget(parent) {
    setObjectName(QStringLiteral("touchKeys"));
    auto* grid = new QGridLayout(this);
    grid->setContentsMargins(8, 0, 8, 8);
    grid->setSpacing(5);
    const auto add = [&](const QString& text, int key, const QString& typed, int row, int column) {
        auto* button = new QPushButton(text, this);
        button->setObjectName(QStringLiteral("key") + text);
        button->setProperty("touchKey", true);
        button->setFocusPolicy(Qt::NoFocus);
        button->setAutoDefault(false);
        button->setAutoRepeat(key == Qt::Key_Backspace);
        connect(button, &QPushButton::clicked, this, [this, key, typed]() {
            if (auto* to = parentWidget()->focusWidget()) {
                QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, typed);
                QApplication::sendEvent(to, &press);
                QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier, typed);
                QApplication::sendEvent(to, &release);
            }
        });
        grid->addWidget(button, row, column);
    };
    for (int digit = 1; digit <= 9; ++digit) {
        add(QString::number(digit), Qt::Key_0 + digit, QString::number(digit), 2 - (digit - 1) / 3, (digit - 1) % 3);
    }
    const QString point = locale().decimalPoint();
    add(QStringLiteral("0"), Qt::Key_0, QStringLiteral("0"), 2, 3);
    add(point, Qt::Key_Period, point, 1, 3);
    add({}, Qt::Key_Backspace, {}, 0, 3);
    // Not a character, because the fonts of Android have none for it
    auto* back = findChild<QPushButton*>(QStringLiteral("key"));
    back->setObjectName(QStringLiteral("keyBackspace"));
    back->setAccessibleName(tr("Backspace"));
    back->setIcon(MakeCadIcon(QStringLiteral("backspace"), 20));
    back->setIconSize({20, 20});
    add(QStringLiteral("-"), Qt::Key_Minus, QStringLiteral("-"), 0, 4);
    add(QStringLiteral("/"), Qt::Key_Slash, QStringLiteral("/"), 1, 4);
    add(QStringLiteral("*"), Qt::Key_Asterisk, QStringLiteral("*"), 2, 4);
}

} // namespace spark3d::ui::desktop
