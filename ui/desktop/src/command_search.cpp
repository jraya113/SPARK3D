#include "command_search.hpp"

#include "spark3d/ui/desktop/cad_icons.hpp"
#include "spark3d/ui/shell/command_matching.hpp"

#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QTreeWidget>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

constexpr int kWidth = 420;
constexpr auto kOwnCommand = "edit.find_command";

} // namespace

QString WhyNot(const CatalogCommand& command, const SearchContext& now) {
    const auto say = [](const char* text) { return CommandSearch::tr(text); };
    const auto isA = [&command](const char* kind) { return command.id.startsWith(QLatin1String(kind)); };
    if (now.atHome) {
        return isA("file.") || isA("help.") || (now.isEnabled && command.place == CommandPlace::Everywhere && !isA("edit.") && !isA("view."))
                   ? QString()
                   : say(QT_TR_NOOP("open a document first"));
    }
    const bool isChange = command.place == CommandPlace::Model || command.place == CommandPlace::Assembly || command.place == CommandPlace::Sketch;
    if (now.isReadOnly && isChange && !isA("tools.") && !isA("select.")) {
        return say(QT_TR_NOOP("only in a part or an assembly"));
    }
    if (command.place == CommandPlace::Sketch && !now.inSketch) {
        return say(QT_TR_NOOP("only in a sketch"));
    }
    if (command.place == CommandPlace::Assembly && !now.hasComponents) {
        return say(QT_TR_NOOP("only in an assembly"));
    }
    return now.isEnabled ? QString() : say(QT_TR_NOOP("not now"));
}

CommandSearch::CommandSearch(QLineEdit& field, Catalog catalog, State state, Tip tip, QWidget* window)
    : QObject(&field),
      field_(field),
      catalog_(std::move(catalog)),
      state_(std::move(state)),
      tip_(std::move(tip)),
      list_(new QTreeWidget(window)) {
    list_->setObjectName(QStringLiteral("commandSearchList"));
    list_->setColumnCount(3);
    list_->setHeaderHidden(true);
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setAutoFillBackground(true);
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    list_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    list_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    list_->hide();
    connect(&field_, &QLineEdit::textChanged, this, &CommandSearch::Look);
    connect(list_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) { Run(list_->indexOfTopLevelItem(item)); });
    field_.installEventFilter(this);
}

void CommandSearch::Begin() {
    field_.setFocus(Qt::ShortcutFocusReason);
    field_.selectAll();
}

void CommandSearch::Look() {
    list_->clear();
    found_.clear();
    const auto* catalog = catalog_();
    if (field_.text().trimmed().isEmpty() || !catalog) {
        list_->hide();
        return;
    }
    std::vector<const CatalogCommand*> all;
    std::vector<shell::SearchableCommand> searched;
    for (const auto& command : catalog->All()) {
        if (command.id != QLatin1String(kOwnCommand)) {
            all.push_back(&command);
            searched.push_back({command.label.toStdString(), command.group.toStdString(), catalog->KeysOf(command.id).toStdString(),
                                tip_(command).toStdString(), WhyNot(command, state_(command)).isEmpty()});
        }
    }
    for (const auto index : shell::FindCommands(field_.text().toStdString(), searched)) {
        const auto& command = *all[index];
        const QString reason = WhyNot(command, state_(command));
        auto* row = new QTreeWidgetItem(list_, {command.label, reason.isEmpty() ? command.group : tr("%1 (%2)").arg(command.group, reason),
                                                catalog->KeysOf(command.id)});
        row->setIcon(0, MakeCadIcon(command.icon, 16));
        row->setToolTip(0, tip_(command));
        for (int column = 0; !reason.isEmpty() && column < 3; ++column) {
            row->setForeground(column, list_->palette().brush(QPalette::Disabled, QPalette::Text));
        }
        found_.push_back(command.id);
    }
    if (found_.empty()) {
        auto* row = new QTreeWidgetItem(list_, {tr("No command fits")});
        row->setFlags(Qt::NoItemFlags);
    } else {
        list_->setCurrentItem(list_->topLevelItem(0));
    }
    Place();
}

void CommandSearch::Place() {
    const QWidget* window = list_->parentWidget();
    const int width = std::min(kWidth, window->width());
    const QPoint below = field_.mapTo(window, QPoint(field_.width(), field_.height() + 2));
    const int rows = std::max(1, static_cast<int>(found_.size()));
    const int height = rows * std::max(18, list_->sizeHintForRow(0)) + 2 * list_->frameWidth() + 2;
    list_->setGeometry(std::clamp(below.x() - width, 0, window->width() - width), below.y(), width, std::min(height, std::max(40, window->height() - below.y())));
    list_->show();
    list_->raise();
}

void CommandSearch::Step(int by) {
    if (const int count = static_cast<int>(found_.size()); count > 0) {
        const int row = list_->indexOfTopLevelItem(list_->currentItem());
        list_->setCurrentItem(list_->topLevelItem((row + by + count) % count));
    }
}

void CommandSearch::Run(int row) {
    if (row < 0 || row >= static_cast<int>(found_.size())) {
        return;
    }
    const auto* command = catalog_()->Find(found_[static_cast<std::size_t>(row)]);
    if (!command) { // Its plugin was turned off while the list was open
        Look();
        return;
    }
    if (const QString reason = WhyNot(*command, state_(*command)); !reason.isEmpty()) {
        list_->hide();
        emit Refused(tr("%1 cannot be used right now: %2.").arg(command->label, reason));
        return;
    }
    const QString id = command->id;
    field_.clear(); // Hides the list
    emit Chosen(id);
}

bool CommandSearch::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::FocusOut) {
        list_->hide();
    } else if (event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride) {
        const int key = static_cast<const QKeyEvent*>(event)->key();
        const bool isEnter = key == Qt::Key_Return || key == Qt::Key_Enter;
        if (!isEnter && key != Qt::Key_Escape && key != Qt::Key_Up && key != Qt::Key_Down) {
            return QObject::eventFilter(watched, event);
        }
        event->accept();
        if (event->type() == QEvent::ShortcutOverride) {
            return true;
        }
        if (isEnter) {
            Run(list_->indexOfTopLevelItem(list_->currentItem()));
        } else if (key == Qt::Key_Escape) {
            field_.clear();
            emit Left();
        } else {
            Step(key == Qt::Key_Up ? -1 : 1);
        }
        return true;
    }
    return QObject::eventFilter(watched, event);
}

} // namespace spark3d::ui::desktop
