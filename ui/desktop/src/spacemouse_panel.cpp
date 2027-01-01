#include "spacemouse_panel.hpp"

#include "theme.hpp"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace spark3d::ui::desktop {

SpaceMousePanel::SpaceMousePanel(const QString& title, const QString& caption, QWidget* parent) : QDialog(parent) {
    setWindowTitle(title);
    setStyleSheet(Filled(QStringLiteral(R"(
        QDialog { background: @surface; }
        QLabel { color: @text; background: transparent; }
        QFrame#spaceMouseHead { background: @field; border: none; border-bottom: 2px solid @accent; }
        QFrame#spaceMouseFoot { background: @field; border: none; border-top: 1px solid @border; }
        QLabel#spaceMouseCaption { color: @faintText; font-size: 11px; }
        QLabel#spaceMouseProgram { font-size: 16px; }
        QLabel#spaceMouseMark { color: @faintText; font-size: 14px; font-weight: 700; }
        QLabel[heading="true"] { border-bottom: 1px solid @border; padding-bottom: 4px; }
        QPushButton {
            color: @text; background: @field; border: 1px solid @border; border-radius: 0;
            padding: 5px 14px; min-width: 60px;
        }
        QPushButton:hover, QPushButton:focus { border-color: @accent; }
        QPushButton:pressed { background: @pressed; }
        QTabWidget::pane { border: none; border-top: 1px solid @border; }
        QTabBar::tab {
            color: @faintText; background: transparent; border: none; border-bottom: 3px solid transparent;
            padding: 0 2px 5px 2px; margin-right: 14px;
        }
        QTabBar::tab:selected { color: @text; border-bottom-color: @accent; }
        QSlider { min-height: 24px; }
        QSlider::groove:horizontal { background: @border; height: 3px; }
        QSlider::handle:horizontal {
            background: @field; border: 1px solid @faintText; width: 9px; height: 17px; margin: -8px 0;
        }
        QSlider::handle:horizontal:hover, QSlider::handle:horizontal:focus { border-color: @accent; background: @hover; }
        QSlider::handle:horizontal:disabled { border-color: @border; }
    )"), CurrentTheme()));

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    auto* head = new QFrame(this);
    head->setObjectName(QStringLiteral("spaceMouseHead"));
    auto* headLayout = new QVBoxLayout(head);
    headLayout->setContentsMargins(22, 12, 22, 8);
    headLayout->setSpacing(2);
    auto* small = new QLabel(caption, head);
    small->setObjectName(QStringLiteral("spaceMouseCaption"));
    auto* program = new QLabel(QStringLiteral("Spark Designer"), head);
    program->setObjectName(QStringLiteral("spaceMouseProgram"));
    headLayout->addWidget(small);
    headLayout->addWidget(program);
    root->addWidget(head);

    body_ = new QVBoxLayout();
    body_->setContentsMargins(22, 16, 22, 18);
    body_->setSpacing(10);
    root->addLayout(body_, 1);

    auto* foot = new QFrame(this);
    foot->setObjectName(QStringLiteral("spaceMouseFoot"));
    buttons_ = new QHBoxLayout(foot);
    buttons_->setContentsMargins(22, 10, 22, 10);
    auto* mark = new QLabel(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "SpaceMouse")), foot);
    mark->setObjectName(QStringLiteral("spaceMouseMark"));
    buttons_->addWidget(mark);
    buttons_->addStretch(1);
    auto* close = AddButton(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Close")));
    close->setObjectName(QStringLiteral("spaceMouseClose"));
    close->setDefault(true);
    connect(close, &QPushButton::clicked, this, &QDialog::accept);
    root->addWidget(foot);
}

QPushButton* SpaceMousePanel::AddButton(const QString& text) {
    auto* button = new QPushButton(text, this);
    button->setAutoDefault(false);
    // Close is the first that is added, and stays the last in the row.
    const int place = buttons_->count() == 2 ? 2 : buttons_->count() - 1;
    buttons_->insertWidget(place, button);
    return button;
}

QLabel* SpaceMousePanel::AddHeading(QVBoxLayout& layout, const QString& text, QWidget* parent) {
    auto* heading = new QLabel(text, parent);
    heading->setProperty("heading", true);
    layout.addWidget(heading);
    return heading;
}

} // namespace spark3d::ui::desktop
