#include "spacemouse_buttons.hpp"

#include "spacemouse_axes.hpp"
#include "spacemouse_panel.hpp"
#include "theme.hpp"

#include "spark3d/ui/icons/icon_library.hpp"
#include "spark3d/ui/shell/command_registry.hpp"

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

constexpr int kRows = 8;

struct Choice {
    std::string id;
    QString label;
    QString icon;
};

/// Every command that a button can run, by name. The first is none.
std::vector<Choice> Choices() {
    std::vector<Choice> choices{
        {"ui.marking_menu", SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Marking Menu")), {}},
        {"view.top", SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Top View")), {}},
        {"view.bottom", SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Bottom View")), {}},
        {"view.front", SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Front View")), {}},
        {"view.back", SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Back View")), {}},
        {"view.left", SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Left View")), {}},
        {"view.right", SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Right View")), {}},
        {"spacemouse.roll_90", SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Roll View +90")), {}},
        {"spacemouse.roll_m90", SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Roll View -90")), {}},
        {"spacemouse.lock_rot", SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Rotation On/Off")), {}},
        {"spacemouse.dominant", SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Dominant On/Off")), {}},
    };
    for (const auto& command : shell::CommandRegistry::Instance().AllCommands()) {
        choices.push_back(
            {command.id, QString::fromStdString(command.label), QString::fromStdString(command.iconName)});
    }
    std::ranges::sort(choices, [](const Choice& a, const Choice& b) {
        return QString::localeAwareCompare(a.label, b.label) < 0;
    });
    choices.insert(choices.begin(), {{}, SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "No Command")), {}});
    return choices;
}

QIcon IconOf(const Choice& choice) {
    return choice.icon.isEmpty()
               ? QIcon()
               : icons::MakeIcon(choice.icon, CurrentTheme().dark ? icons::IconTheme::DesktopDark : icons::IconTheme::DesktopLight);
}

/// Lets the user search for a command beside `field`, and calls `choose` with it.
void OpenChoices(QPushButton& field, const std::vector<Choice>& choices, const std::function<void(const Choice&)>& choose) {
    auto* flyout = new QFrame(&field, Qt::Popup);
    flyout->setAttribute(Qt::WA_DeleteOnClose);
    flyout->setObjectName(QStringLiteral("spaceMouseCommands"));
    flyout->setStyleSheet(Filled(QStringLiteral(R"(
        QFrame#spaceMouseCommands { background: @field; border: 1px solid @faintText; }
        QLineEdit { background: @field; color: @text; border: 1px solid @border; padding: 4px; }
        QListWidget { background: @field; color: @text; border: none; }
        QListWidget::item { padding: 3px; }
        QListWidget::item:selected { background: @hover; color: @text; }
    )"), CurrentTheme()));
    auto* layout = new QVBoxLayout(flyout);
    auto* search = new QLineEdit(flyout);
    search->setPlaceholderText(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Search")));
    auto* list = new QListWidget(flyout);
    for (const auto& choice : choices) {
        new QListWidgetItem(IconOf(choice), choice.label, list);
    }
    layout->addWidget(search);
    layout->addWidget(list);
    QObject::connect(search, &QLineEdit::textChanged, list, [list](const QString& text) {
        int first = -1;
        for (int i = 0; i < list->count(); ++i) {
            const bool fits = list->item(i)->text().contains(text, Qt::CaseInsensitive);
            list->item(i)->setHidden(!fits);
            first = fits && first < 0 ? i : first;
        }
        list->setCurrentRow(first);
    });
    const auto take = [flyout, list, choices, choose]() {
        if (const int row = list->currentRow(); row >= 0) {
            choose(choices[static_cast<std::size_t>(row)]);
            flyout->close();
        }
    };
    QObject::connect(search, &QLineEdit::returnPressed, list, take);
    QObject::connect(list, &QListWidget::itemClicked, list, take);
    flyout->resize(260, 300);
    flyout->move(field.mapToGlobal(QPoint(field.width() + 4, 0)));
    flyout->show();
    search->setFocus();
}

} // namespace

void EditSpaceMouseButtons(SpaceMouseController& device, QWidget* parent) {
    auto& bindings = device.Config().buttonBindings;
    const std::vector<Choice> choices = Choices();

    SpaceMousePanel dialog(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "SpaceMouse Buttons")),
                           SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Buttons")), parent);
    dialog.setObjectName(QStringLiteral("spaceMouseButtons"));
    dialog.Body().addWidget(new QLabel(SpaceMouseName(device), &dialog));

    const int count = SpaceMouseController::ButtonCount(device.ActiveModel());
    auto* grid = new QGridLayout();
    grid->setHorizontalSpacing(8);
    std::vector<QLabel*> tags;
    std::vector<QPushButton*> fields;
    const auto show = [&choices](QPushButton& field, const std::string& id) {
        const auto found = std::ranges::find(choices, id, &Choice::id);
        const Choice& choice = found == choices.end() ? choices.front() : *found;
        field.setText(choice.label);
        field.setIcon(IconOf(choice));
    };
    const auto showAll = [&]() {
        for (int i = 0; i < count; ++i) {
            show(*fields[static_cast<std::size_t>(i)], device.CommandForButton(i));
        }
    };
    for (int i = 0; i < count; ++i) {
        auto* tag = new QLabel(QString::fromUtf8(SpaceMouseController::DefaultButtonLabel(i)), &dialog);
        tag->setObjectName(QStringLiteral("spaceMouseTag%1").arg(i));
        tag->setAlignment(Qt::AlignCenter);
        auto* field = new QPushButton(&dialog);
        field->setObjectName(QStringLiteral("spaceMouseField%1").arg(i));
        field->setAutoDefault(false);
        field->setMinimumWidth(190);
        field->setStyleSheet(QStringLiteral("text-align: left; padding: 5px 8px;"));
        auto* inside = new QHBoxLayout(field);
        inside->setContentsMargins(0, 0, 8, 0);
        auto* arrow = new QLabel(QStringLiteral("\u203A"), field);
        arrow->setAttribute(Qt::WA_TransparentForMouseEvents);
        inside->addWidget(arrow, 0, Qt::AlignRight | Qt::AlignVCenter);
        QObject::connect(field, &QPushButton::clicked, &dialog, [&bindings, &choices, show, field, i]() {
            OpenChoices(*field, choices, [&bindings, show, field, i](const Choice& choice) {
                bindings[i] = choice.id;
                show(*field, choice.id);
            });
        });
        const int column = 2 * (i / kRows);
        grid->addWidget(tag, i % kRows, column);
        grid->addWidget(field, i % kRows, column + 1);
        tags.push_back(tag);
        fields.push_back(field);
    }
    dialog.Body().addLayout(grid);
    auto* hint = new QLabel(
        SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Select a command to change it. A button lights up while you press it.")),
        &dialog);
    hint->setObjectName(QStringLiteral("spaceMouseCaption"));
    dialog.Body().addWidget(hint);
    dialog.Body().addStretch(1);
    auto* restore = dialog.AddButton(SpaceMouseText(QT_TRANSLATE_NOOP("SpaceMouse", "Restore Defaults")));
    restore->setObjectName(QStringLiteral("spaceMouseRestoreButtons"));
    QObject::connect(restore, &QPushButton::clicked, &dialog, [&]() {
        bindings = SpaceMouseConfig::Default().buttonBindings;
        showAll();
    });

    const auto light = [&]() {
        const Theme& theme = CurrentTheme();
        for (int i = 0; i < count; ++i) {
            const bool lit = ((device.LastButtonMask() >> i) & 1u) != 0;
            const QString style = QStringLiteral("background: %1; color: %2; padding: 5px 8px;")
                                      .arg((lit ? theme.accent : theme.tabRow).name(), (lit ? theme.accentText : theme.text).name());
            if (auto* tag = tags[static_cast<std::size_t>(i)]; tag->styleSheet() != style) {
                tag->setStyleSheet(style);
            }
        }
    };
    QTimer timer;
    QObject::connect(&timer, &QTimer::timeout, &dialog, light);
    timer.start(30);
    showAll();
    light();
    device.SetTested(true);
    dialog.exec();
    device.SetTested(false);
}

} // namespace spark3d::ui::desktop
