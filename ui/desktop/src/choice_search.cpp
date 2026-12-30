#include "choice_search.hpp"

#include <QComboBox>
#include <QCompleter>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

constexpr int kMostRows = 8;

/// The entries that hold the typed text, drawn over the panel next to the choice.
class FoundEntries final : public QObject {
public:
    explicit FoundEntries(QComboBox& choice)
        : QObject(&choice), choice_(choice) {
        choice.setCompleter(nullptr);
        choice.lineEdit()->installEventFilter(this);
        connect(choice.lineEdit(), &QLineEdit::textEdited, this, &FoundEntries::Find);
        connect(&choice, &QComboBox::currentIndexChanged, this, &FoundEntries::Close);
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
        for (int i = 0; !typed.trimmed().isEmpty() && i < choice_.count(); ++i) {
            if (choice_.itemText(i).contains(typed.trimmed(), Qt::CaseInsensitive)) {
                auto* item = new QListWidgetItem(choice_.itemText(i), list_);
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
        list_ = new QListWidget(choice_.window());
        list_->setObjectName(choice_.objectName() + QStringLiteral("Found"));
        list_->setFocusPolicy(Qt::NoFocus); // The user goes on typing.
        list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        list_->setAutoFillBackground(true);
        list_->hide();
        connect(list_, &QListWidget::itemClicked, this, &FoundEntries::Take);
    }

    /// Below the choice, or above it when there is more room.
    void Place() {
        const QWidget& window = *list_->parentWidget();
        const QRect field(choice_.mapTo(&window, QPoint()), choice_.size());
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
        choice_.setCurrentIndex(index);
        choice_.setEditText(choice_.itemText(index)); // It can be the entry from before the typing.
        emit choice_.activated(index);
    }

    void Close() {
        if (list_) {
            list_->hide();
        }
    }

    QComboBox& choice_;
    QPointer<QListWidget> list_; // The window deletes it too.
};

} // namespace

void SearchWhileTyping(QComboBox& choice, bool inPanel) {
    choice.setEditable(true);
    choice.setInsertPolicy(QComboBox::NoInsert);
    choice.setInputMethodHints(Qt::ImhNoPredictiveText); // A word that Android's keyboard has not finished does not search.
    if (inPanel) {
        new FoundEntries(choice); // The choice owns it.
        return;
    }
    choice.completer()->setCompletionMode(QCompleter::PopupCompletion);
    choice.completer()->setFilterMode(Qt::MatchContains);
}

} // namespace spark3d::ui::desktop
