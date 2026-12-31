#include "alias_box.hpp"

#include "spark3d/ui/desktop/cad_icons.hpp"

#include <QApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

constexpr int kWidth = 260;
constexpr int kMostRows = 8;
constexpr int kNothingStays = 2000; // Milliseconds that letters stay which belong to no command

} // namespace

AliasBox::AliasBox(const CommandCatalog& catalog, Search search, QWidget* parent)
    : QFrame(parent),
      catalog_(catalog),
      search_(std::move(search)),
      input_(new QLineEdit(this)),
      list_(new QListWidget(this)),
      timer_(new QTimer(this)),
      nothing_(new QTimer(this)) {
    setObjectName(QStringLiteral("aliasBox"));
    setFrameShape(QFrame::StyledPanel);
    setAutoFillBackground(true);
    setFixedWidth(kWidth);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(4, 4, 4, 4);
    layout->setSpacing(2);
    input_->setObjectName(QStringLiteral("aliasInput"));
    input_->setMaxLength(8);
    list_->setObjectName(QStringLiteral("aliasList"));
    list_->setFocusPolicy(Qt::NoFocus);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setFrameShape(QFrame::NoFrame);
    layout->addWidget(input_);
    layout->addWidget(list_);
    timer_->setSingleShot(true);
    connect(timer_, &QTimer::timeout, this, [this]() { Run(0); });
    connect(input_, &QLineEdit::textChanged, this, &AliasBox::Look);
    connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { Run(list_->row(item)); });
    input_->installEventFilter(this);
    connect(nothing_, &QTimer::timeout, this, &AliasBox::Leave);
    nothing_->setSingleShot(true);
    hide();
}

void AliasBox::Begin(const QString& typed, const QPoint& at) {
    at_ = at;
    before_ = QApplication::focusWidget();
    {
        const QSignalBlocker quiet(input_);
        input_->setText(typed.toUpper());
    }
    if (listed_) {
        show();
        raise();
    } else {
        // Stays out of the picture, but takes the next letters.
        setGeometry(-2 * kWidth, 0, kWidth, 1);
        show();
    }
    input_->setFocus();
    Look();
}

void AliasBox::Look() {
    timer_->stop();
    const QString typed = input_->text().trimmed().toUpper();
    if (typed.isEmpty()) {
        Leave();
        return;
    }
    found_.clear();
    list_->clear();
    const auto matches = search_(typed);
    for (const auto* command : matches) {
        found_.push_back(command->id);
        auto* item = new QListWidgetItem(MakeCadIcon(command->icon, 16),
                                         QStringLiteral("%1   %2").arg(catalog_.KeysOf(command->id), command->label), list_);
        item->setToolTip(command->group);
    }
    const bool fits = !matches.empty();
    input_->setStyleSheet(fits ? QString() : QStringLiteral("QLineEdit { color: #d32f2f; }"));
    emit Typed(typed, fits);
    const bool exact = fits && catalog_.KeysOf(matches.front()->id) == typed;
    if (exact && matches.size() == 1) {
        Run(0);
        return;
    }
    if (exact && pause_ > 0 && catalog_.KeysOf(matches[1]->id) != typed) {
        timer_->start(pause_);
    }
    list_->setVisible(fits);
    fits ? nothing_->stop() : nothing_->start(kNothingStays);
    if (fits) {
        list_->setCurrentRow(0);
        const int rows = std::min(static_cast<int>(matches.size()), kMostRows);
        list_->setFixedHeight(rows * std::max(list_->sizeHintForRow(0), 18) + 4);
    }
    if (listed_) {
        adjustSize();
        const QSize room = parentWidget()->size();
        move(std::clamp(at_.x() + 14, 0, std::max(0, room.width() - width())),
             std::clamp(at_.y() + 14, 0, std::max(0, room.height() - height())));
    }
}

void AliasBox::Run(int row) {
    if (row < 0 || row >= static_cast<int>(found_.size())) {
        return;
    }
    const QString id = found_[static_cast<std::size_t>(row)];
    Leave();
    emit Chosen(id);
}

void AliasBox::Leave() {
    timer_->stop();
    nothing_->stop();
    if (isHidden()) {
        return;
    }
    const bool hadFocus = input_->hasFocus();
    hide();
    emit Typed({}, true);
    if (hadFocus) {
        before_ ? before_->setFocus() : parentWidget()->setFocus();
    }
}

bool AliasBox::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::FocusOut && isVisible()) {
        Leave();
    } else if (event->type() == QEvent::ContextMenu) {
        Run(list_->currentRow()); // The right mouse button accepts, as in Autodesk Inventor.
        return true;
    } else if (event->type() == QEvent::KeyPress || event->type() == QEvent::ShortcutOverride) {
        const auto* key = static_cast<const QKeyEvent*>(event);
        const bool pressed = event->type() == QEvent::KeyPress;
        const int row = list_->currentRow();
        switch (key->key()) {
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Space:
            if (pressed) {
                Run(row);
            }
            event->accept();
            return true;
        case Qt::Key_Escape:
            if (pressed) {
                Leave();
            }
            event->accept();
            return true;
        case Qt::Key_Up:
        case Qt::Key_Down:
        case Qt::Key_Tab:
            if (pressed && list_->count() > 0) {
                timer_->stop();
                list_->setCurrentRow((row + (key->key() == Qt::Key_Up ? list_->count() - 1 : 1)) % list_->count());
            }
            event->accept();
            return true;
        default: break;
        }
    }
    return QFrame::eventFilter(watched, event);
}

} // namespace spark3d::ui::desktop
