#include "choice_search.hpp"

#include <QComboBox>
#include <QCompleter>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>

#include <algorithm>
#include <functional>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kMostRows = 8;

/// The entries that hold the typed text, drawn over the panel next to the input.
class FoundEntries final : public QObject {
public:
    using Entries = std::function<QStringList()>;
    using Taken = std::function<void(int)>;

    /// The list goes beside `field`, which is the input or the choice around it, and which owns this.
    FoundEntries(QWidget& field, QLineEdit& input, Entries entries, Taken taken)
        : QObject(&field), field_(field), entries_(std::move(entries)), taken_(std::move(taken)) {
        input.setCompleter(nullptr);
        input.installEventFilter(this);
        connect(&input, &QLineEdit::textEdited, this, &FoundEntries::Find);
    }
    ~FoundEntries() override { delete list_; }

    bool eventFilter(QObject* watched, QEvent* event) override {
        if (!list_ || list_->isHidden()) {
            return QObject::eventFilter(watched, event);
        }
        if (event->type() == QEvent::FocusOut || event->type() == QEvent::Hide) {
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

private:
    static bool IsEnter(int key) { return key == Qt::Key_Return || key == Qt::Key_Enter; }

    void Use(int key) {
        if (key == Qt::Key_Escape) {
            Close();
        } else if (IsEnter(key)) {
            Take(list_->currentItem());
        } else {
            list_->setCurrentRow(std::clamp(list_->currentRow() + (key == Qt::Key_Down ? 1 : -1), 0, list_->count() - 1));
        }
    }

    void Find(const QString& typed) {
        if (!list_) {
            MakeList();
        }
        list_->clear();
        const QString wanted = typed.trimmed();
        const QStringList all = wanted.isEmpty() ? QStringList() : entries_();
        for (int i = 0; i < all.size(); ++i) {
            if (all[i].contains(wanted, Qt::CaseInsensitive)) {
                auto* item = new QListWidgetItem(all[i], list_);
                item->setData(Qt::UserRole, i);
            }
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
        list_->hide();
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
        const int index = item->data(Qt::UserRole).toInt();
        Close();
        taken_(index);
    }

    QWidget& field_;
    Entries entries_;
    Taken taken_;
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
