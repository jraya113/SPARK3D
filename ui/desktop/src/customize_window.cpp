#include "customize_window.hpp"
#include "file_dialogs.hpp"

#include "spark3d/ui/desktop/cad_icons.hpp"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace spark3d::ui::desktop {

namespace {

constexpr int kId = Qt::UserRole;

QPushButton* MakeButton(QWidget* parent, const char* name, const QString& text) {
    auto* button = new QPushButton(text, parent);
    button->setObjectName(QLatin1String(name));
    button->setAutoDefault(false);
    return button;
}

bool Fits(const CatalogCommand& command, const QString& group, const QString& text) {
    return (group.isEmpty() || command.group == group) &&
           (text.isEmpty() || command.label.contains(text, Qt::CaseInsensitive) || command.id.contains(text, Qt::CaseInsensitive));
}

} // namespace

bool KeyEdit::event(QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride) {
        event->accept(); // Keys that start something elsewhere can be typed here.
        return true;
    }
    if (event->type() == QEvent::KeyPress) {
        if (const auto* key = static_cast<const QKeyEvent*>(event); key->key() == Qt::Key_Tab || key->key() == Qt::Key_Backtab) {
            return QLineEdit::event(event);
        }
        keyPressEvent(static_cast<QKeyEvent*>(event));
        return true;
    }
    return QLineEdit::event(event);
}

void KeyEdit::keyPressEvent(QKeyEvent* event) {
    const int key = event->key();
    event->accept();
    if (key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Meta || key == Qt::Key_AltGr ||
        key == Qt::Key_unknown || key == 0) {
        return;
    }
    if (key == Qt::Key_Return || key == Qt::Key_Enter) {
        emit returnPressed();
        return;
    }
    if (key == Qt::Key_Escape) {
        event->ignore();
        return;
    }
    if ((key == Qt::Key_Backspace || key == Qt::Key_Delete) && event->modifiers() == Qt::NoModifier) {
        IsAlias(text()) ? backspace() : clear();
        return;
    }
    const auto held = event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::ShiftModifier | Qt::MetaModifier);
    const QString typed = event->text().toUpper();
    if (!(held & ~Qt::ShiftModifier) && IsAlias(typed)) {
        setText((IsAlias(text()) ? text() : QString()) + typed);
        return;
    }
    setText(QKeySequence(QKeyCombination(held, static_cast<Qt::Key>(key))).toString(QKeySequence::PortableText));
}

CustomizeWindow::CustomizeWindow(const CommandCatalog& catalog, const QStringList& tabs, const std::vector<MenuSituation>& situations,
                                 QWidget* parent)
    : QDialog(parent),
      catalog_(catalog),
      situations_(situations) {
    setObjectName(QStringLiteral("customizeWindow"));
    setWindowTitle(tr("Customize"));
    resize(720, 560);
    auto* layout = new QVBoxLayout(this);
    auto* pages = new QTabWidget(this);
    pages->setObjectName(QStringLiteral("customizePages"));
    pages->addTab(MakeRibbonPage(tabs), tr("Ribbon"));
    pages->addTab(MakeKeyPage(), tr("Keyboard"));
    pages->addTab(MakeMenuPage(), tr("Marking Menu"));
    layout->addWidget(pages);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
    auto* import = MakeButton(this, "importCustomization", tr("Import..."));
    auto* save = MakeButton(this, "exportCustomization", tr("Export..."));
    buttons->addButton(import, QDialogButtonBox::ActionRole);
    buttons->addButton(save, QDialogButtonBox::ActionRole);
    connect(import, &QPushButton::clicked, this, &CustomizeWindow::Import);
    connect(save, &QPushButton::clicked, this, &CustomizeWindow::Export);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    ShowAll();
}

void CustomizeWindow::FillGroups(QComboBox& box) const {
    box.addItem(tr("All"), QString());
    for (const auto& command : catalog_.All()) {
        if (box.findData(command.group) < 0) {
            box.addItem(command.group, command.group);
        }
    }
}

QWidget* CustomizeWindow::MakeChooser(Chooser& chooser, const QString& name) {
    auto* side = new QWidget(this);
    auto* layout = new QVBoxLayout(side);
    layout->setContentsMargins(0, 0, 0, 0);
    chooser.group = new QComboBox(side);
    chooser.group->setObjectName(name + QStringLiteral("Group"));
    FillGroups(*chooser.group);
    chooser.search = new QLineEdit(side);
    chooser.search->setObjectName(name + QStringLiteral("Search"));
    chooser.search->setPlaceholderText(tr("Search commands"));
    chooser.search->setClearButtonEnabled(true);
    chooser.list = new QListWidget(side);
    chooser.list->setObjectName(name + QStringLiteral("List"));
    layout->addWidget(chooser.group);
    layout->addWidget(chooser.search);
    layout->addWidget(chooser.list);
    const auto fill = [this, &chooser]() { FillChooser(chooser); };
    connect(chooser.group, &QComboBox::currentIndexChanged, this, fill);
    connect(chooser.search, &QLineEdit::textChanged, this, fill);
    FillChooser(chooser);
    return side;
}

void CustomizeWindow::FillChooser(const Chooser& chooser) const {
    chooser.list->clear();
    for (const auto& command : catalog_.All()) {
        if (Fits(command, chooser.group->currentData().toString(), chooser.search->text().trimmed())) {
            auto* item = new QListWidgetItem(MakeCadIcon(command.icon, 16), tr("%1 (%2)").arg(command.label, command.group), chooser.list);
            item->setData(kId, command.id);
        }
    }
}

// --- Ribbon ---

QWidget* CustomizeWindow::MakeRibbonPage(const QStringList& tabs) {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    auto* note = new QLabel(tr("These commands get a panel of their own, named My Commands."), page);
    note->setWordWrap(true);
    layout->addWidget(note);
    auto* place = new QHBoxLayout;
    place->addWidget(new QLabel(tr("On the tab:"), page));
    ownTab_ = new QComboBox(page);
    ownTab_->setObjectName(QStringLiteral("ownPanelTab"));
    ownTab_->addItems(tabs);
    place->addWidget(ownTab_, 1);
    layout->addLayout(place);
    auto* row = new QHBoxLayout;
    row->addWidget(MakeChooser(ribbonCommands_, QStringLiteral("ribbonCommand")), 1);
    auto* middle = new QVBoxLayout;
    middle->addStretch(1);
    auto* add = MakeButton(page, "addToRibbon", tr("Add >>"));
    auto* remove = MakeButton(page, "removeFromRibbon", tr("<< Remove"));
    auto* up = MakeButton(page, "ribbonUp", tr("Move Up"));
    auto* down = MakeButton(page, "ribbonDown", tr("Move Down"));
    for (auto* button : {add, remove, up, down}) {
        middle->addWidget(button);
    }
    middle->addStretch(1);
    row->addLayout(middle);
    own_ = new QListWidget(page);
    own_->setObjectName(QStringLiteral("ownPanelList"));
    row->addWidget(own_, 1);
    layout->addLayout(row, 1);

    const auto put = [this]() {
        const auto* item = ribbonCommands_.list->currentItem();
        auto changes = catalog_.Changes();
        if (item && !changes.ribbon.contains(item->data(kId).toString())) {
            changes.ribbon << item->data(kId).toString();
            Change(changes);
            FillRibbon(static_cast<int>(changes.ribbon.size()) - 1);
        }
    };
    connect(add, &QPushButton::clicked, this, put);
    connect(ribbonCommands_.list, &QListWidget::itemDoubleClicked, this, put);
    connect(remove, &QPushButton::clicked, this, [this]() {
        auto changes = catalog_.Changes();
        if (const int at = own_->currentRow(); at >= 0) {
            changes.ribbon.removeAt(at);
            Change(changes);
            FillRibbon(std::min(at, static_cast<int>(changes.ribbon.size()) - 1));
        }
    });
    const auto move = [this](int by) {
        auto changes = catalog_.Changes();
        const int from = own_->currentRow();
        const int to = from + by;
        if (from >= 0 && to >= 0 && to < changes.ribbon.size()) {
            changes.ribbon.move(from, to);
            Change(changes);
            FillRibbon(to);
        }
    };
    connect(up, &QPushButton::clicked, this, [move]() { move(-1); });
    connect(down, &QPushButton::clicked, this, [move]() { move(1); });
    connect(ownTab_, &QComboBox::activated, this, [this]() {
        auto changes = catalog_.Changes();
        changes.ribbonTab = ownTab_->currentText();
        Change(changes);
    });
    return page;
}

void CustomizeWindow::FillRibbon(int current) {
    own_->clear();
    for (const auto& id : catalog_.Changes().ribbon) {
        const auto* command = catalog_.Find(id);
        own_->addItem(new QListWidgetItem(command ? MakeCadIcon(command->icon, 16) : QIcon(), command ? command->label : id));
    }
    own_->setCurrentRow(current);
    ownTab_->setCurrentIndex(std::max(0, ownTab_->findText(catalog_.Changes().ribbonTab)));
}

// --- Keyboard ---

QWidget* CustomizeWindow::MakeKeyPage() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    auto* top = new QHBoxLayout;
    keyGroup_ = new QComboBox(page);
    keyGroup_->setObjectName(QStringLiteral("keyGroup"));
    FillGroups(*keyGroup_);
    keyFilter_ = new QComboBox(page);
    keyFilter_->setObjectName(QStringLiteral("keyFilter"));
    keyFilter_->addItems({tr("All"), tr("Assigned"), tr("Unassigned"), tr("Changed")});
    keySearch_ = new QLineEdit(page);
    keySearch_->setObjectName(QStringLiteral("keySearch"));
    keySearch_->setPlaceholderText(tr("Search commands"));
    keySearch_->setClearButtonEnabled(true);
    top->addWidget(keyGroup_);
    top->addWidget(keyFilter_);
    top->addWidget(keySearch_, 1);
    layout->addLayout(top);

    keyTable_ = new QTableWidget(page);
    keyTable_->setObjectName(QStringLiteral("keyTable"));
    keyTable_->setColumnCount(3);
    keyTable_->setHorizontalHeaderLabels({tr("Keys"), tr("Command"), tr("Tab")});
    keyTable_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    keyTable_->setColumnWidth(0, 130);
    keyTable_->setColumnWidth(2, 150);
    keyTable_->verticalHeader()->hide();
    keyTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    keyTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    keyTable_->setSelectionMode(QAbstractItemView::SingleSelection);
    layout->addWidget(keyTable_, 1);

    auto* row = new QHBoxLayout;
    row->addWidget(new QLabel(tr("New keys:"), page));
    keyEdit_ = new KeyEdit(page);
    keyEdit_->setObjectName(QStringLiteral("keyEdit"));
    keyEdit_->setPlaceholderText(tr("Press the keys"));
    row->addWidget(keyEdit_, 1);
    assign_ = MakeButton(page, "assignKeys", tr("Assign"));
    auto* remove = MakeButton(page, "removeKeys", tr("Remove"));
    auto* standard = MakeButton(page, "standardKeys", tr("Restore"));
    row->addWidget(assign_);
    row->addWidget(remove);
    row->addWidget(standard);
    layout->addLayout(row);
    keyNote_ = new QLabel(page);
    keyNote_->setObjectName(QStringLiteral("keyNote"));
    keyNote_->setWordWrap(true);
    layout->addWidget(keyNote_);
    auto* bottom = new QHBoxLayout;
    auto* copy = MakeButton(page, "copyKeys", tr("Copy List"));
    auto* restore = MakeButton(page, "restoreKeys", tr("Restore All Keys"));
    bottom->addStretch(1);
    bottom->addWidget(copy);
    bottom->addWidget(restore);
    layout->addLayout(bottom);

    connect(keyGroup_, &QComboBox::currentIndexChanged, this, &CustomizeWindow::FillKeys);
    connect(keyFilter_, &QComboBox::currentIndexChanged, this, &CustomizeWindow::FillKeys);
    connect(keySearch_, &QLineEdit::textChanged, this, &CustomizeWindow::FillKeys);
    connect(keyTable_, &QTableWidget::itemSelectionChanged, this, [this]() {
        keyEdit_->clear();
        ShowKeys();
    });
    connect(keyTable_, &QTableWidget::cellDoubleClicked, this, [this]() { keyEdit_->setFocus(); });
    connect(keyEdit_, &QLineEdit::textChanged, this, &CustomizeWindow::ShowKeys);
    const auto assign = [this]() {
        if (assign_->isEnabled()) {
            AssignKeys(keyEdit_->text());
        }
    };
    connect(assign_, &QPushButton::clicked, this, assign);
    connect(keyEdit_, &QLineEdit::returnPressed, this, assign);
    connect(remove, &QPushButton::clicked, this, [this]() { AssignKeys({}); });
    connect(standard, &QPushButton::clicked, this, [this]() {
        if (const auto* command = catalog_.Find(ChosenKeyCommand())) {
            AssignKeys(command->standardKeys);
        }
    });
    connect(restore, &QPushButton::clicked, this, [this]() {
        auto changes = catalog_.Changes();
        changes.keys.clear();
        Change(changes);
        FillKeys();
    });
    connect(copy, &QPushButton::clicked, this, [this]() {
        QString text;
        for (const auto& command : catalog_.All()) {
            if (const QString keys = catalog_.KeysOf(command.id); !keys.isEmpty()) {
                text += QStringLiteral("%1\t%2\t%3\n").arg(command.label, keys, command.group);
            }
        }
        QApplication::clipboard()->setText(text);
        keyNote_->setText(tr("The list is on the clipboard."));
    });
    return page;
}

QString CustomizeWindow::ChosenKeyCommand() const {
    const auto* item = keyTable_->item(keyTable_->currentRow(), 0);
    return item ? item->data(kId).toString() : QString();
}

void CustomizeWindow::FillKeys() {
    const QString chosen = ChosenKeyCommand();
    int row = 0;
    int current = -1;
    {
        const QSignalBlocker quiet(keyTable_);
        keyTable_->setRowCount(0);
        for (const auto& command : catalog_.All()) {
            const QString keys = catalog_.KeysOf(command.id);
            const int filter = keyFilter_->currentIndex();
            if (!Fits(command, keyGroup_->currentData().toString(), keySearch_->text().trimmed()) || (filter == 1 && keys.isEmpty()) ||
                (filter == 2 && !keys.isEmpty()) || (filter == 3 && !catalog_.Changes().keys.contains(command.id))) {
                continue;
            }
            keyTable_->insertRow(row);
            auto* first = new QTableWidgetItem(keys);
            first->setData(kId, command.id);
            keyTable_->setItem(row, 0, first);
            keyTable_->setItem(row, 1, new QTableWidgetItem(MakeCadIcon(command.icon, 16), command.label));
            keyTable_->setItem(row, 2, new QTableWidgetItem(command.group));
            current = command.id == chosen ? row : current;
            ++row;
        }
        keyTable_->setCurrentCell(current < 0 && row > 0 ? 0 : current, 0);
    }
    ShowKeys();
}

void CustomizeWindow::ShowKeys() {
    const QString keys = keyEdit_->text();
    const QString id = ChosenKeyCommand();
    const QString problem = CommandCatalog::ProblemOf(keys);
    assign_->setEnabled(!id.isEmpty() && !keys.isEmpty() && problem.isEmpty());
    if (!problem.isEmpty()) {
        keyNote_->setText(problem);
        return;
    }
    QStringList others;
    for (const auto* command : catalog_.Clashes(id, keys)) {
        others << tr("%1 (%2)").arg(command->label, command->group);
    }
    keyNote_->setText(others.isEmpty() ? tr("Letters are typed one after the other, such as CH. Combinations are held, such as Ctrl+Shift+L.")
                                       : tr("%1 has these keys now and will lose them.").arg(others.join(tr(", "))));
}

void CustomizeWindow::AssignKeys(const QString& keys) {
    const QString id = ChosenKeyCommand();
    if (id.isEmpty()) {
        return;
    }
    for (const auto* other : catalog_.Clashes(id, keys)) {
        catalog_.SetKeys(other->id, {});
    }
    catalog_.SetKeys(id, keys);
    keyEdit_->clear();
    emit Changed();
    FillKeys();
}

// --- Right-click menu ---

QWidget* CustomizeWindow::MakeMenuPage() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    auto* top = new QHBoxLayout;
    top->addWidget(new QLabel(tr("When you right-click with:"), page));
    situation_ = new QComboBox(page);
    situation_->setObjectName(QStringLiteral("menuSituation"));
    for (const auto& one : situations_) {
        situation_->addItem(one.label, one.id);
    }
    top->addWidget(situation_, 1);
    auto* restore = MakeButton(page, "restoreMenu", tr("Restore This Menu"));
    top->addWidget(restore);
    layout->addLayout(top);
    auto* note = new QLabel(tr("Click a place in the menu, then double-click the command for it."), page);
    layout->addWidget(note);

    auto* grid = new QGridLayout;
    constexpr std::array<std::array<int, 2>, 8> kCells{{{0, 1}, {0, 2}, {1, 2}, {2, 2}, {2, 1}, {2, 0}, {1, 0}, {0, 0}}};
    for (std::size_t i = 0; i < places_.size(); ++i) {
        auto* button = new QToolButton(page);
        button->setObjectName(QStringLiteral("menuPlace%1").arg(i));
        button->setCheckable(true);
        button->setAutoExclusive(true);
        button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        button->setMinimumHeight(30);
        connect(button, &QToolButton::clicked, this, [this, i]() { place_ = static_cast<int>(i); });
        places_[i] = button;
        grid->addWidget(button, kCells[i][0], kCells[i][1]);
    }
    layout->addLayout(grid);
    layout->addWidget(MakeChooser(menuCommands_, QStringLiteral("menuCommand")), 1);
    auto* row = new QHBoxLayout;
    auto* put = MakeButton(page, "putInMenu", tr("Put Here"));
    auto* empty = MakeButton(page, "emptyMenuPlace", tr("Leave Empty"));
    row->addStretch(1);
    row->addWidget(put);
    row->addWidget(empty);
    layout->addLayout(row);

    const auto take = [this]() {
        if (const auto* item = menuCommands_.list->currentItem()) {
            SetMenuCommand(item->data(kId).toString());
        }
    };
    connect(put, &QPushButton::clicked, this, take);
    connect(menuCommands_.list, &QListWidget::itemDoubleClicked, this, take);
    connect(empty, &QPushButton::clicked, this, [this]() { SetMenuCommand({}); });
    connect(situation_, &QComboBox::currentIndexChanged, this, &CustomizeWindow::ShowMenu);
    connect(restore, &QPushButton::clicked, this, [this]() {
        auto changes = catalog_.Changes();
        changes.menus.erase(CurrentSituation().id);
        Change(changes);
        ShowMenu();
    });
    return page;
}

const MenuSituation& CustomizeWindow::CurrentSituation() const {
    return situations_[static_cast<std::size_t>(std::max(0, situation_->currentIndex()))];
}

std::array<QString, 8> CustomizeWindow::CurrentMenu() const {
    const auto& menus = catalog_.Changes().menus;
    const auto it = menus.find(CurrentSituation().id);
    return it == menus.end() ? CurrentSituation().standard : it->second;
}

void CustomizeWindow::ShowMenu() {
    const auto menu = CurrentMenu();
    for (std::size_t i = 0; i < places_.size(); ++i) {
        const auto* command = catalog_.Find(menu[i]);
        places_[i]->setText(command ? command->label : tr("(empty)"));
        places_[i]->setIcon(command ? MakeCadIcon(command->icon, 16) : QIcon());
    }
    places_[static_cast<std::size_t>(place_)]->setChecked(true);
}

void CustomizeWindow::SetMenuCommand(const QString& id) {
    auto menu = CurrentMenu();
    menu[static_cast<std::size_t>(place_)] = id;
    auto changes = catalog_.Changes();
    if (menu == CurrentSituation().standard) {
        changes.menus.erase(CurrentSituation().id);
    } else {
        changes.menus[CurrentSituation().id] = menu;
    }
    Change(changes);
    ShowMenu();
}

// --- All pages ---

void CustomizeWindow::Change(const Customization& changes) {
    catalog_.SetChanges(changes);
    emit Changed();
}

void CustomizeWindow::ShowAll() {
    FillRibbon(0);
    FillKeys();
    ShowMenu();
}

void CustomizeWindow::Import() {
    const QString file = files::OpenFileName(this, tr("Import Customization"), QString(), tr("Customization (*.json)"));
    if (file.isEmpty()) {
        return;
    }
    QFile source(file);
    const auto changes = source.open(QIODevice::ReadOnly) ? CustomizationFrom(source.readAll()) : std::nullopt;
    if (!changes) {
        QMessageBox::warning(this, windowTitle(), tr("This file has no customization of SPARK3D."));
        return;
    }
    Change(*changes);
    ShowAll();
}

void CustomizeWindow::Export() {
    const QString file = files::SaveFileName(this, tr("Export Customization"), QStringLiteral("spark3d-customization.json"),
                                             tr("Customization (*.json)"));
    if (file.isEmpty()) {
        return;
    }
    QSaveFile target(file);
    const QByteArray text = ToJson(catalog_.Changes());
    if (!target.open(QIODevice::WriteOnly) || target.write(text) != text.size() || !target.commit()) {
        QMessageBox::warning(this, windowTitle(), tr("The file cannot be written."));
    }
}

} // namespace spark3d::ui::desktop
