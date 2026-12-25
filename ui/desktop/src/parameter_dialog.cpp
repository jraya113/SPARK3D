#include "parameter_dialog.hpp"

#include "ribbon_builder.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "theme.hpp"
#include "touch_keys.hpp"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QEventLoop>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QSpinBox>
#include <QTimer>
#include <QStyleOptionToolButton>
#include <QStylePainter>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kMargin = 10; // Between the panel and the edge of the view
constexpr int kWidth = 290;
constexpr int kTouchWidth = 330;
constexpr int kTouchRow = 36; // Of a list, for a finger

/// Letters and keys such as Home find an entry in a list. Without this, they would run the command
/// that has the letter as its shortcut.
bool IsPlain(const QKeyEvent& key) {
    return !(key.modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier));
}

/// The open list of a drop-down box handles these itself, and as early as this event.
bool EndsList(const QKeyEvent& key) {
    return key.key() == Qt::Key_Return || key.key() == Qt::Key_Enter || key.key() == Qt::Key_Escape;
}
constexpr int kListRows = 5;
constexpr int kLeastInputs = 80; // Height of the inputs in a very low window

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

/// The window that the panel belongs to.
const DesktopWorkspace* WorkspaceOf(const QWidget* widget) {
    for (; widget; widget = widget->parentWidget()) {
        if (const auto* workspace = qobject_cast<const DesktopWorkspace*>(widget)) {
            return workspace;
        }
    }
    return nullptr;
}

/// The unit of the document that the panel belongs to.
document::LengthUnit UnitOf(const QWidget* widget) {
    const auto* workspace = WorkspaceOf(widget);
    return workspace ? workspace->Unit() : document::LengthUnit::Millimeter;
}

/// What a field holds, such as "3 edges of Solid1".
QString Describe(const PickField& field, const QWidget* panel) {
    const auto nameOf = [panel](const std::string& body) {
        const auto* workspace = WorkspaceOf(panel);
        return workspace ? workspace->NameOfPart(body) : QString::fromStdString(body);
    };
    using viewport::SelectionKind;
    const auto count = [&](SelectionKind kind) {
        return static_cast<int>(std::count_if(field.items.begin(), field.items.end(),
                                              [kind](const auto& item) { return item.kind == kind; }));
    };
    const auto tr = [](const char* text, int n) { return ParameterDialog::tr(text, nullptr, n).arg(n); };
    if (field.mixed && field.manyBodies && field.kinds.size() > 1) {
        const int all = static_cast<int>(field.items.size());
        return all == 1 ? ParameterDialog::tr("1 item") : tr("%1 items", all);
    }
    if (const int areas = count(SelectionKind::Area); areas > 0) {
        return areas == 1 ? ParameterDialog::tr("1 profile") : tr("%1 profiles", areas);
    }
    if (count(SelectionKind::Datum) > 0) {
        return QString::fromStdString(field.items.back().label);
    }
    if (const std::string& id = field.FirstId(); field.items.size() == 1 && id.find('#') != std::string::npos) {
        return (id.ends_with(":center")   ? ParameterDialog::tr("Center on %1")
                : id.ends_with(":middle") ? ParameterDialog::tr("Middle of an edge of %1")
                                          : ParameterDialog::tr("Corner of %1"))
            .arg(nameOf(field.BodyId()));
    }
    QStringList parts;
    if (const int bodies = count(SelectionKind::Body); bodies > 0) {
        QStringList names;
        for (const auto& item : field.items) {
            names << nameOf(item.bodyId);
        }
        return bodies <= 3 ? names.join(QStringLiteral(", ")) : tr("%1 bodies", bodies);
    }
    if (const int faces = count(SelectionKind::Face); faces > 0) {
        parts << (faces == 1 ? ParameterDialog::tr("1 face") : tr("%1 faces", faces));
    }
    if (const int edges = count(SelectionKind::Edge); edges > 0) {
        parts << (edges == 1 ? ParameterDialog::tr("1 edge") : tr("%1 edges", edges));
    }
    const QString all = parts.join(ParameterDialog::tr(" and "));
    if (std::ranges::any_of(field.items, [&](const auto& item) { return item.bodyId != field.BodyId(); })) {
        return all;
    }
    return ParameterDialog::tr("%1 of %2").arg(all,
                                               nameOf(field.BodyId()));
}

/// Shortens its text to the room there is, so that a long request does not push fields out of the panel.
class PickButton final : public QToolButton {
public:
    using QToolButton::QToolButton;
    [[nodiscard]] QSize minimumSizeHint() const override { return {60, QToolButton::minimumSizeHint().height()}; }

protected:
    void paintEvent(QPaintEvent*) override {
        constexpr int kEdges = 20; // Of the style sheet
        QStylePainter painter(this);
        QStyleOptionToolButton option;
        initStyleOption(&option);
        option.text = option.fontMetrics.elidedText(option.text, Qt::ElideRight, width() - kEdges);
        painter.drawComplexControl(QStyle::CC_ToolButton, option);
    }
};

} // namespace

bool PickField::Takes(viewport::SelectionKind kind) const {
    return std::find(kinds.begin(), kinds.end(), kind) != kinds.end();
}

std::vector<std::string> PickField::Ids(viewport::SelectionKind kind) const {
    std::vector<std::string> ids;
    for (const auto& item : items) {
        if (item.kind == kind) {
            ids.push_back(kind == viewport::SelectionKind::Body ? item.bodyId : item.subId);
        }
    }
    return ids;
}

ParameterDialog::ParameterDialog(const QString& title, QWidget* parent)
    : QDialog(HostOr(parent)), unit_(UnitOf(parent)), workspace_(const_cast<DesktopWorkspace*>(WorkspaceOf(parent))) {
    setObjectName(QStringLiteral("commandPanel"));
    setWindowTitle(title);
    setWindowFlags(Qt::Widget); // Part of the window, not a window of its own
    setAttribute(Qt::WA_StyledBackground);
    const bool byTouch = State().host != nullptr;
    setStyleSheet(PanelStyle(CurrentTheme()) + (byTouch ? TouchPanelStyle() : QString()));
    width_ = byTouch ? kTouchWidth : kWidth;
    setFixedWidth(width_);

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
    close->setText(QStringLiteral("\u00d7"));
    close->setObjectName(QStringLiteral("panelClose"));
    close->setCursor(Qt::ArrowCursor);
    close->setToolTip(tr("Cancel (Esc)"));
    connect(close, &QToolButton::clicked, this, &QDialog::reject);
    headerRow->addWidget(close);
    column->addWidget(header_);

    // The inputs scroll when the panel would be taller than the view. The buttons stay in sight.
    scroll_ = new QScrollArea(this);
    scroll_->setObjectName(QStringLiteral("panelScroll"));
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setWidgetResizable(true);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll_->setFocusPolicy(Qt::NoFocus);
    scroll_->setFixedHeight(0);
    auto* inputs = new QWidget(scroll_);
    inputs->setObjectName(QStringLiteral("panelInputs"));
    auto* inputColumn = new QVBoxLayout(inputs);
    inputColumn->setContentsMargins(0, 0, 0, 0);
    inputColumn->setSpacing(0);
    for (auto*& slot : slots_) {
        slot = new QWidget(inputs);
        slot->hide();
        inputColumn->addWidget(slot);
    }
    inputColumn->addStretch(1);
    scroll_->setWidget(inputs);
    column->addWidget(scroll_);

    column->addStretch(1);
    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("panelMessage"));
    message_->setWordWrap(true);
    message_->hide();
    column->addWidget(message_);
    auto* footer = new QHBoxLayout();
    footer->setContentsMargins(8, 8, 8, 8);
    footer->addStretch(1);
    ok_ = new QPushButton(tr("OK"), this);
    ok_->setObjectName(QStringLiteral("okButton"));
    ok_->setDefault(true);
    cancel_ = new QPushButton(tr("Cancel"), this);
    cancel_->setObjectName(QStringLiteral("cancelButton"));
    repeat_ = new QPushButton(QStringLiteral("+"), this);
    repeat_->setObjectName(QStringLiteral("repeatButton"));
    repeat_->setToolTip(tr("Apply and start the same command again"));
    for (auto* button : {cancel_, repeat_}) {
        button->setAutoDefault(false);
    }
    connect(ok_, &QPushButton::clicked, this, &QDialog::accept);
    connect(cancel_, &QPushButton::clicked, this, &QDialog::reject);
    connect(repeat_, &QPushButton::clicked, this, &ParameterDialog::ApplyAndRepeat);
    footer->addWidget(ok_);
    footer->addWidget(cancel_);
    footer->addWidget(repeat_);
    column->addLayout(footer);
    if (byTouch) {
        keys_ = new TouchKeys(this); // Below the buttons, which stay where they are
        keys_->hide();
        column->addWidget(keys_);
    }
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

ValueBox* ParameterDialog::AddNumber(
    const QString& name,
    const QString& label,
    const QString& suffix,
    double value,
    double min,
    double max,
    int decimals,
    bool isLength) {
    auto* spin = new ValueBox(evaluator_, this);
    spin->setObjectName(name);
    spin->setDecimals(decimals);
    if (isLength) {
        spin->ShowAsLength(unit_);
    }
    spin->setRange(min, max);
    spin->setValue(value);
    if (!isLength) {
        spin->setSuffix(suffix);
    }
    connect(spin, &QDoubleSpinBox::valueChanged, this, &ParameterDialog::ValueChanged);
    if (auto* workspace = qobject_cast<DesktopWorkspace*>(parent()); workspace && (isLength || suffix == QStringLiteral("°"))) {
        spin->OfferMeasure();
        connect(spin, &ValueBox::MeasureWanted, workspace, [this, workspace, spin]() { workspace->MeasureInto(*this, *spin); });
    }
    Form()->addRow(label, spin);
    spin->KeepWrongText();
    connect(spin, &ValueBox::WrongTextKept, this, &ParameterDialog::TellWrongNumber);
    WatchNumber(spin);
    return spin;
}

ValueBox* ParameterDialog::AddLength(
    const QString& name, const QString& label, double value, double min, double max, int decimals) {
    return AddNumber(name, label, {}, value, min, max, decimals, true);
}

ValueBox* ParameterDialog::AddAngle(
    const QString& name, const QString& label, double value, double min, double max) {
    return AddNumber(name, label, QStringLiteral(" deg"), value, min, max);
}

ValueBox* ParameterDialog::AddRatio(
    const QString& name, const QString& label, double value, double min, double max) {
    auto* spin = AddNumber(name, label, {}, value, min, max);
    spin->setSingleStep(0.02);
    return spin;
}

QSpinBox* ParameterDialog::AddCount(
    const QString& name, const QString& label, int value, int min, int max) {
    auto* spin = new CountBox(this);
    spin->setObjectName(name);
    spin->setRange(min, max);
    spin->setValue(value);
    connect(spin, &QSpinBox::valueChanged, this, &ParameterDialog::ValueChanged);
    Form()->addRow(label, spin);
    connect(spin, &CountBox::WrongTextKept, this, &ParameterDialog::TellWrongNumber);
    WatchNumber(spin);
    return spin;
}

ValueBox* ParameterDialog::AddWholeNumber(
    const QString& name, const QString& label, int value, int min, int max) {
    return AddNumber(name, label, {}, value, min, max, 0);
}

QCheckBox* ParameterDialog::AddCheck(const QString& name, const QString& label, bool on) {
    auto* check = new QCheckBox(label, this);
    check->setObjectName(name);
    check->setChecked(on);
    connect(check, &QCheckBox::toggled, this, &ParameterDialog::ValueChanged);
    Form()->addRow(check);
    return check;
}

QListWidget* ParameterDialog::AddList(const QString& name, const QString& label, bool ordered) {
    auto* list = new QListWidget(this);
    list->setObjectName(name);
    list->setFixedHeight(kListRows * (keys_ ? kTouchRow : list->fontMetrics().height() + 6));
    if (ordered) {
        list->setDragDropMode(QAbstractItemView::InternalMove);
        list->setToolTip(tr("Drag to change the order"));
        connect(list->model(), &QAbstractItemModel::rowsMoved, this, &ParameterDialog::ValueChanged);
        connect(list->model(), &QAbstractItemModel::rowsRemoved, this, &ParameterDialog::ValueChanged);
    }
    connect(list, &QListWidget::itemChanged, this, &ParameterDialog::ValueChanged);
    Form()->addRow(new QLabel(label, this));
    Form()->addRow(list);
    return list;
}

QLineEdit* ParameterDialog::AddText(const QString& name, const QString& label, const QString& value) {
    auto* line = new QLineEdit(value, this);
    line->setObjectName(name);
    connect(line, &QLineEdit::textChanged, this, &ParameterDialog::ValueChanged);
    Form()->addRow(label, line);
    return line;
}

QPlainTextEdit* ParameterDialog::AddLines(const QString& name, const QString& label, const QString& value) {
    auto* lines = new QPlainTextEdit(value, this);
    lines->setObjectName(name);
    lines->setTabChangesFocus(true);
    lines->setFixedHeight(kListRows * (lines->fontMetrics().height() + 6));
    connect(lines, &QPlainTextEdit::textChanged, this, &ParameterDialog::ValueChanged);
    Form()->addRow(new QLabel(label, this));
    Form()->addRow(lines);
    return lines;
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

void ParameterDialog::ShowAsIcons(QComboBox* choice, const QStringList& icons) {
    constexpr int kIconSize = 22;
    auto* row = new QWidget(this);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(0, 0, 0, 0);
    line->setSpacing(3);
    auto* buttons = new QButtonGroup(row);
    for (int i = 0; i < choice->count() && i < icons.size(); ++i) {
        auto* button = new QToolButton(row);
        button->setObjectName(QStringLiteral("%1.%2").arg(choice->objectName()).arg(i));
        button->setProperty("choiceIcon", true);
        button->setCheckable(true);
        button->setToolTip(choice->itemText(i));
        button->setAccessibleName(choice->itemText(i));
        SetThemedIcon(button, icons[i], kIconSize);
        buttons->addButton(button, i);
        line->addWidget(button);
    }
    line->addStretch(1);
    QString label;
    for (auto* form : forms_) {
        if (form && form->indexOf(choice) >= 0) {
            if (auto* text = qobject_cast<QLabel*>(form->labelForField(choice))) {
                label = text->text();
                while (label.endsWith(QLatin1Char(':'))) {
                    label.chop(1);
                }
            }
            delete form->replaceWidget(choice, row);
        }
    }
    choice->hide();
    row->setVisible(true);
    const auto show = [buttons](int index) {
        if (auto* button = buttons->button(index)) {
            button->setChecked(true);
        }
    };
    show(choice->currentIndex());
    connect(choice, &QComboBox::currentIndexChanged, row, show);
    connect(buttons, &QButtonGroup::idClicked, this, [choice](int index) {
        choice->setCurrentIndex(index);
        emit choice->activated(index); // As if the user had used the list
    });
    iconRows_.push_back({choice, row, buttons, label});
}

void ParameterDialog::SetEntryShown(QComboBox* choice, int index, bool shown) {
    if (const auto* row = RowOf(choice)) {
        if (auto* button = row->buttons->button(index)) {
            button->setVisible(shown);
        }
    }
}

bool ParameterDialog::IsEntryShown(const QComboBox* choice, int index) const {
    const auto* row = RowOf(choice);
    const auto* button = row ? row->buttons->button(index) : nullptr;
    return button && !button->isHidden();
}

const ParameterDialog::IconRow* ParameterDialog::RowOf(const QWidget* choice) const {
    const auto row = std::find_if(iconRows_.begin(), iconRows_.end(), [choice](const auto& r) { return r.choice == choice; });
    return row == iconRows_.end() ? nullptr : &*row;
}

std::vector<QComboBox*> ParameterDialog::IconChoices() const {
    std::vector<QComboBox*> choices;
    for (const auto& row : iconRows_) {
        if (!row.row->isHidden()) {
            choices.push_back(row.choice);
        }
    }
    return choices;
}

QString ParameterDialog::LabelOf(const QComboBox* choice) const {
    const auto* row = RowOf(choice);
    return row ? row->label : QString();
}

void ParameterDialog::AddOnTop(QWidget* widget) {
    qobject_cast<QVBoxLayout*>(layout())->insertWidget(1, widget);
}

QPushButton* ParameterDialog::AddButton(const QString& name, const QString& text) {
    auto* button = new QPushButton(text, this);
    button->setObjectName(name);
    button->setAutoDefault(false); // Enter accepts the panel.
    Form()->addRow(button);
    return button;
}

QLabel* ParameterDialog::AddNote(const QString& name) {
    auto* note = new QLabel(this);
    note->setObjectName(name);
    note->setWordWrap(true);
    note->setTextInteractionFlags(Qt::TextSelectableByMouse);
    Form()->addRow(note);
    return note;
}

void ParameterDialog::AddWidget(QWidget* widget) {
    Form()->addRow(widget);
}

void ParameterDialog::OnlyClose() {
    ok_->setText(tr("Close"));
    findChild<QPushButton*>(QStringLiteral("cancelButton"))->hide();
    repeat_->hide();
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
    UpdateButtons();
}

void ParameterDialog::UpdateButtons() {
    ok_->setEnabled(IsComplete());
    repeat_->setEnabled(IsComplete());
}

bool ParameterDialog::IsComplete() const {
    return std::all_of(picks_.begin(), picks_.end(), [](const auto& pick) { return !pick.current().isEmpty(); }) &&
           std::all_of(fields_.begin(), fields_.end(), [](const auto& field) {
               return field->optional || !field->shown || !field->items.empty();
           });
}

QString ParameterDialog::Prompt() const {
    if (active_ && active_->shown && (active_->items.empty() || borrowed_)) {
        return active_->request;
    }
    for (const auto& field : fields_) {
        if (field->shown && !field->optional && field->items.empty()) {
            return field->request;
        }
    }
    for (const auto& pick : picks_) {
        if (pick.current().isEmpty()) {
            return pick.request;
        }
    }
    return {};
}

PickField* ParameterDialog::AddPickField(const QString& name, const QString& label, PickField field) {
    const Section before = std::exchange(section_, Section::Input);
    fields_.push_back(std::make_unique<PickField>(std::move(field)));
    auto* added = fields_.back().get();
    added->button = new PickButton(this);
    added->button->setObjectName(name);
    added->button->setProperty("pickField", true);
    added->button->setCheckable(true);
    added->button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    added->button->setFocusPolicy(Qt::NoFocus);
    connect(added->button, &QToolButton::clicked, this, [this, added]() { Activate(added); });
    Form()->addRow(label, added->button);
    section_ = before;
    ShowField(*added);
    if (!active_ && added->items.empty()) {
        Activate(added);
    }
    UpdateButtons();
    return added;
}

void ParameterDialog::SetItems(PickField* field, std::vector<viewport::SelectionInfo> items) {
    field->items = std::move(items);
    ShowField(*field);
    if (active_ == field && !field->items.empty()) {
        Activate(nullptr); // The next empty field, or else the first one, takes over.
    }
    UpdateButtons();
}

void ParameterDialog::ShowField(PickField& field) {
    const bool empty = field.items.empty();
    field.button->setText(empty ? field.request : Describe(field, this));
    field.button->setToolTip(field.request);
    field.button->setProperty("missing", empty && !field.optional);
    field.button->style()->unpolish(field.button);
    field.button->style()->polish(field.button);
}

void ParameterDialog::Borrow(PickField field, std::function<void(const std::vector<viewport::SelectionInfo>&)> taken) {
    if (!borrowed_) {
        before_ = active_;
    }
    borrowed_ = std::make_unique<PickField>(std::move(field));
    taken_ = std::move(taken);
    active_ = borrowed_.get();
    for (const auto& other : fields_) {
        other->button->setChecked(false);
    }
}

void ParameterDialog::GiveBack() {
    if (borrowed_) {
        Activate(before_);
        if (!active_) {
            emit PickingEnded();
        }
    }
}

void ParameterDialog::Activate(PickField* field) {
    borrowed_.reset();
    active_ = field;
    for (const auto& other : fields_) {
        other->button->setChecked(other.get() == field);
    }
    if (field) {
        emit FieldActivated();
    }
}

void ParameterDialog::TakeSelection(const std::vector<viewport::SelectionInfo>& items) {
    if (!active_) {
        return;
    }
    std::vector<viewport::SelectionInfo> taken;
    for (const auto& item : items) {
        // One feature changes one body.
        if (active_->Takes(item.kind) && (active_->manyBodies || item.bodyId == items.back().bodyId)) {
            taken.push_back(item);
        }
    }
    if (!active_->many && taken.size() > 1) {
        taken = {taken.back()};
    }
    if (taken == active_->items) {
        return;
    }
    active_->items = std::move(taken);
    if (borrowed_) {
        const auto tell = taken_; // It may give the field back.
        const auto now = active_->items;
        tell(now);
        return;
    }
    ShowField(*active_);
    UpdateButtons();
    if ((!active_->many || active_->goesOn) && !active_->items.empty()) {
        const auto next = std::find_if(fields_.begin(), fields_.end(), [](const auto& field) {
            return field->shown && !field->optional && field->items.empty();
        });
        if (next != fields_.end()) {
            Activate(next->get());
        }
    }
    emit ValueChanged();
}

void ParameterDialog::SetLabel(QWidget* input, const QString& label) {
    if (const auto* row = RowOf(input)) {
        input = row->row;
    }
    for (auto* form : forms_) {
        if (auto* text = form ? qobject_cast<QLabel*>(form->labelForField(input)) : nullptr) {
            text->setText(label);
        }
    }
}

void ParameterDialog::SetShown(QWidget* input, bool shown) {
    if (const auto* row = RowOf(input)) {
        input = row->row;
    }
    for (auto* form : forms_) {
        if (!form || form->indexOf(input) < 0) {
            continue;
        }
        if (form->isRowVisible(input) == shown) {
            return;
        }
        form->setRowVisible(input, shown);
        if (qobject_cast<QListWidget*>(input)) {
            int row = 0;
            form->getWidgetPosition(input, &row, nullptr);
            form->setRowVisible(row - 1, shown); // Its heading
        }
    }
    for (const auto& field : fields_) {
        if (field->button == input) {
            field->shown = shown;
            if (shown && field->items.empty()) {
                Activate(field.get());
            } else if (!shown && active_ == field.get()) {
                const auto next = std::find_if(fields_.begin(), fields_.end(), [](const auto& f) { return f->shown; });
                Activate(next == fields_.end() ? nullptr : next->get());
            }
        }
    }
    UpdateButtons();
    QTimer::singleShot(0, this, &ParameterDialog::PlaceInHost);
}

void ParameterDialog::SetOnlyButton(const QString& text, std::function<void()> action) {
    ok_->setText(text);
    disconnect(ok_, &QPushButton::clicked, this, nullptr);
    connect(ok_, &QPushButton::clicked, this, [action = std::move(action)]() { action(); });
    cancel_->hide();
    repeat_->hide();
}

void ParameterDialog::SetMessage(const QString& message) {
    if (message_->text() == message) {
        return;
    }
    // Where the fields scroll, giving the room of the message back to them would move them under the mouse.
    const bool keepsRoom = message.isEmpty() && message_->isVisible() && scroll_->verticalScrollBarPolicy() != Qt::ScrollBarAlwaysOff;
    message_->setMinimumHeight(keepsRoom ? message_->height() : 0);
    QSizePolicy policy = message_->sizePolicy();
    policy.setRetainSizeWhenHidden(keepsRoom);
    message_->setSizePolicy(policy);
    message_->setText(message);
    message_->setVisible(!message.isEmpty());
    QTimer::singleShot(0, this, &ParameterDialog::PlaceInHost);
}

void ParameterDialog::FitSoon() {
    QTimer::singleShot(0, this, &ParameterDialog::PlaceInHost);
}

QString ParameterDialog::Message() const {
    return message_->text();
}

std::pair<QAbstractSpinBox*, QString> ParameterDialog::WrongNumber() const {
    for (auto* input : scroll_->widget()->findChildren<QAbstractSpinBox*>()) {
        const auto* value = qobject_cast<const ValueBox*>(input);
        const auto* count = qobject_cast<const CountBox*>(input);
        QString problem = value ? value->Problem() : count ? count->Problem()
                                                           : QString();
        if (problem.isEmpty() || input->isHidden() || !input->isEnabled()) {
            continue;
        }
        for (const auto* form : forms_) {
            if (const auto* label = form ? qobject_cast<QLabel*>(form->labelForField(input)) : nullptr; label && !label->text().isEmpty()) {
                const QString name = label->text().trimmed();
                problem = tr("%1 %2").arg(name.endsWith(QLatin1Char(':')) ? name : name + QLatin1Char(':'), problem);
            }
        }
        return {input, problem};
    }
    return {nullptr, QString()};
}

void ParameterDialog::TellWrongNumber() {
    // A click on a button is about to be handled. The panel must not grow under the mouse.
    if (qobject_cast<QAbstractButton*>(QApplication::focusWidget())) {
        return;
    }
    if (const auto [input, wrong] = WrongNumber(); input) {
        numberMessage_ = wrong;
        SetMessage(wrong);
    }
}

void ParameterDialog::WatchNumber(QAbstractSpinBox* input) {
    connect(input->findChild<QLineEdit*>(), &QLineEdit::textChanged, this, [this]() {
        if (!numberMessage_.isEmpty() && WrongNumber().second != numberMessage_) {
            if (Message() == numberMessage_) {
                SetMessage({});
            }
            numberMessage_.clear();
        }
    });
}

bool ParameterDialog::MayAccept() {
    if (!IsComplete()) {
        return false;
    }
    if (const auto [input, wrong] = WrongNumber(); input) {
        numberMessage_ = wrong;
        SetMessage(wrong);
        input->setFocus();
        input->selectAll();
        return false;
    }
    const QString problem = check_ ? check_() : QString();
    SetMessage(problem);
    return problem.isEmpty();
}

void ParameterDialog::accept() {
    if (MayAccept()) {
        QDialog::accept();
    }
}

void ParameterDialog::ApplyAndRepeat() {
    if (MayAccept()) {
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
    if (!active_) {
        const auto next = std::find_if(fields_.begin(), fields_.end(), [](const auto& field) { return field->shown; });
        Activate(next == fields_.end() ? nullptr : next->get());
    }
    parentWidget()->installEventFilter(this);
    for (auto* input : scroll_->widget()->findChildren<QWidget*>()) {
        if (qobject_cast<QAbstractSpinBox*>(input) || qobject_cast<QComboBox*>(input)) {
            input->setFocusPolicy(Qt::StrongFocus); // The wheel alone gives no focus.
            input->installEventFilter(this);
        }
    }
    for (auto* choice : findChildren<QComboBox*>()) {
        choice->view()->installEventFilter(this);
    }
    const auto numbers = scroll_->widget()->findChildren<QAbstractSpinBox*>();
    for (auto* number : numbers) {
        number->findChild<QLineEdit*>()->installEventFilter(this);
    }
    if (keys_ && !numbers.isEmpty()) {
        keys_->show();
    }
    show();
    PlaceInHost();
    raise();
    if (auto* text = qobject_cast<QPlainTextEdit*>(focusWidget())) {
        text->setFocus(); // The command asked for it.
    } else if (auto* first = findChild<QAbstractSpinBox*>()) {
        first->setFocus();
        first->selectAll();
    } else {
        ok_->setFocus();
    }
    if (workspace_) {
        emit workspace_->PanelStateChanged();
    }
    QEventLoop loop;
    connect(this, &QDialog::finished, &loop, &QEventLoop::quit);
    loop.exec();
    if (State().open == this) {
        State().open = nullptr;
    }
    if (workspace_) {
        emit workspace_->PanelStateChanged();
    }
    const bool accepted = result() == Accepted;
    hide();
    parentWidget()->setFocus();
    return accepted;
}

void ParameterDialog::PlaceInHost() {
    QRect area = parentWidget()->rect();
    if (const auto* window = qobject_cast<QMainWindow*>(parentWidget()); window && window->centralWidget()) {
        // Over the 3D view, not over the ribbon or the other documents
        const auto* view = window->findChild<QWidget*>(QStringLiteral("viewArea"));
        area = view ? QRect(view->mapTo(window, QPoint()), view->size()) : window->centralWidget()->geometry();
    }
    for (std::size_t i = 0; i < forms_.size(); ++i) {
        const auto* form = forms_[i];
        bool used = false;
        for (int row = 0; form && !used && row < form->rowCount(); ++row) {
            used = form->isRowVisible(row);
        }
        slots_[i]->setVisible(used); // No heading over nothing
    }
    if (fitsWidth_) {
        ensurePolished();
        width_ = std::max(width_, scroll_->widget()->minimumSizeHint().width() + scroll_->verticalScrollBar()->sizeHint().width() + 2);
        setFixedWidth(width_);
    }
    // Each layout remembers the sizes in it, so tell all of them about a text that has just changed.
    for (std::size_t i = 0; i < forms_.size(); ++i) {
        if (forms_[i]) {
            forms_[i]->invalidate();
            forms_[i]->parentWidget()->updateGeometry();
            slots_[i]->layout()->invalidate();
            slots_[i]->updateGeometry();
        }
    }
    // Long labels wrap, so the height follows from the width.
    const auto heightOf = [](QLayout* column, int width) {
        column->activate();
        const int wrapped = column->totalHeightForWidth(width);
        return wrapped > 0 ? wrapped : column->totalSizeHint().height();
    };
    const int around = heightOf(layout(), width_) - scroll_->minimumHeight();
    const int inputs = heightOf(scroll_->widget()->layout(), width_ - 2);
    const int room = std::max(kLeastInputs, area.height() - 2 * kMargin - around);
    // Without the room that a bar takes, a long label may need one line more, and that would bring the bar.
    scroll_->setVerticalScrollBarPolicy(inputs > room ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
    scroll_->setFixedHeight(std::min(inputs, room));
    resize(width_, around + scroll_->minimumHeight());
    if (!moved_) {
        const bool right = State().host && State().atRightEdge;
        move(std::max(0, right ? area.right() + 1 - width() - kMargin : area.left() + kMargin), area.top() + kMargin);
    }
}

bool ParameterDialog::event(QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride) {
        // Esc and Enter belong to the panel, not to a command with the same shortcut.
        const int key = static_cast<QKeyEvent*>(event)->key();
        if (key == Qt::Key_Escape || key == Qt::Key_Return || key == Qt::Key_Enter ||
            (IsPlain(*static_cast<QKeyEvent*>(event)) && (qobject_cast<QComboBox*>(focusWidget()) || qobject_cast<QAbstractItemView*>(focusWidget())))) {
            event->accept();
            return true;
        }
    }
    return QDialog::event(event);
}

void ParameterDialog::SelectWholeNumber(QObject* watched, QEvent* event) {
    auto* line = qobject_cast<QLineEdit*>(watched);
    auto* number = qobject_cast<QAbstractSpinBox*>(line ? line->parentWidget() : watched);
    if (!number) {
        return;
    }
    if (!line) {
        if (event->type() == QEvent::FocusIn) {
            untouched_ = number;
        } else if (event->type() == QEvent::KeyPress) {
            untouched_ = nullptr;
            clickedTwice_ = nullptr;
        }
        return;
    }
    if (event->type() == QEvent::MouseButtonDblClick) {
        clickedTwice_ = number;
    } else if (event->type() == QEvent::MouseButtonPress && clickedTwice_) {
        // Qt measures the time to the third click, and a preview in between can take longer than that.
        if (clickedTwice_ == number) {
            untouched_ = number;
        }
        clickedTwice_ = nullptr;
    } else if (event->type() == QEvent::MouseButtonRelease && static_cast<QMouseEvent*>(event)->button() == Qt::LeftButton) {
        // The keys on the screen always replace the whole value. Between two digits a finger hits nothing anyway.
        if (keys_ || (untouched_ == number && !line->hasSelectedText())) {
            number->selectAll();
        }
        untouched_ = nullptr;
    }
}

bool ParameterDialog::eventFilter(QObject* watched, QEvent* event) {
    SelectWholeNumber(watched, event);
    if (watched == parentWidget() && event->type() == QEvent::Resize) {
        PlaceInHost();
    } else if (event->type() == QEvent::ShortcutOverride && qobject_cast<QAbstractItemView*>(watched) &&
               IsPlain(*static_cast<QKeyEvent*>(event)) && !EndsList(*static_cast<QKeyEvent*>(event))) {
        event->accept(); // The open list of a drop-down box is a window of its own.
        return true;
    } else if (event->type() == QEvent::Wheel && watched != header_ && watched != parentWidget()) {
        if (const auto* input = qobject_cast<QWidget*>(watched); input && !input->hasFocus()) {
            event->ignore(); // Scrolls the panel instead of changing a value on the way
            return true;
        }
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

bool ParameterDialog::GiveWay() {
    if (!unsaved_ || !unsaved_()) {
        reject();
        return true;
    }
    const auto answer = QMessageBox::question(this, tr("Keep the Changes?"),
                                              tr("The panel \"%1\" has changes that are not in the model yet. Save keeps them.").arg(windowTitle()),
                                              QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Cancel) {
        return false;
    }
    if (answer == QMessageBox::Discard) {
        reject();
        return true;
    }
    accept();
    return result() == Accepted; // A wrong value keeps it open, with the reason.
}

void ParameterDialog::RunCommand(QObject* context, const std::function<void()>& command) {
    if (QPointer<ParameterDialog> open = Current()) {
        if (open->GiveWay()) {
            // The command that opened the panel must return first.
            QTimer::singleShot(0, context, [context, command]() { RunCommand(context, command); });
        }
        return;
    }
    if (QApplication::activeModalWidget()) { // The command before this one still asks something.
        QTimer::singleShot(100, context, [context, command]() { RunCommand(context, command); });
        return;
    }
    State().repeat = false;
    command();
    if (std::exchange(State().repeat, false)) {
        QTimer::singleShot(0, context, [context, command]() { RunCommand(context, command); });
    }
}

bool ParameterDialog::WillRepeat() {
    return State().repeat;
}

QWidget* ParameterDialog::HostOr(QWidget* usual) {
    return State().host ? State().host.data() : usual;
}

void ParameterDialog::SetHost(QWidget* host, bool atRightEdge) {
    if (auto* open = Current()) {
        open->reject();
    }
    State().host = host;
    State().atRightEdge = atRightEdge;
}

} // namespace spark3d::ui::desktop
