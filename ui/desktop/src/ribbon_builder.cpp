#include "ribbon_builder.hpp"

#include "command_runner.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"

#include <QAction>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

constexpr const char* kIconName = "iconName";
constexpr const char* kIconSize = "iconPixels";
constexpr const char* kWithheld = "withheld"; // Hidden by RibbonPage::Withhold
constexpr int kSpacing = 2;

QString Tip(const RibbonItem& item) {
    QString name = item.text;
    name.replace(QLatin1Char('\n'), QLatin1Char(' '));
    return item.tip.isEmpty() ? name : name + QLatin1Char('\n') + item.tip;
}

/// Whether the tab of the ribbon that the button is on lets it run.
bool TabAllows(const QWidget* button) {
    for (const QWidget* above = button; above; above = above->parentWidget()) {
        if (const auto* page = dynamic_cast<const RibbonPage*>(above)) {
            return page->MayRun();
        }
    }
    return true;
}

void Connect(QToolButton* button, QWidget* context, const RibbonItem& item) {
    button->setObjectName(item.name);
    button->setToolTip(Tip(item));
    if (!item.command.isEmpty()) {
        button->setProperty("command", item.command);
    }
    QObject::connect(button, &QToolButton::clicked, context, [context, button, run = item.onClick]() {
        // A folded panel closes before its command opens anything.
        if (QWidget* window = button->window(); window->windowType() == Qt::Popup) {
            window->close();
        }
        if (run) { // A button that only switches something has none.
            RunCommand(context, [button, run]() {
                if (TabAllows(button)) {
                    run();
                }
            });
        }
    });
}

} // namespace

void SetThemedIcon(QToolButton* button, const QString& icon, int size) {
    button->setProperty(kIconName, icon);
    button->setProperty(kIconSize, size);
    button->setIcon(MakeCadIcon(icon, size));
    button->setIconSize(QSize(size, size));
}

void SetThemedIcon(QAction* action, const QString& icon) {
    action->setProperty(kIconName, icon);
    action->setIcon(MakeCadIcon(icon));
}

void RefreshThemedIcons(QWidget* root) {
    for (auto* action : root->findChildren<QAction*>()) {
        if (const QString icon = action->property(kIconName).toString(); !icon.isEmpty()) {
            action->setIcon(MakeCadIcon(icon));
        }
    }
    for (auto* button : root->findChildren<QToolButton*>()) {
        if (const QString icon = button->property(kIconName).toString(); !icon.isEmpty()) {
            button->setIcon(MakeCadIcon(icon, button->property(kIconSize).toInt()));
        }
    }
}

QToolButton* MakeLargeButton(QWidget* parent, const QString& text, const QString& icon) {
    auto* button = new QToolButton(parent);
    button->setText(text);
    SetThemedIcon(button, icon, 32);
    button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    button->setMinimumSize(52, 70);
    button->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    button->setFocusPolicy(Qt::NoFocus);
    button->setAutoRaise(true);
    return button;
}

QToolButton* MakeLargeButton(QWidget* parent, const RibbonItem& item) {
    auto* button = MakeLargeButton(parent, item.text, item.icon);
    Connect(button, parent, item);
    return button;
}

QWidget* MakeSmallButtons(QWidget* parent, const std::vector<RibbonItem>& items, bool iconsOnly) {
    auto* column = new QWidget(parent);
    auto* layout = new QVBoxLayout(column);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    for (const auto& item : items) {
        auto* button = new QToolButton(column);
        button->setText(item.text);
        SetThemedIcon(button, item.icon, 16);
        button->setToolButtonStyle(iconsOnly ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        button->setFocusPolicy(Qt::NoFocus);
        button->setAutoRaise(true);
        Connect(button, parent, item);
        layout->addWidget(button);
    }
    layout->addStretch(1);
    return column;
}

DropButton::DropButton(QWidget* parent, const QString& text, const std::vector<RibbonItem>& items)
    : QToolButton(parent),
      items_(items),
      list_(new QMenu(this)) {
    setText(text + QStringLiteral("\n▾"));
    setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    setMinimumSize(52, 70);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    setFocusPolicy(Qt::NoFocus);
    setAutoRaise(true);
    list_->setToolTipsVisible(true);
    const auto run = [this, parent](const RibbonItem& item) {
        if (QWidget* top = window(); top->windowType() == Qt::Popup) {
            top->close(); // A folded panel closes before its command opens anything.
        }
        RunCommand(parent, [this, onClick = item.onClick]() {
            if (TabAllows(this)) {
                onClick();
            }
        });
    };
    for (const auto& item : items_) {
        if (item.name.isEmpty()) {
            list_->addSection(item.text);
            continue;
        }
        auto* action = list_->addAction(item.text);
        action->setObjectName(item.name);
        action->setToolTip(Tip(item));
        if (!item.command.isEmpty()) {
            action->setProperty("command", item.command);
        }
        SetThemedIcon(action, item.icon);
        connect(action, &QAction::triggered, this, [this, run, item]() {
            Show(item.name);
            run(item);
        });
    }
    connect(this, &QToolButton::clicked, this, [this, run]() { run(items_[current_]); });
    connect(list_, &QMenu::aboutToHide, this, [this]() {
        // The open list keeps the mouse, so the button never learns that the pointer has left it.
        setAttribute(Qt::WA_UnderMouse, rect().contains(mapFromGlobal(QCursor::pos())));
        update();
    });
    for (const auto& item : items_) {
        if (Show(item.name)) {
            break;
        }
    }
}

bool DropButton::Show(const QString& name) {
    for (std::size_t i = 0; i < items_.size() && !name.isEmpty(); ++i) {
        if (items_[i].name == name) {
            current_ = i;
            setObjectName(name);
            const auto* action = list_->findChild<QAction*>(name);
            setToolTip(action ? action->toolTip() : Tip(items_[i])); // The action has the keys that the user chose.
            SetThemedIcon(this, items_[i].icon, 32);
            return true;
        }
    }
    return false;
}

QStringList DropButton::Names() const {
    QStringList names;
    for (const auto& item : items_) {
        if (!item.name.isEmpty()) {
            names << item.name;
        }
    }
    return names;
}

void DropButton::mousePressEvent(QMouseEvent* event) {
    constexpr int kPicture = 42; // The upper part of the button, down to below the icon
    if (event->button() == Qt::LeftButton && event->position().y() > kPicture) {
        list_->popup(mapToGlobal(QPoint(0, height())));
        return;
    }
    QToolButton::mousePressEvent(event);
}

RibbonPage::RibbonPage(QWidget* parent, const std::vector<RibbonGroup>& groups)
    : QWidget(parent) {
    setObjectName(QStringLiteral("ribbonPage"));
    setAttribute(Qt::WA_StyledBackground);
    row_ = new QHBoxLayout(this);
    row_->setContentsMargins(3, 2, 3, 1);
    row_->setSpacing(kSpacing);
    row_->addStretch(1);
    for (const auto& group : groups) {
        AddPanel(group);
    }
}

void RibbonPage::AddPanel(const RibbonGroup& group) {
    Panel panel;
    panel.foldsLast = group.foldsLast;
    panel.caption = group.caption;
    panel.slot = new QWidget(this);
    auto* slotRow = new QHBoxLayout(panel.slot);
    slotRow->setContentsMargins(0, 0, 0, 0);
    slotRow->setSpacing(kSpacing);

    panel.content = new QWidget(panel.slot);
    panel.content->setObjectName(QStringLiteral("ribbonPanel"));
    auto* column = new QVBoxLayout(panel.content);
    column->setContentsMargins(3, 0, 3, 0);
    column->setSpacing(0);
    auto* buttons = new QHBoxLayout();
    buttons->setSpacing(1);
    for (auto* item : group.items) {
        buttons->addWidget(item);
    }
    column->addLayout(buttons, 1);
    auto* caption = new QLabel(group.caption, panel.content);
    caption->setObjectName(QStringLiteral("ribbonCaption"));
    caption->setAlignment(Qt::AlignCenter);
    column->addWidget(caption);
    slotRow->addWidget(panel.content);

    // The folded button shows the icon of the first command in the panel.
    QString icon;
    for (auto* item : group.items) {
        auto* first = qobject_cast<QToolButton*>(item);
        if (!first) {
            first = item->findChild<QToolButton*>();
        }
        if (icon.isEmpty() && first) {
            icon = first->property(kIconName).toString();
        }
    }
    auto* foldedBox = new QWidget(panel.slot);
    foldedBox->setObjectName(QStringLiteral("ribbonPanel"));
    auto* foldedRow = new QHBoxLayout(foldedBox);
    foldedRow->setContentsMargins(3, 0, 3, 0);
    panel.folded = MakeLargeButton(foldedBox, QString(group.caption).replace(QLatin1Char('&'), QLatin1String("&&")) + QStringLiteral("\n▾"), icon);
    panel.folded->setToolTip(group.caption);
    foldedRow->addWidget(panel.folded);
    slotRow->addWidget(foldedBox);
    foldedBox->hide();

    auto* divider = new QFrame(panel.slot);
    divider->setObjectName(QStringLiteral("ribbonDivider"));
    divider->setFixedWidth(1);
    slotRow->addWidget(divider);
    row_->insertWidget(static_cast<int>(panels_.size()), panel.slot);

    const std::size_t index = panels_.size();
    connect(panel.folded, &QToolButton::clicked, this, [this, index]() { OpenPopup(panels_[index]); });
    panels_.push_back(panel);
}

void RibbonPage::RemoveLastPanel() {
    Fold(panels_.back(), false); // Brings the content back from the popup.
    delete panels_.back().popup;
    // Not at once, because a button of the panel may be what led here.
    panels_.back().slot->hide();
    panels_.back().slot->deleteLater();
    row_->removeWidget(panels_.back().slot);
    panels_.pop_back();
}

void RibbonPage::SetPanels(const std::vector<RibbonGroup>& groups, std::size_t kept) {
    while (panels_.size() > kept) {
        RemoveLastPanel();
    }
    hasOwnPanel_ = false;
    for (const auto& group : groups) {
        AddPanel(group);
    }
    updateGeometry();
    Fit();
}

void RibbonPage::SetOwnPanel(const RibbonGroup& group) {
    if (hasOwnPanel_) {
        RemoveLastPanel();
        hasOwnPanel_ = false;
    }
    if (!group.items.empty()) {
        AddPanel(group);
        hasOwnPanel_ = true;
    }
    updateGeometry();
    Fit();
}

void RibbonPage::Withhold(const std::function<bool(const QString&, const QString&)>& shows) {
    const auto keeps = [&shows](const QString& caption, const QToolButton& button) {
        const auto* list = dynamic_cast<const DropButton*>(&button);
        const auto names = list ? list->Names() : QStringList{button.objectName()};
        return std::any_of(names.begin(), names.end(), [&](const QString& name) { return name.isEmpty() || shows(caption, name); });
    };
    const std::size_t count = panels_.size() - (hasOwnPanel_ ? 1 : 0);
    for (std::size_t i = 0; i < count; ++i) {
        auto& panel = panels_[i];
        for (auto* button : panel.content->findChildren<QToolButton*>()) {
            // Only what was hidden here comes back, because a command can hide its button too.
            const bool hide = !keeps(panel.caption, *button);
            if (hide != button->property(kWithheld).toBool()) {
                button->setProperty(kWithheld, hide);
                button->setVisible(!hide);
            }
        }
        panel.isWithheld = !shows(panel.caption, {});
        panel.slot->setVisible(!panel.isWithheld);
        panel.content->layout()->activate();
    }
    updateGeometry();
    Fit();
}

QSize RibbonPage::minimumSizeHint() const {
    return {60, sizeHint().height()}; // Folding makes room, so the window may get narrow.
}

int RibbonPage::FoldedPanels() const {
    return static_cast<int>(std::count_if(panels_.begin(), panels_.end(), [](const auto& p) { return p.isFolded; }));
}

void RibbonPage::Fit() {
    int total = 6;
    std::vector<bool> fold(panels_.size(), false);
    const auto full = [](const Panel& p) { return p.content->sizeHint().width() + 2 * kSpacing + 1; };
    const auto small = [](const Panel& p) { return p.folded->sizeHint().width() + 6 + 2 * kSpacing + 1; };
    for (const auto& panel : panels_) {
        total += panel.isWithheld ? 0 : full(panel);
    }
    for (const bool last : {false, true}) {
        for (std::size_t i = panels_.size(); i-- > 0 && total > width();) {
            if (!panels_[i].isWithheld && panels_[i].foldsLast == last && small(panels_[i]) < full(panels_[i])) {
                total += small(panels_[i]) - full(panels_[i]);
                fold[i] = true;
            }
        }
    }
    for (std::size_t i = 0; i < panels_.size(); ++i) {
        Fold(panels_[i], fold[i]);
    }
}

void RibbonPage::Fold(Panel& panel, bool fold) {
    if (panel.isFolded == fold) {
        return;
    }
    panel.isFolded = fold;
    if (fold && !panel.popup) {
        auto* popup = new QFrame(this, Qt::Popup);
        popup->setObjectName(QStringLiteral("ribbonPopup"));
        popup->setLayout(new QHBoxLayout());
        popup->layout()->setContentsMargins(3, 3, 3, 3);
        panel.popup = popup;
    }
    if (fold) {
        panel.popup->layout()->addWidget(panel.content);
    } else {
        panel.popup->hide();
        static_cast<QHBoxLayout*>(panel.slot->layout())->insertWidget(0, panel.content);
    }
    panel.content->show();
    panel.folded->parentWidget()->setVisible(fold);
}

void RibbonPage::OpenPopup(Panel& panel) {
    panel.popup->adjustSize();
    panel.popup->move(panel.slot->mapToGlobal(QPoint(0, panel.slot->height())));
    panel.popup->show();
}

QWidget* RibbonPage::Uncover(const QWidget& control) {
    const auto place = [this, &control]() {
        // A page that was never shown gets its layout only with the next events. From the outside to the inside.
        std::vector<QLayout*> layouts;
        for (const QWidget* above = control.parentWidget(); above; above = above == this ? nullptr : above->parentWidget()) {
            if (above->layout()) {
                layouts.push_back(above->layout());
            }
        }
        std::for_each(layouts.rbegin(), layouts.rend(), [](QLayout* layout) { layout->activate(); });
    };
    place();
    for (auto& panel : panels_) {
        if (panel.isFolded && panel.content->isAncestorOf(&control)) {
            OpenPopup(panel);
            place();
            return panel.popup;
        }
    }
    return nullptr;
}

void RibbonPage::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    Fit();
}

bool RibbonPage::event(QEvent* event) {
    const bool handled = QWidget::event(event);
    if (event->type() == QEvent::Show || event->type() == QEvent::StyleChange) {
        Fit(); // Only now the buttons have their final size.
    }
    return handled;
}

QWidget* MakeRibbonTab(QWidget* parent, const std::vector<RibbonGroup>& groups) {
    return new RibbonPage(parent, groups);
}

} // namespace spark3d::ui::desktop
