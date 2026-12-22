#include "ribbon_builder.hpp"

#include "spark3d/ui/desktop/cad_icons.hpp"

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QToolButton>
#include <QVBoxLayout>

namespace spark3d::ui::desktop {

QToolButton* MakeLargeButton(QWidget* parent, const QString& text, const QString& icon) {
    auto* button = new QToolButton(parent);
    button->setText(text);
    button->setIcon(MakeCadIcon(icon, 26));
    button->setIconSize(QSize(26, 26));
    button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    button->setMinimumSize(62, 58);
    button->setAutoRaise(true);
    return button;
}

QToolButton* MakeLargeButton(QWidget* parent, const RibbonItem& item) {
    auto* button = MakeLargeButton(parent, item.text, item.icon);
    button->setObjectName(item.name);
    QObject::connect(button, &QToolButton::clicked, parent, item.onClick);
    return button;
}

QWidget* MakeSmallButtons(QWidget* parent, const std::vector<RibbonItem>& items) {
    auto* column = new QWidget(parent);
    auto* layout = new QVBoxLayout(column);
    layout->setContentsMargins(1, 0, 1, 0);
    layout->setSpacing(1);
    for (const auto& item : items) {
        auto* button = new QToolButton(column);
        button->setObjectName(item.name);
        button->setText(item.text);
        button->setIcon(MakeCadIcon(item.icon, 15));
        button->setIconSize(QSize(15, 15));
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setAutoRaise(true);
        QObject::connect(button, &QToolButton::clicked, parent, item.onClick);
        layout->addWidget(button);
    }
    return column;
}

namespace {

QWidget* MakeGroup(const RibbonGroup& group, QWidget* parent) {
    auto* widget = new QWidget(parent);
    auto* column = new QVBoxLayout(widget);
    column->setContentsMargins(6, 3, 6, 2);
    column->setSpacing(1);

    auto* row = new QHBoxLayout();
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(3);
    for (auto* item : group.items) {
        row->addWidget(item);
    }
    column->addLayout(row);

    auto* caption = new QLabel(group.caption, widget);
    caption->setAlignment(Qt::AlignCenter);
    caption->setStyleSheet(QStringLiteral("color: #64748b; font-size: 10px; font-weight: 500;"));
    column->addWidget(caption);
    return widget;
}

QWidget* MakeDivider(QWidget* parent) {
    auto* line = new QFrame(parent);
    line->setFrameShape(QFrame::VLine);
    line->setStyleSheet(QStringLiteral("color: #d0d7de;"));
    line->setFixedWidth(1);
    return line;
}

} // namespace

QWidget* MakeRibbonTab(QWidget* parent, const std::vector<RibbonGroup>& groups) {
    auto* tab = new QWidget(parent);
    auto* row = new QHBoxLayout(tab);
    row->setContentsMargins(6, 2, 6, 2);
    row->setSpacing(4);
    for (std::size_t i = 0; i < groups.size(); ++i) {
        if (i > 0) {
            row->addWidget(MakeDivider(tab));
        }
        row->addWidget(MakeGroup(groups[i], tab));
    }
    row->addStretch(1);
    return tab;
}

} // namespace spark3d::ui::desktop
