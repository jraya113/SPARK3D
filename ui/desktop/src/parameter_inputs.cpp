// The inputs of a panel.
#include "parameter_dialog.hpp"

#include "ribbon_builder.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/ui/touch/finger_lists.hpp"

#include <QAbstractItemView>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <optional>

namespace spark3d::ui::desktop {

namespace {

constexpr int kTouchRow = 36; // Of a list, for a finger
constexpr int kListRows = 5;

} // namespace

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
    } else if (keys_) {
        ui::touch::UseByFinger(*list);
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

std::optional<bool> ParameterDialog::IsRowShown(QWidget* input) const {
    if (const auto* row = RowOf(input)) {
        input = row->row;
    }
    for (const auto* form : forms_) {
        if (form && form->indexOf(input) >= 0) {
            return form->isRowVisible(input);
        }
    }
    return std::nullopt;
}

void ParameterDialog::SetShown(QWidget* input, bool shown) {
    if (more_.Holds(input, shown)) {
        return;
    }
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
        if (qobject_cast<QListWidget*>(input) || qobject_cast<QPlainTextEdit*>(input)) {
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

} // namespace spark3d::ui::desktop
