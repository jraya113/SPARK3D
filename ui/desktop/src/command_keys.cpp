// Keys, the own panel of the ribbon and the right-click menus: everything that the user can change about commands.
#include "alias_box.hpp"
#include "command_catalog.hpp"
#include "command_search.hpp"
#include "customize_window.hpp"
#include "last_command.hpp"
#include "parameter_dialog.hpp"
#include "popup_replay.hpp"
#include "ribbon_builder.hpp"
#include "settings.hpp"
#include "workspace_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/ui/help/help_popup.hpp"
#include "spark3d/ui/shell/command_registry.hpp"

#include <QAction>
#include <QCursor>
#include <QMenu>
#include <QPointer>
#include <QTabWidget>
#include <QToolButton>

#include <algorithm>
#include <set>
#include <string>

namespace spark3d::ui::desktop {

namespace {

constexpr auto kSetting = "customization";
constexpr auto kPlainTip = "plainTip";

QString OnOneLine(QString text) {
    text.remove(QStringLiteral("\n▾"));
    text.replace(QLatin1Char('\n'), QLatin1Char(' '));
    return text;
}

struct Situation {
    const char* id;
    const char* label;
    shell::SelectionContext selection;
    shell::WorkbenchContext workbench;
};
constexpr Situation kSituations[] = {
    {"none", QT_TRANSLATE_NOOP("DesktopWorkspace", "Nothing selected"), shell::SelectionContext::None, shell::WorkbenchContext::Part},
    {"face", QT_TRANSLATE_NOOP("DesktopWorkspace", "A face"), shell::SelectionContext::PlanarFace, shell::WorkbenchContext::Part},
    {"edge", QT_TRANSLATE_NOOP("DesktopWorkspace", "An edge"), shell::SelectionContext::Edge, shell::WorkbenchContext::Part},
    {"body", QT_TRANSLATE_NOOP("DesktopWorkspace", "A body"), shell::SelectionContext::SolidBody, shell::WorkbenchContext::Part},
    {"sketch", QT_TRANSLATE_NOOP("DesktopWorkspace", "A sketch is open"), shell::SelectionContext::None,
     shell::WorkbenchContext::ActiveSketch},
};

} // namespace

void DesktopWorkspace::BuildCatalog() {
    catalog_ = std::make_shared<CommandCatalog>();
    const auto& registry = shell::CommandRegistry::Instance();
    const auto placeOf = [](const std::string& id, bool sketchOnly) {
        if (sketchOnly) {
            return CommandPlace::Sketch;
        }
        if (id.starts_with("file.") || id.starts_with("edit.") || id.starts_with("view.") || id.starts_with("help.")) {
            return CommandPlace::Everywhere;
        }
        // These also work in a part: the first two start an assembly, and bodies of a part can be welded.
        static const std::set<std::string> kAlsoInParts{"asm.place", "asm.create", "asm.weld", "asm.weld_all"};
        return id.starts_with("asm.") && !kAlsoInParts.contains(id) ? CommandPlace::Assembly : CommandPlace::Model;
    };
    const auto add = [&](QObject* control, const QString& text, const QString& group, CommandPlace place) {
        QString id = control->property("command").toString();
        const auto* command = registry.FindById(id.isEmpty() ? control->objectName().toStdString() : id.toStdString());
        id = command ? QString::fromStdString(command->id) : control->objectName();
        if (id.isEmpty() || id == QLatin1String("ui.toggle_mode") || id == QLatin1String(kFinishEnvironment)) {
            return;
        }
        const QString icon = command ? QString::fromStdString(command->iconName) : control->property("iconName").toString();
        // The registry has the full name. A button can be shorter, because its panel says the rest.
        catalog_->Add({id, command ? QString::fromStdString(command->label) : OnOneLine(text), group, icon, command ? placeOf(command->id, command->sketchOnly) : place,
                       command ? NormalKeys(QString::fromStdString(command->shortcut)) : StandardKeysOfButton(id)});
        commandControls_[id].push_back(control);
    };
    for (int i = 0; i < ribbon_->count(); ++i) {
        const QString tab = ribbon_->tabText(i);
        const auto place = i == sketchTabIndex_                                    ? CommandPlace::Sketch
                           : i == drawingTabIndex_ || i == sheetAnnotateTabIndex_  ? CommandPlace::Drawing
                           : i == renderTabIndex_ || i == pdmTabIndex_ || tab == tr("View") || tab == tr("Manage") || tab == tr("Tools") || tab == tr("Addons") ||
                                   tab == tr("Flat Pattern")
                               ? CommandPlace::Everywhere
                               : CommandPlace::Model;
        for (auto* button : ribbon_->widget(i)->findChildren<QToolButton*>()) {
            for (const auto* menu : button->findChildren<QMenu*>(Qt::FindDirectChildrenOnly)) {
                for (auto* action : menu->actions()) {
                    if (!action->objectName().isEmpty()) {
                        add(action, action->text(), tab, place);
                    }
                }
            }
            if (!dynamic_cast<DropButton*>(button) && !button->objectName().isEmpty()) {
                add(button, button->text(), tab, place);
            }
        }
        if (place == CommandPlace::Model) {
            RememberButtonsOf(*ribbon_->widget(i), catalog_, lastCommand_);
        }
    }
    for (auto* button : findChildren<QToolButton*>()) {
        // Those above the ribbon and beside the selection
        if (const QString id = button->property("command").toString(); !id.isEmpty() && !ribbon_->isAncestorOf(button)) {
            commandControls_[id].push_back(button);
        }
    }
    for (const auto& command : registry.AllCommands()) {
        if (command.id == "ui.toggle_mode") {
            continue; // The shell owns the mode switch, because it must work in tablet mode too.
        }
        const QString id = QString::fromStdString(command.id);
        const QString group = command.id.starts_with("file.")   ? tr("File")
                              : command.id.starts_with("edit.") ? tr("Edit")
                              : command.id.starts_with("view.") ? tr("View")
                              : command.id.starts_with("help.") ? tr("Help")
                                                                : tr("Other");
        catalog_->Add({id, QString::fromStdString(command.label), group, QString::fromStdString(command.iconName),
                       placeOf(command.id, command.sketchOnly), NormalKeys(QString::fromStdString(command.shortcut))});
    }
    if (const auto stored = CustomizationFrom(Settings().value(QLatin1String(kSetting)).toByteArray())) {
        catalog_->SetChanges(*stored);
    }
}

bool DesktopWorkspace::WorksHere(const CatalogCommand& command) const {
    if (atHome_) {
        return command.id.startsWith(QLatin1String("file.")) || command.id.startsWith(QLatin1String("help."));
    }
    const bool inModel = !inSketch_ && !drawingShown_ && !renderShown_ && !pdmShown_;
    if (command.id.startsWith(QLatin1String("view.")) && (drawingShown_ || pdmShown_)) {
        return command.id == QLatin1String("view.fit_all");
    }
    if (command.id.startsWith(QLatin1String("sheet."))) {
        // As in Autodesk Inventor, where only sheet metal parts have these. Otherwise F would have to wait for FA.
        return inModel && ribbon_->tabText(ribbon_->currentIndex()) == tr("Sheet Metal");
    }
    switch (command.place) {
    case CommandPlace::Everywhere: return true;
    case CommandPlace::Model: return inModel;
    case CommandPlace::Assembly: return inModel && HasComponents();
    case CommandPlace::Sketch: return inSketch_;
    case CommandPlace::Drawing: return drawingShown_;
    }
    return false;
}

void DesktopWorkspace::BuildShortcuts() {
    auto* escape = new QAction(tr("Stop the tool"), this);
    escape->setShortcut(Qt::Key_Escape);
    escape->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    escape->setEnabled(false);
    connect(escape, &QAction::triggered, this, &DesktopWorkspace::OnSketchEscape);
    addAction(escape);
    sketchShortcuts_.push_back(escape);

    BuildCatalog();
    aliasBox_ = new AliasBox(
        *catalog_,
        [this](const QString& typed) {
            auto found = catalog_->Matching(typed, [](CommandPlace) { return true; });
            std::erase_if(found, [this](const auto* command) { return !WorksHere(*command); });
            return found;
        },
        this);
    connect(aliasBox_, &AliasBox::Chosen, this, &DesktopWorkspace::RunCatalogCommand);
    connect(aliasBox_, &AliasBox::Typed, this, [this](const QString& typed, bool fits) {
        if (!typed.isEmpty()) {
            emit StatusMessage(fits ? tr("Command: %1").arg(typed) : tr("No command begins with %1. Esc starts over.").arg(typed));
        }
    });
    help_->SetShortcuts([this](const QStringList& ids) {
        for (const auto& id : ids) {
            for (const auto& [command, controls] : commandControls_) {
                const bool isIt = command == id || std::any_of(controls.begin(), controls.end(), [&id](const auto& control) {
                                      return control && control->objectName() == id;
                                  });
                if (isIt && !catalog_->KeysOf(command).isEmpty()) {
                    return catalog_->KeysOf(command);
                }
            }
            if (const QString keys = catalog_->KeysOf(id); !keys.isEmpty()) {
                return keys;
            }
            if (id == QLatin1String("ui.toggle_mode")) { // The shell has this one, so it is not in the catalog.
                return StandardKeysOfButton(id);
            }
        }
        return QString();
    });
    for (const auto& command : shell::CommandRegistry::Instance().AllCommands()) {
        if (command.id != "ui.toggle_mode") {
            MakeKeyAction(*catalog_->Find(QString::fromStdString(command.id)));
        }
    }
    ApplyCustomization();
}

QAction* DesktopWorkspace::MakeKeyAction(const CatalogCommand& command) {
    auto* action = new QAction(command.label, this);
    action->setObjectName(command.id);
    // The tablet workspace is in the same window, so stay silent while it is shown.
    action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
    connect(action, &QAction::triggered, this, [this, id = command.id]() { RunCatalogCommand(id); });
    addAction(action);
    keyActions_[command.id] = action;
    const bool always = command.id.startsWith(QLatin1String("file.")) || command.id.startsWith(QLatin1String("edit.")) ||
                        command.id == QLatin1String("view.fit_all");
    if (command.place == CommandPlace::Sketch) {
        action->setEnabled(inSketch_);
        sketchShortcuts_.push_back(action);
    } else if (command.place == CommandPlace::Drawing) {
        action->setEnabled(drawingShown_);
        drawingShortcuts_.push_back(action);
    } else if (!always) {
        action->setEnabled(!drawingShown_ && (!inSketch_ || command.id.startsWith(QLatin1String("view."))));
        modelShortcuts_.push_back(action); // Delete, for one, belongs to the sketch while one is open.
    }
    return action;
}

void DesktopWorkspace::ApplyCustomization() {
    for (const auto& command : catalog_->All()) {
        const QString keys = catalog_->KeysOf(command.id);
        const bool combination = !keys.isEmpty() && !IsAlias(keys);
        const auto known = keyActions_.find(command.id);
        if (known != keyActions_.end()) {
            known->second->setShortcut(combination ? QKeySequence(keys, QKeySequence::PortableText) : QKeySequence());
        } else if (combination) {
            MakeKeyAction(command)->setShortcut(QKeySequence(keys, QKeySequence::PortableText));
        }
        for (const auto& control : commandControls_[command.id]) {
            if (!control) {
                continue;
            }
            if (!control->property(kPlainTip).isValid()) {
                control->setProperty(kPlainTip, control->property("toolTip"));
            }
            const QString plain = control->property(kPlainTip).toString();
            control->setProperty("toolTip", keys.isEmpty() ? plain : tr("%1\nShortcut: %2").arg(plain, keys));
        }
    }

    // Letters are typed one after the other, so every first letter opens the box for them.
    for (auto* action : aliasActions_) {
        removeAction(action);
        delete action;
    }
    aliasActions_.clear();
    for (const auto& letter : catalog_->FirstLetters()) {
        auto* action = new QAction(letter, this);
        action->setObjectName(QStringLiteral("alias.") + letter);
        action->setShortcut(QKeySequence(letter));
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        action->setAutoRepeat(false);
        connect(action, &QAction::triggered, this, [this, letter]() {
            HidePickHint();
            aliasBox_->Begin(letter, mapFromGlobal(QCursor::pos()));
        });
        addAction(action);
        aliasActions_.push_back(action);
    }
    ShowOwnPanel();
}

void DesktopWorkspace::ShowOwnPanel() {
    const auto& changes = catalog_->Changes();
    int tab = 0;
    for (int i = 0; i < ribbon_->count(); ++i) {
        if (ribbon_->tabText(i) == changes.ribbonTab) {
            tab = i;
        }
    }
    for (int i = 0; i < ribbon_->count(); ++i) {
        auto* page = dynamic_cast<RibbonPage*>(ribbon_->widget(i));
        if (!page) {
            continue;
        }
        RibbonGroup group{tr("My Commands"), {}, true};
        for (const auto& id : changes.ribbon) {
            const auto* command = i == tab ? catalog_->Find(id) : nullptr;
            if (!command) {
                continue;
            }
            const QString keys = catalog_->KeysOf(id);
            auto* button = MakeLargeButton(this, command->label, command->icon);
            button->setObjectName(QStringLiteral("own.") + id);
            button->setToolTip(keys.isEmpty() ? command->label : tr("%1 (%2)").arg(command->label, keys));
            connect(button, &QToolButton::clicked, this, [this, button, id]() {
                if (auto* window = button->window(); window->windowType() == Qt::Popup) {
                    window->close(); // A folded panel closes before its command opens anything.
                }
                RunCatalogCommand(id);
            });
            group.items.push_back(button);
        }
        page->SetOwnPanel(group);
    }
}

void DesktopWorkspace::RunCatalogCommand(const QString& id) {
    if (id == QLatin1String("model.delete_heal")) {
        RunDelete();
        return;
    }
    const auto controls = commandControls_.find(id);
    if (shell::CommandRegistry::Instance().FindById(id.toStdString()) || id.startsWith(QLatin1String("sketch.")) ||
        controls == commandControls_.end()) {
        ExecuteRegistryCommand(id);
        return;
    }
    for (const auto& control : controls->second) {
        if (control) {
            const auto* command = catalog_->Find(id);
            PressInRibbon(control, command ? command->label : id);
            return;
        }
    }
}

void DesktopWorkspace::BuildCommandSearch(QLineEdit* search) {
    const auto stateOf = [this](const CatalogCommand& command) {
        const auto controls = commandControls_.find(command.id);
        const bool isRegistered = shell::CommandRegistry::Instance().FindById(command.id.toStdString()) != nullptr;
        SearchContext now{atHome_, inSketch_, HasComponents(), presentation_ || drawingFile_, true};
        if (!isRegistered && controls != commandControls_.end()) {
            now.isEnabled = std::any_of(controls->second.begin(), controls->second.end(), [](const auto& control) {
                return control && control->property("enabled").toBool();
            });
        }
        return now;
    };
    const auto tipOf = [this](const CatalogCommand& command) {
        const auto controls = commandControls_.find(command.id);
        const bool has = controls != commandControls_.end() && !controls->second.empty() && controls->second.front();
        return has ? controls->second.front()->property(kPlainTip).toString() : QString();
    };
    auto* found = new CommandSearch(*search, [this]() { return catalog_.get(); }, stateOf, tipOf, this);
    connect(found, &CommandSearch::Chosen, this, [this](const QString& id) {
        viewportHost_->setFocus();
        RunCatalogCommand(id);
    });
    connect(found, &CommandSearch::Refused, this, &DesktopWorkspace::Refuse);
    connect(found, &CommandSearch::Left, this, [this]() { viewportHost_->setFocus(); });
    new PopupReplay(this);
}

void DesktopWorkspace::RunDelete() {
    if (DeleteInSimulation()) {
        return;
    }
    if (const int view = FocusedView(); view != 0) {
        ParameterDialog::RunCommand(this, [this, view]() { DeleteView(view); });
    } else if (const QString feature = FocusedFeature(); !feature.isEmpty()) {
        ParameterDialog::RunCommand(this, [this, feature]() { DeleteFeature(feature); });
    } else if (const int annotation = FocusedAnnotation(); annotation != 0) {
        ParameterDialog::RunCommand(this, [this, annotation]() { commands_->annotations.DeleteAnnotation(annotation); });
    } else {
        ExecuteRegistryCommand(QStringLiteral("model.delete_heal"));
    }
}

void DesktopWorkspace::PressInRibbon(QObject* control, const QString& name) {
    auto* action = qobject_cast<QAction*>(control);
    auto* button = qobject_cast<QToolButton*>(control);
    int tab = -1;
    for (int i = 0; i < ribbon_->count(); ++i) {
        for (QObject* above = control; above; above = above->parent()) {
            if (above == ribbon_->widget(i)) {
                tab = i;
            }
        }
    }
    const bool canRun = (action ? action->isEnabled() : button && button->isEnabled()) && ribbon_->isEnabled() &&
                        (tab < 0 || (ribbon_->isTabEnabled(tab) && (!atHome_ || ShowsTab(tab))));
    if (!canRun) {
        Refuse(tr("%1 cannot be used right now.").arg(name));
        return;
    }
    viewportHost_->setFocus();
    // A drawing command needs the sheet, a render command the picture, and all others need the model.
    if (tab >= 0 && (tab == drawingTabIndex_ || tab == renderTabIndex_ || tab == pdmTabIndex_)) {
        ribbon_->setCurrentIndex(tab);
    } else if (tab >= 0 && tab == sheetAnnotateTabIndex_) {
        if (!drawingShown_) {
            ribbon_->setCurrentIndex(drawingTabIndex_); // The other tab comes with the sheet.
        }
        ribbon_->setCurrentIndex(sheetAnnotateTabIndex_);
    } else {
        LeaveDrawing();
    }
    if (action) {
        action->trigger();
        return;
    }
    if (!button->menu() || button->popupMode() != QToolButton::InstantPopup) {
        button->click();
        return;
    }
    // The list opens beside its button, which needs its place first. Not with click(), which can open it too early.
    if (tab >= 0 && !button->isVisible()) {
        ribbon_->setCurrentIndex(tab);
    }
    auto* page = tab >= 0 ? dynamic_cast<RibbonPage*>(ribbon_->widget(tab)) : nullptr;
    const QPointer<QWidget> opened = page ? page->Uncover(*button) : nullptr;
    button->showMenu(); // Until the list is closed
    if (opened) {
        opened->hide();
    }
}

void DesktopWorkspace::OnCustomize(int page) {
    QStringList tabs;
    for (int i = 0; i < ribbon_->count(); ++i) {
        tabs << ribbon_->tabText(i);
    }
    const auto& registry = shell::CommandRegistry::Instance();
    std::vector<MenuSituation> situations;
    for (const auto& situation : kSituations) {
        MenuSituation one{QString::fromLatin1(situation.id), tr(situation.label), {}};
        const auto ids = registry.GetMarkingMenuSectors(situation.selection, situation.workbench);
        std::transform(ids.begin(), ids.end(), one.standard.begin(), [](const auto& id) { return QString::fromStdString(id); });
        situations.push_back(one);
    }
    CustomizeWindow window(*catalog_, tabs, situations, this);
    window.findChild<QTabWidget*>(QStringLiteral("customizePages"))->setCurrentIndex(page);
    connect(&window, &CustomizeWindow::Changed, this, [this, &window]() {
        catalog_->SetChanges(window.Changes());
        Settings().setValue(QLatin1String(kSetting), ToJson(window.Changes()));
        ApplyCustomization();
    });
    window.exec();
}

std::optional<std::array<QString, 8>> DesktopWorkspace::OwnMenu(shell::SelectionContext selection, bool sketch) const {
    const auto same = std::find_if(std::begin(kSituations), std::end(kSituations), [&](const auto& situation) {
        return sketch ? situation.workbench == shell::WorkbenchContext::ActiveSketch
                      : situation.workbench == shell::WorkbenchContext::Part && situation.selection == selection;
    });
    if (same == std::end(kSituations)) {
        return std::nullopt;
    }
    const auto& menus = catalog_->Changes().menus;
    const auto own = menus.find(QString::fromLatin1(same->id));
    if (own == menus.end()) {
        return std::nullopt;
    }
    return own->second;
}

} // namespace spark3d::ui::desktop
