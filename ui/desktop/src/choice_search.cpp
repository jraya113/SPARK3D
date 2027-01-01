#include "choice_search.hpp"

#include "spark3d/ui/touch/finger_lists.hpp"

#include <QComboBox>
#include <QCompleter>
#include <QCoreApplication>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPointer>

#include <algorithm>
#include <functional>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kMostRows = 8;
constexpr int kRow = 40; // High enough for a finger
constexpr const char* kFoundEntries = "foundEntries";

/// The entries that hold the typed text, drawn over the panel next to the input.
class FoundEntries final : public QObject {
public:
    using Entries = std::function<QStringList()>;
    using Taken = std::function<void(int)>;

    /// The list goes beside `field`, which is the input or the choice around it, and which owns this.
    FoundEntries(QWidget& field, QLineEdit& input, Entries entries, Taken taken)
        : QObject(&field), field_(field), input_(input), entries_(std::move(entries)), taken_(std::move(taken)) {
        setObjectName(QLatin1String(kFoundEntries));
        input.setCompleter(nullptr);
        input.installEventFilter(this);
        connect(&input, &QLineEdit::textEdited, this, &FoundEntries::Search);
        if (&field != &input) {
            field.installEventFilter(this); // A choice gets the focus and the keys for its input.
        }
    }
    ~FoundEntries() override { delete list_; }

    bool eventFilter(QObject* watched, QEvent* event) override {
        // A choice has the focus for its input and passes the letters on in a way that no filter of the input sees.
        if ((watched == &input_ || watched == &field_) && event->type() == QEvent::InputMethod) {
            unfinished_ = static_cast<const QInputMethodEvent*>(event)->preeditString();
            QMetaObject::invokeMethod(this, &FoundEntries::Search, Qt::QueuedConnection); // Once the input has it
        }
        if (watched == &field_ && OpensAll(*event)) {
            ToggleAll();
            return true; // The choice would open its own list, which is a window.
        }
        if (!list_ || list_->isHidden()) {
            return QObject::eventFilter(watched, event);
        }
        if (watched == list_->parentWidget()) {
            if (event->type() == QEvent::MouseButtonPress) { // Beside the list and everything else that uses it
                Close();
            }
        } else if (event->type() == QEvent::FocusOut || event->type() == QEvent::Hide) {
            Close();
        } else if (event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride) {
            const int key = static_cast<QKeyEvent*>(event)->key();
            const bool isOurs = key == Qt::Key_Up || key == Qt::Key_Down || key == Qt::Key_Escape || (IsEnter(key) && list_->currentItem());
            if (isOurs && event->type() == QEvent::KeyPress) {
                Use(key);
            }
            if (isOurs) {
                event->accept(); // Escape and Enter would close the panel.
                return true;
            }
        }
        return QObject::eventFilter(watched, event);
    }

    void Close() {
        if (list_) {
            list_->hide();
        }
    }

    void ToggleAll() {
        if (showsAll_ && list_ && list_->isVisible()) {
            Close();
            return;
        }
        searched_ = Shown(); // The keyboard hands over its word about now, which is no new search.
        showsAll_ = true;
        Fill(entries_(), {});
        const int now = static_cast<const QComboBox&>(field_).currentIndex();
        if (now >= 0 && now < list_->count()) {
            list_->setCurrentRow(now);
            list_->scrollToItem(list_->currentItem(), QAbstractItemView::PositionAtCenter);
        }
    }

private:
    /// Whether a choice opens its list for this: a click on its arrow, F4, or Alt and Down
    [[nodiscard]] bool OpensAll(const QEvent& event) const {
        if (!qobject_cast<QComboBox*>(&field_) || !field_.isEnabled()) {
            return false;
        }
        if (event.type() == QEvent::MouseButtonPress || event.type() == QEvent::MouseButtonDblClick) {
            return static_cast<const QMouseEvent&>(event).button() == Qt::LeftButton;
        }
        if (event.type() != QEvent::KeyPress) {
            return false;
        }
        const auto& key = static_cast<const QKeyEvent&>(event);
        const bool hasAlt = key.modifiers().testFlag(Qt::AltModifier);
        return key.key() == Qt::Key_F4 ? !hasAlt : key.key() == Qt::Key_Down && hasAlt;
    }

    static bool IsEnter(int key) { return key == Qt::Key_Return || key == Qt::Key_Enter; }

    void Use(int key) {
        if (key == Qt::Key_Escape) {
            Close();
        } else if (IsEnter(key)) {
            Take(list_->currentItem());
        } else {
            list_->setCurrentRow(std::clamp(list_->currentRow() + (key == Qt::Key_Down ? 1 : -1), 0, list_->count() - 1));
            list_->scrollToItem(list_->currentItem());
        }
    }

    /// The text as the user sees it, with the word that Android's keyboard underlines and has not handed over yet
    [[nodiscard]] QString Shown() const { return input_.text().insert(input_.cursorPosition(), unfinished_); }

    void Search() {
        const QString shown = Shown();
        if (shown == searched_) {
            return; // The keyboard also takes a word back to underline it, for example after an entry was chosen.
        }
        searched_ = shown;
        const QString wanted = shown.trimmed();
        showsAll_ = false;
        Fill(wanted.isEmpty() ? QStringList() : entries_(), wanted);
    }

    /// Shows those of the entries that hold the wanted text.
    void Fill(const QStringList& all, const QString& wanted) {
        if (!list_) {
            MakeList();
        }
        list_->clear();
        for (int i = 0; i < all.size(); ++i) {
            if (all[i].contains(wanted, Qt::CaseInsensitive)) {
                auto* item = new QListWidgetItem(all[i], list_);
                item->setData(Qt::UserRole, i);
            }
        }
        if (list_->count() == 0 && !wanted.isEmpty() && &field_ == &input_) {
            auto* none = new QListWidgetItem(QCoreApplication::translate("ChoiceSearch", "Nothing found for \"%1\"").arg(wanted), list_);
            none->setFlags(Qt::NoItemFlags);
        }
        if (list_->count() == 0) {
            Close();
            return;
        }
        Place();
        list_->show();
        list_->raise();
    }

    void MakeList() {
        list_ = new QListWidget(field_.window());
        list_->setObjectName(field_.objectName() + QStringLiteral("Found"));
        list_->setFocusPolicy(Qt::NoFocus); // The user goes on typing.
        list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list_->setAutoFillBackground(true);
        list_->setStyleSheet(QStringLiteral("QListView::item { min-height: %1px; }").arg(kRow));
        list_->hide();
        list_->parentWidget()->installEventFilter(this);
        list_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        list_->setAutoScroll(false); // Near its border, it would run against the finger.
        ui::touch::ScrollByFinger(*list_);
        connect(list_, &QListWidget::itemClicked, this, &FoundEntries::Take);
    }

    /// Below the input, or above it when there is more room.
    void Place() {
        const QWidget& window = *list_->parentWidget();
        const QRect field(field_.mapTo(&window, QPoint()), field_.size());
        const int below = window.height() - field.bottom() - 1;
        const int wanted = std::min(kMostRows, list_->count()) * std::max(1, list_->sizeHintForRow(0)) + 2 * list_->frameWidth();
        const bool goesBelow = below >= wanted || below >= field.top();
        const int height = std::min(wanted, goesBelow ? below : field.top());
        const int width = std::min(window.width(), std::max(field.width(), list_->sizeHintForColumn(0) + 40));
        const int left = std::clamp(field.left(), 0, window.width() - width);
        list_->setGeometry(left, goesBelow ? field.bottom() + 1 : field.top() - height, width, height);
    }

    void Take(const QListWidgetItem* item) {
        if (!item->flags().testFlag(Qt::ItemIsEnabled)) {
            return; // It only says that nothing was found.
        }
        const int index = item->data(Qt::UserRole).toInt();
        Close();
        unfinished_.clear();
        taken_(index);
        searched_ = Shown();
    }

    QWidget& field_;
    QLineEdit& input_;
    QString unfinished_;
    QString searched_; // What the list was last made for
    Entries entries_;
    Taken taken_;
    bool showsAll_ = false;
    QPointer<QListWidget> list_; // The window deletes it too.
};

} // namespace

void SearchWhileTyping(QComboBox& choice, bool inPanel) {
    choice.setEditable(true);
    choice.setInsertPolicy(QComboBox::NoInsert);
    choice.setInputMethodHints(Qt::ImhNoPredictiveText); // A word that Android's keyboard has not finished does not search.
    if (inPanel) {
        const auto entries = [&choice]() {
            QStringList all;
            for (int i = 0; i < choice.count(); ++i) {
                all << choice.itemText(i);
            }
            return all;
        };
        const auto take = [&choice](int index) {
            choice.setCurrentIndex(index);
            choice.setEditText(choice.itemText(index)); // It can be the entry from before the typing.
            emit choice.activated(index);
        };
        auto* found = new FoundEntries(choice, *choice.lineEdit(), entries, take);
        QObject::connect(&choice, &QComboBox::currentIndexChanged, found, &FoundEntries::Close);
        return;
    }
    choice.completer()->setCompletionMode(QCompleter::PopupCompletion);
    choice.completer()->setFilterMode(Qt::MatchContains);
}

bool OpenInPanel(const QComboBox& choice) {
    auto* found = choice.findChild<QObject*>(QLatin1String(kFoundEntries), Qt::FindDirectChildrenOnly);
    if (!found) {
        return false;
    }
    static_cast<FoundEntries*>(found)->ToggleAll();
    return true;
}

void SearchWhileTyping(QLineEdit& input, const QStringList& entries, const std::function<void(int)>& taken, bool inPanel) {
    const auto take = [&input, entries, taken](int index) {
        input.setText(entries[index]);
        if (taken) {
            taken(index);
        }
    };
    input.setInputMethodHints(Qt::ImhNoPredictiveText);
    if (inPanel) {
        new FoundEntries(input, input, [entries]() { return entries; }, take); // The input owns it.
        return;
    }
    auto* completer = new QCompleter(entries, &input);
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setFilterMode(Qt::MatchContains);
    completer->setMaxVisibleItems(12);
    input.setCompleter(completer);
    // Once the list has closed
    QObject::connect(
        completer, qOverload<const QString&>(&QCompleter::activated), &input,
        [entries, take](const QString& entry) {
            if (const auto index = entries.indexOf(entry); index >= 0) {
                take(static_cast<int>(index));
            }
        },
        Qt::QueuedConnection);
}

} // namespace spark3d::ui::desktop
