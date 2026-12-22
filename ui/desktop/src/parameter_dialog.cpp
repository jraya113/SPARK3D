#include "parameter_dialog.hpp"

#include "theme.hpp"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMainWindow>
#include <QMouseEvent>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kMargin = 10; // Between the panel and the edge of the view
constexpr int kWidth = 290;

struct PanelState {
    QPointer<ParameterDialog> open;
    QPointer<QWidget> host;
    bool atRightEdge = false;
    bool repeat = false; // The user pressed "+"
};

PanelState& State() {
    static PanelState state;
    return state;
}

} // namespace

ParameterDialog::ParameterDialog(const QString& title, QWidget* parent)
    : QDialog(State().host ? State().host.data() : parent) {
    setObjectName(QStringLiteral("commandPanel"));
    setWindowTitle(title);
    setWindowFlags(Qt::Widget); // Part of the window, not a window of its own
    setAttribute(Qt::WA_StyledBackground);
    setStyleSheet(PanelStyle(CurrentTheme()));
    setFixedWidth(kWidth);

    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(1, 1, 1, 1);
    column->setSpacing(0);

    header_ = new QWidget(this);
    header_->setObjectName(QStringLiteral("panelHeader"));
    header_->setCursor(Qt::SizeAllCursor);
    header_->installEventFilter(this);
    auto* headerRow = new QHBoxLayout(header_);
    headerRow->setContentsMargins(8, 3, 3, 3);
    auto* caption = new QLabel(title, header_);
    caption->setObjectName(QStringLiteral("panelTitle"));
    caption->setAttribute(Qt::WA_TransparentForMouseEvents);
    headerRow->addWidget(caption, 1);
    auto* close = new QToolButton(header_);
    close->setText(QStringLiteral("✕"));
    close->setCursor(Qt::ArrowCursor);
    close->setToolTip(tr("Cancel (Esc)"));
    connect(close, &QToolButton::clicked, this, &QDialog::reject);
    headerRow->addWidget(close);
    column->addWidget(header_);

    for (auto*& slot : slots_) {
        slot = new QWidget(this);
        slot->hide();
        column->addWidget(slot);
    }

    column->addStretch(1);
    auto* footer = new QHBoxLayout();
    footer->setContentsMargins(8, 8, 8, 8);
    footer->addStretch(1);
    ok_ = new QPushButton(tr("OK"), this);
    ok_->setObjectName(QStringLiteral("okButton"));
    ok_->setDefault(true);
    auto* cancel = new QPushButton(tr("Cancel"), this);
    cancel->setObjectName(QStringLiteral("cancelButton"));
    repeat_ = new QPushButton(QStringLiteral("+"), this);
    repeat_->setObjectName(QStringLiteral("repeatButton"));
    repeat_->setToolTip(tr("Apply and start the same command again"));
    for (auto* button : {cancel, repeat_}) {
        button->setAutoDefault(false);
    }
    connect(ok_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(repeat_, &QPushButton::clicked, this, &ParameterDialog::ApplyAndRepeat);
    footer->addWidget(ok_);
    footer->addWidget(cancel);
    footer->addWidget(repeat_);
    column->addLayout(footer);
}

ParameterDialog::~ParameterDialog() = default;

QFormLayout* ParameterDialog::Form() {
    const auto index = static_cast<std::size_t>(section_);
    if (forms_[index]) {
        return forms_[index];
    }
    const std::array<QString, 3> names{tr("Input Geometry"), tr("Behavior"), tr("Output")};
    auto* column = new QVBoxLayout(slots_[index]);
    column->setContentsMargins(0, 1, 0, 0);
    column->setSpacing(0);
    auto* heading = new QToolButton(slots_[index]);
    heading->setObjectName(QStringLiteral("panelSection"));
    heading->setText(names[index]);
    heading->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    heading->setArrowType(Qt::DownArrow);
    heading->setCheckable(true);
    heading->setChecked(true);
    heading->setFocusPolicy(Qt::NoFocus);
    heading->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    auto* body = new QWidget(slots_[index]);
    connect(heading, &QToolButton::toggled, this, [this, heading, body](bool open) {
        heading->setArrowType(open ? Qt::DownArrow : Qt::RightArrow);
        body->setVisible(open);
        QTimer::singleShot(0, this, &ParameterDialog::PlaceInHost);
    });
    column->addWidget(heading);
    column->addWidget(body);
    auto* form = new QFormLayout(body);
    form->setContentsMargins(10, 8, 10, 8);
    form->setVerticalSpacing(6);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    slots_[index]->show();
    forms_[index] = form;
    return form;
}

QDoubleSpinBox* ParameterDialog::AddNumber(
    const QString& name,
    const QString& label,
    const QString& suffix,
    double value,
    double min,
    double max) {
    auto* spin = new QDoubleSpinBox(this);
    spin->setObjectName(name);
    spin->setDecimals(3);
    spin->setRange(min, max);
    spin->setValue(value);
    spin->setSuffix(suffix);
    spin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    connect(spin, &QDoubleSpinBox::valueChanged, this, &ParameterDialog::ValueChanged);
    Form()->addRow(label, spin);
    return spin;
}

QDoubleSpinBox* ParameterDialog::AddLength(
    const QString& name, const QString& label, double value, double min, double max) {
    return AddNumber(name, label, QStringLiteral(" mm"), value, min, max);
}

QDoubleSpinBox* ParameterDialog::AddAngle(
    const QString& name, const QString& label, double value, double min, double max) {
    return AddNumber(name, label, QStringLiteral(" deg"), value, min, max);
}

QDoubleSpinBox* ParameterDialog::AddRatio(
    const QString& name, const QString& label, double value, double min, double max) {
    auto* spin = AddNumber(name, label, {}, value, min, max);
    spin->setSingleStep(0.02);
    return spin;
}

QSpinBox* ParameterDialog::AddCount(
    const QString& name, const QString& label, int value, int min, int max) {
    auto* spin = new QSpinBox(this);
    spin->setObjectName(name);
    spin->setRange(min, max);
    spin->setValue(value);
    connect(spin, &QSpinBox::valueChanged, this, &ParameterDialog::ValueChanged);
    Form()->addRow(label, spin);
    return spin;
}

QComboBox* ParameterDialog::AddChoice(
    const QString& name, const QString& label, const QStringList& items) {
    auto* combo = new QComboBox(this);
    combo->setObjectName(name);
    combo->addItems(items);
    // Long entries must not make the panel wider.
    combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    combo->setMinimumContentsLength(8);
    connect(combo, &QComboBox::currentIndexChanged, this, &ParameterDialog::ValueChanged);
    Form()->addRow(label, combo);
    return combo;
}

void ParameterDialog::AddPick(
    const QString& label, const QString& request, std::function<QString()> current) {
    const Section before = std::exchange(section_, Section::Input);
    auto* value = new QLabel(this);
    value->setObjectName(QStringLiteral("pick"));
    value->setWordWrap(true);
    Form()->addRow(label, value);
    section_ = before;
    picks_.push_back({value, request, std::move(current)});
    RefreshPicks();
}

void ParameterDialog::RefreshPicks() {
    for (const auto& pick : picks_) {
        const QString name = pick.current();
        pick.value->setText(name.isEmpty() ? pick.request : name);
        pick.value->setProperty("missing", name.isEmpty());
        pick.value->style()->unpolish(pick.value);
        pick.value->style()->polish(pick.value);
    }
    ok_->setEnabled(IsComplete());
    repeat_->setEnabled(IsComplete());
}

bool ParameterDialog::IsComplete() const {
    return std::all_of(picks_.begin(), picks_.end(), [](const auto& pick) { return !pick.current().isEmpty(); });
}

void ParameterDialog::accept() {
    if (IsComplete()) {
        QDialog::accept();
    }
}

void ParameterDialog::ApplyAndRepeat() {
    if (IsComplete()) {
        State().repeat = true;
        QDialog::accept();
    }
}

bool ParameterDialog::Run() {
    if (auto* other = State().open.data()) {
        other->reject(); // Commands started through RunCommand have closed it already.
    }
    State().open = this;
    State().repeat = false;
    parentWidget()->installEventFilter(this);
    show();
    PlaceInHost();
    raise();
    if (auto* first = findChild<QAbstractSpinBox*>()) {
        first->setFocus();
        first->selectAll();
    } else {
        ok_->setFocus();
    }
    QEventLoop loop;
    connect(this, &QDialog::finished, &loop, &QEventLoop::quit);
    loop.exec();
    if (State().open == this) {
        State().open = nullptr;
    }
    const bool accepted = result() == Accepted;
    hide();
    parentWidget()->setFocus();
    return accepted;
}

void ParameterDialog::PlaceInHost() {
    // Long labels wrap, so the height follows from the width.
    layout()->activate();
    const int wrapped = layout()->totalHeightForWidth(kWidth);
    resize(kWidth, wrapped > 0 ? wrapped : sizeHint().height());
    if (!moved_) {
        QRect area = parentWidget()->rect();
        if (const auto* window = qobject_cast<QMainWindow*>(parentWidget()); window && window->centralWidget()) {
            area = window->centralWidget()->geometry(); // Over the 3D view, not over the ribbon
        }
        const bool right = State().host && State().atRightEdge;
        move(std::max(0, right ? area.right() + 1 - width() - kMargin : area.left() + kMargin), area.top() + kMargin);
    }
}

bool ParameterDialog::event(QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride) {
        // Esc and Enter belong to the panel, not to a command with the same shortcut.
        const int key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Escape || key == Qt::Key_Return || key == Qt::Key_Enter) {
            event->accept();
            return true;
        }
    }
    return QDialog::event(event);
}

bool ParameterDialog::eventFilter(QObject* watched, QEvent* event) {
    if (watched == parentWidget() && event->type() == QEvent::Resize) {
        PlaceInHost();
    } else if (watched == header_ && event->type() == QEvent::MouseButtonPress) {
        dragFrom_ = static_cast<QMouseEvent*>(event)->position().toPoint();
    } else if (watched == header_ && event->type() == QEvent::MouseMove) {
        QPoint to = pos() + static_cast<QMouseEvent*>(event)->position().toPoint() - dragFrom_;
        to.setX(std::clamp(to.x(), 0, std::max(0, parentWidget()->width() - width())));
        to.setY(std::clamp(to.y(), 0, std::max(0, parentWidget()->height() - header_->height())));
        move(to);
        moved_ = true;
    }
    return QDialog::eventFilter(watched, event);
}

ParameterDialog* ParameterDialog::Current() {
    return State().open.data();
}

void ParameterDialog::RunCommand(QObject* context, const std::function<void()>& command) {
    if (auto* open = Current()) {
        open->reject();
        // The command that opened the panel must return first.
        QTimer::singleShot(0, context, [context, command]() { RunCommand(context, command); });
        return;
    }
    State().repeat = false;
    command();
    if (std::exchange(State().repeat, false)) {
        QTimer::singleShot(0, context, [context, command]() { RunCommand(context, command); });
    }
}

void ParameterDialog::SetHost(QWidget* host, bool atRightEdge) {
    if (auto* open = Current()) {
        open->reject();
    }
    State().host = host;
    State().atRightEdge = atRightEdge;
}

} // namespace spark3d::ui::desktop
