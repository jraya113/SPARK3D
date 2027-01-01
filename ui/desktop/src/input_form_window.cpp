// Forms that the user makes: the window that shows one, and the one that makes them.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "spark3d/document/input_form.hpp"
#include "parameter_units.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/document/parameter_notes.hpp"
#include "spark3d/document/project_properties.hpp"
#include "theme.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

using document::FormItem;
using document::InputForm;
using Kind = FormItem::Kind;

constexpr int kMostSteps = 100000;

/// A window with the fields of one form. It stays open beside the model and follows the document.
class FormWindow final : public QDialog {
public:
    FormWindow(document::ICommandSession& session, std::string name, std::function<void()> changed, QWidget* parent)
        : QDialog(parent),
          session_(session),
          name_(std::move(name)),
          changed_(std::move(changed)) {
        setObjectName(QStringLiteral("inputForm"));
        setAttribute(Qt::WA_DeleteOnClose);
        setWindowTitle(QString::fromStdString(name_));
        auto* column = new QVBoxLayout(this);
        body_ = new QWidget(this);
        column->addWidget(body_);
        message_ = new QLabel(this);
        message_->setObjectName(QStringLiteral("formMessage"));
        message_->setWordWrap(true);
        message_->setStyleSheet(QStringLiteral("color: %1;").arg(CurrentTheme().error.name()));
        message_->hide();
        column->addWidget(message_);
        column->addStretch();
        Fill();
    }

    /// Shows the values that the document has now. Closes when it has no such form any more.
    void Fill() {
        const auto forms = document::ReadForms(session_);
        const auto form = std::find_if(forms.begin(), forms.end(), [&](const auto& each) { return each.name == name_; });
        if (form == forms.end()) {
            close();
            return;
        }
        const QString focused = focusWidget() ? focusWidget()->objectName() : QString();
        auto* old = body_;
        body_ = new QWidget(this);
        auto* rows = new QFormLayout(body_);
        rows->setContentsMargins(0, 0, 0, 0);
        notes_ = document::ReadParameterNotes(session_);
        parameters_ = session_.ListGlobalParameters();
        units_.emplace(session_);
        for (std::size_t i = 0; i < form->items.size(); ++i) {
            Add(*rows, form->items[i], QStringLiteral("field%1").arg(i));
        }
        layout()->replaceWidget(old, body_);
        for (auto* field : old->findChildren<QWidget*>()) {
            field->blockSignals(true); // Hiding a field must not send its text once more.
        }
        old->hide();
        old->deleteLater(); // It may be one of its fields that caused this.
        body_->show();
        if (auto* field = focused.isEmpty() ? nullptr : body_->findChild<QWidget*>(focused)) {
            field->setFocus();
        }
    }

private:
    void Apply(const std::function<document::CommandResult()>& run) {
        // The fields are made anew after a change, so none of them may still be at work.
        QMetaObject::invokeMethod(this, [this, run]() {
            const auto result = run();
            message_->setText(QString::fromStdString(result.error));
            message_->setVisible(!result.ok);
            if (result.ok) {
                changed_();
            } else {
                Fill(); // Takes back what was refused
            }
        }, Qt::QueuedConnection);
    }

    void SetParameter(const std::string& name, const std::string& formula) {
        Apply([this, name, formula]() { return session_.SetGlobalParameter(name, formula); });
    }

    void Add(QFormLayout& rows, const FormItem& item, const QString& object) {
        const QString label = QString::fromStdString(item.label.empty() ? item.target : item.label);
        const auto parameter = std::find_if(parameters_.begin(), parameters_.end(), [&](const auto& p) { return p.name == item.target; });
        const bool needsParameter = item.kind == Kind::Value || item.kind == Kind::Slider || item.kind == Kind::Switch;
        if (needsParameter && parameter == parameters_.end()) {
            rows.addRow(label + QLatin1Char(':'), new QLabel(tr("There is no parameter %1.").arg(QString::fromStdString(item.target)), body_));
            return;
        }
        QWidget* field = nullptr;
        switch (item.kind) {
        case Kind::Text: {
            auto* text = new QLabel(QString::fromStdString(item.label), body_);
            text->setTextFormat(Qt::PlainText);
            text->setWordWrap(true);
            rows.addRow(text);
            return;
        }
        case Kind::Value: field = MakeValue(*parameter); break;
        case Kind::Slider: field = MakeSlider(item, parameter->value, object); break;
        case Kind::Switch: {
            auto* check = new QCheckBox(label, body_);
            check->setObjectName(object);
            check->setChecked(parameter->value != 0.0);
            connect(check, &QCheckBox::clicked, this, [this, name = item.target](bool on) { SetParameter(name, on ? "1" : "0"); });
            rows.addRow(check);
            return;
        }
        case Kind::Property: field = MakeProperty(item.target); break;
        case Kind::Button: {
            auto* button = new QPushButton(label, body_);
            button->setObjectName(object);
            button->setAutoDefault(false);
            connect(button, &QPushButton::clicked, this, [this, set = item.set]() { Apply([this, set]() { return session_.SetGlobalParameters(set); }); });
            rows.addRow(button);
            return;
        }
        case Kind::Include: {
            const auto feature = session_.GetFeature(item.target);
            auto* check = new QCheckBox(item.label.empty() && feature ? QString::fromStdString(feature->name) : label, body_);
            check->setObjectName(object);
            check->setEnabled(feature.has_value());
            check->setChecked(feature && !feature->suppressed);
            connect(check, &QCheckBox::clicked, this, [this, id = item.target](bool on) { Apply([this, id, on]() { return session_.SetSuppressed(id, !on); }); });
            rows.addRow(check);
            return;
        }
        }
        if (field->objectName().isEmpty()) {
            field->setObjectName(object);
        }
        rows.addRow(label + QLatin1Char(':'), field);
    }

    QWidget* MakeValue(const document::GlobalParameter& parameter) {
        const auto kind = units_->KindOf(parameter.name);
        const auto note = notes_.find(parameter.name);
        if (note != notes_.end() && !note->second.choices.empty()) {
            auto* list = new QComboBox(body_);
            for (const auto& choice : note->second.choices) {
                list->addItem(units_->Shown(choice, kind), QString::fromStdString(choice));
            }
            list->setPlaceholderText(units_->Shown(parameter.expression, kind));
            list->setCurrentIndex(list->findData(QString::fromStdString(parameter.expression)));
            connect(list, &QComboBox::activated, this, [this, list, name = parameter.name](int) { SetParameter(name, list->currentData().toString().toStdString()); });
            return list;
        }
        auto* line = new QLineEdit(units_->Shown(parameter.expression, kind), body_);
        if (const QString value = units_->Number(parameter.value, kind); value != line->text() && units_->ValueText(parameter.value, kind) != line->text()) {
            line->setToolTip(QStringLiteral("= ") + units_->ValueText(parameter.value, kind));
        }
        connect(line, &QLineEdit::editingFinished, this, [this, line, name = parameter.name, kind, before = line->text()]() {
            if (line->text() != before) { // The text may be rounded, so an untouched field changes nothing.
                SetParameter(name, units_->FormulaFor(line->text(), kind));
            }
        });
        return line;
    }

    QWidget* MakeSlider(const FormItem& item, double value, const QString& object) {
        const auto kind = units_->KindOf(item.target);
        const double step = item.step > 0.0 ? item.step : 1.0;
        const int last = static_cast<int>(std::clamp(std::round((item.high - item.low) / step), 1.0, static_cast<double>(kMostSteps)));
        auto* both = new QWidget(body_);
        both->setObjectName(object + QStringLiteral("Row"));
        auto* row = new QHBoxLayout(both);
        row->setContentsMargins(0, 0, 0, 0);
        auto* slider = new QSlider(Qt::Horizontal, both);
        slider->setObjectName(object);
        slider->setRange(0, last);
        slider->setMinimumWidth(140);
        slider->setValue(static_cast<int>(std::clamp(std::round((value - item.low) / step), 0.0, static_cast<double>(last))));
        auto* number = new QLabel(units_->ValueText(value, kind), both);
        number->setMinimumWidth(48);
        row->addWidget(slider, 1);
        row->addWidget(number);
        const auto at = [low = item.low, step](int place) { return low + place * step; };
        const auto send = [this, slider, at, name = item.target]() {
            SetParameter(name, QString::number(at(slider->value()), 'g', 10).toStdString());
        };
        connect(slider, &QSlider::valueChanged, this, [this, slider, number, at, kind, send](int place) {
            number->setText(units_->ValueText(at(place), kind));
            if (!slider->isSliderDown()) {
                send();
            }
        });
        connect(slider, &QSlider::sliderReleased, this, send);
        return both;
    }

    QWidget* MakeProperty(const std::string& name) {
        auto properties = document::ParseProjectProperties(session_.Record(document::kProjectRecord));
        std::string* text = Find(properties, name);
        auto* line = new QLineEdit(text ? QString::fromStdString(*text) : QString(), body_);
        connect(line, &QLineEdit::editingFinished, this, [this, line, name, before = line->text()]() {
            if (line->text() == before) {
                return;
            }
            Apply([this, name, typed = line->text().trimmed().toStdString()]() {
                auto changed = document::ParseProjectProperties(session_.Record(document::kProjectRecord));
                if (auto* found = Find(changed, name)) {
                    *found = typed;
                } else {
                    changed.own.push_back({name, typed});
                }
                return document::StoreProjectProperties(session_, changed);
            });
        });
        return line;
    }

    static std::string* Find(document::ProjectProperties& properties, const std::string& name) {
        for (const auto& field : document::kPropertyFields) {
            if (name == field.name) {
                return &(properties.*field.text);
            }
        }
        const auto own = std::find_if(properties.own.begin(), properties.own.end(), [&](const auto& each) { return each.name == name; });
        return own == properties.own.end() ? nullptr : &own->value;
    }

    document::ICommandSession& session_;
    std::string name_;
    std::function<void()> changed_;
    QWidget* body_ = nullptr;
    QLabel* message_ = nullptr;
    document::ParameterNotes notes_;
    std::vector<document::GlobalParameter> parameters_;
    std::optional<ParameterUnits> units_; // As the document was when the fields were made
};

enum ItemColumn { kKind, kTarget, kLabel };

QString NameOf(Kind kind) {
    switch (kind) {
    case Kind::Text: return QObject::tr("Text");
    case Kind::Value: return QObject::tr("Field");
    case Kind::Slider: return QObject::tr("Slider");
    case Kind::Switch: return QObject::tr("Check box");
    case Kind::Property: return QObject::tr("Property");
    case Kind::Button: return QObject::tr("Button");
    case Kind::Include: return QObject::tr("Feature on or off");
    }
    return {};
}

} // namespace

void DesktopWorkspace::OpenForm(const std::string& name) {
    for (auto* open : findChildren<QDialog*>(QStringLiteral("inputForm"))) {
        if (open->isVisible() && open->windowTitle().toStdString() == name) {
            open->raise();
            open->activateWindow();
            return;
        }
    }
    auto* window = new FormWindow(session_, name, [this]() { emit DocumentMutated(); }, this);
    connect(this, &DesktopWorkspace::DocumentMutated, window, [this, window, owner = std::weak_ptr(shown_)]() {
        // Another document can have a form with the same name, but this one is not about it.
        if (owner.lock() == shown_) {
            window->Fill();
        } else {
            window->close();
        }
    });
    window->show();
}

void DesktopWorkspace::OpenFormsOfDocument() {
    for (const auto& form : document::ReadForms(session_)) {
        if (form.opensWithDocument) {
            OpenForm(form.name);
        }
    }
}

/// The window where input forms are made
class FormsWindow {
public:
    explicit FormsWindow(DesktopWorkspace& workspace) : workspace_(workspace) {}

    void Run();

private:
    void BuildTable();
    /// The range of a slider
    void BuildSettings();
    void BuildButtons();
    InputForm* Current();
    FormItem* CurrentItem();
    void ShowItem();
    void UpdateItem();
    void ShowForm(int select);
    void Fill(int select);
    void AddItem(FormItem item);
    void ConnectSettings();
    void FillFieldMenu();
    void ConnectOrder();
    void OnAdd();
    bool Store();

    DesktopWorkspace& workspace_;
    QDialog dialog_{&workspace_};
    QVBoxLayout* layout_ = nullptr;
    QSplitter* parts_ = nullptr;
    QListWidget* list_ = nullptr;
    QWidget* side_ = nullptr;
    QVBoxLayout* column_ = nullptr;
    QTableWidget* table_ = nullptr;
    QWidget* range_ = nullptr;
    QDoubleSpinBox* low_ = nullptr;
    QDoubleSpinBox* high_ = nullptr;
    QDoubleSpinBox* step_ = nullptr;
    QLineEdit* settings_ = nullptr;
    QPushButton* addField_ = nullptr;
    QMenu* fieldMenu_ = nullptr;
    QPushButton* removeField_ = nullptr;
    QPushButton* up_ = nullptr;
    QPushButton* down_ = nullptr;
    QCheckBox* opens_ = nullptr;
    QLabel* message_ = nullptr;
    QPushButton* addFormButton_ = nullptr;
    QPushButton* removeFormButton_ = nullptr;
    QPushButton* openButton_ = nullptr;
    QPushButton* saveButton_ = nullptr;
    QPushButton* closeButton_ = nullptr;
    ParameterUnits units_{workspace_.session_}; // The document stays as it is while this window is open.
    std::vector<document::InputForm> forms_;
};

void FormsWindow::Run() {
    dialog_.setWindowTitle(DesktopWorkspace::tr("Forms"));
    dialog_.setObjectName(QStringLiteral("formsDialog"));
    dialog_.resize(820, 480);
    layout_ = new QVBoxLayout(&dialog_);
    auto* hint =
        new QLabel(DesktopWorkspace::tr(
                       "A form is a window with the values of this document that matter, for people who do not know the rest."),
                   &dialog_);
    hint->setWordWrap(true);
    layout_->addWidget(hint);

    BuildTable();

    BuildSettings();

    BuildButtons();

    forms_ = document::ReadForms(workspace_.session_);

    ConnectSettings();
    QObject::connect(fieldMenu_, &QMenu::aboutToShow, &dialog_, [this] { FillFieldMenu(); });
    ConnectOrder();
    QObject::connect(addFormButton_, &QPushButton::clicked, &dialog_, [this] { OnAdd(); });
    QObject::connect(removeFormButton_, &QPushButton::clicked, &dialog_, [&]() {
        if (const int row = list_->currentRow(); Current()) {
            forms_.erase(forms_.begin() + row);
            Fill(std::max(0, row - 1));
        }
    });
    QObject::connect(saveButton_, &QPushButton::clicked, &dialog_, [this]() { return Store(); });
    std::string toOpen;
    QObject::connect(openButton_, &QPushButton::clicked, &dialog_, [&]() {
        if (const auto* form = Current(); form && Store()) {
            toOpen = form->name;
            dialog_.accept();
        }
    });
    QObject::connect(closeButton_, &QPushButton::clicked, &dialog_, &QDialog::reject);
    Fill(0);
    for (;;) {
        dialog_.exec();
        if (forms_ == document::ReadForms(workspace_.session_)) {
            break;
        }
        const auto answer = QMessageBox::question(&workspace_, DesktopWorkspace::tr("Forms"), DesktopWorkspace::tr("Save the changed forms?"),
                                                  QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
        if (answer == QMessageBox::Discard || (answer == QMessageBox::Save && Store())) {
            break;
        }
    }
    if (!toOpen.empty()) {
        workspace_.OpenForm(toOpen);
    }
}

void FormsWindow::BuildTable() {
    parts_ = new QSplitter(&dialog_);
    list_ = new QListWidget(parts_);
    list_->setObjectName(QStringLiteral("formList"));
    side_ = new QWidget(parts_);
    column_ = new QVBoxLayout(side_);
    column_->setContentsMargins(0, 0, 0, 0);
    table_ = new QTableWidget(0, 3, side_);
    table_->setObjectName(QStringLiteral("formItems"));
    table_->setHorizontalHeaderLabels({DesktopWorkspace::tr("Kind"), DesktopWorkspace::tr("Shows"), DesktopWorkspace::tr("Label")});
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    column_->addWidget(table_, 1);
}

void FormsWindow::BuildSettings() {
    range_ = new QWidget(side_); // Of a slider
    auto* rangeRow = new QHBoxLayout(range_);
    rangeRow->setContentsMargins(0, 0, 0, 0);
    const auto addNumber = [&](const char* name, const QString& text) {
        rangeRow->addWidget(new QLabel(text, range_));
        auto* box = new QDoubleSpinBox(range_);
        box->setObjectName(QString::fromLatin1(name));
        box->setDecimals(4);
        box->setRange(-1.0e6, 1.0e6);
        rangeRow->addWidget(box, 1);
        return box;
    };
    low_ = addNumber("sliderLow", DesktopWorkspace::tr("From:"));
    high_ = addNumber("sliderHigh", DesktopWorkspace::tr("To:"));
    step_ = addNumber("sliderStep", DesktopWorkspace::tr("Step:"));
    column_->addWidget(range_);
    settings_ = new QLineEdit(side_); // Of a button
    settings_->setObjectName(QStringLiteral("buttonSettings"));
    settings_->setPlaceholderText(DesktopWorkspace::tr("What the button sets, such as width = 40; height = width / 2"));
    column_->addWidget(settings_);
}

void FormsWindow::BuildButtons() {
    auto* fieldButtons = new QHBoxLayout;
    const auto addButton = [&](QHBoxLayout* row, const char* name, const QString& text) {
        auto* button = new QPushButton(text, &dialog_);
        button->setObjectName(QString::fromLatin1(name));
        button->setAutoDefault(false);
        row->addWidget(button);
        return button;
    };
    addField_ = addButton(fieldButtons, "addField", DesktopWorkspace::tr("Add Field"));
    fieldMenu_ = new QMenu(addField_);
    addField_->setMenu(fieldMenu_);
    removeField_ = addButton(fieldButtons, "deleteField", DesktopWorkspace::tr("Delete Field"));
    up_ = addButton(fieldButtons, "fieldUp", DesktopWorkspace::tr("Up"));
    down_ = addButton(fieldButtons, "fieldDown", DesktopWorkspace::tr("Down"));
    fieldButtons->addStretch();
    opens_ = new QCheckBox(DesktopWorkspace::tr("Open with the document"), side_);
    opens_->setObjectName(QStringLiteral("opensWithDocument"));
    fieldButtons->addWidget(opens_);
    column_->addLayout(fieldButtons);
    parts_->setStretchFactor(0, 1);
    parts_->setStretchFactor(1, 4);
    layout_->addWidget(parts_, 1);

    message_ = new QLabel(&dialog_);
    message_->setObjectName(QStringLiteral("formsMessage"));
    message_->setWordWrap(true);
    message_->setStyleSheet(QStringLiteral("color: %1;").arg(CurrentTheme().error.name()));
    layout_->addWidget(message_);
    auto* buttons = new QHBoxLayout;
    addFormButton_ = addButton(buttons, "addForm", DesktopWorkspace::tr("New Form"));
    removeFormButton_ = addButton(buttons, "deleteForm", DesktopWorkspace::tr("Delete Form"));
    buttons->addStretch();
    openButton_ = addButton(buttons, "openForm", DesktopWorkspace::tr("Save and Open"));
    saveButton_ = addButton(buttons, "saveForms", DesktopWorkspace::tr("Save"));
    closeButton_ = addButton(buttons, "closeForms", DesktopWorkspace::tr("Close"));
    layout_->addLayout(buttons);
}

InputForm* FormsWindow::Current() {
    const int row = list_->currentRow();
    return row >= 0 && row < static_cast<int>(forms_.size()) ? &forms_[static_cast<std::size_t>(row)] : nullptr;
}

FormItem* FormsWindow::CurrentItem() {
    auto* form = Current();
    const int row = table_->currentRow();
    return form && row >= 0 && row < static_cast<int>(form->items.size()) ? &form->items[static_cast<std::size_t>(row)] : nullptr;
}

void FormsWindow::ShowItem() {
    const auto* item = CurrentItem();
    range_->setVisible(item && item->kind == Kind::Slider);
    settings_->setVisible(item && item->kind == Kind::Button);
    if (item) {
        const QSignalBlocker quietLow(low_);
        const QSignalBlocker quietHigh(high_);
        const QSignalBlocker quietStep(step_);
        const QSignalBlocker quietSettings(settings_);
        const double factor = units_.Factor(units_.KindOf(item->target));
        low_->setValue(item->low / factor);
        high_->setValue(item->high / factor);
        step_->setValue(item->step / factor);
        settings_->setText(QString::fromStdString(document::SettingsText(units_.Shown(item->set))));
    }
    for (auto* button : {removeField_, up_, down_}) {
        button->setEnabled(item != nullptr);
    }
}

void FormsWindow::UpdateItem() {
    const bool any = Current() != nullptr;
    for (QWidget* part : std::initializer_list<QWidget*>{table_, addField_, opens_, removeFormButton_, openButton_}) {
        part->setEnabled(any);
    }
    saveButton_->setEnabled(forms_ != document::ReadForms(workspace_.session_));
}

void FormsWindow::ShowForm(int select) {
    {
        const QSignalBlocker quiet(table_);
        const QSignalBlocker quietOpens(opens_);
        const auto* form = Current();
        opens_->setChecked(form && form->opensWithDocument);
        table_->setRowCount(form ? static_cast<int>(form->items.size()) : 0);
        for (int row = 0; row < table_->rowCount(); ++row) {
            const auto& item = form->items[static_cast<std::size_t>(row)];
            const auto feature = item.kind == Kind::Include ? workspace_.session_.GetFeature(item.target) : std::nullopt;
            auto* target = new QTableWidgetItem(QString::fromStdString(feature ? feature->name : item.target));
            target->setFlags(target->flags() & ~Qt::ItemIsEditable);
            table_->setItem(row, kTarget, target);
            table_->setItem(row, kLabel, new QTableWidgetItem(QString::fromStdString(item.label)));
            table_->removeCellWidget(row, kKind);
            auto* kindItem = new QTableWidgetItem(NameOf(item.kind));
            kindItem->setFlags(kindItem->flags() & ~Qt::ItemIsEditable);
            table_->setItem(row, kKind, kindItem);
            if (item.kind == Kind::Value || item.kind == Kind::Slider || item.kind == Kind::Switch) {
                auto* kind = new QComboBox(table_);
                kind->setObjectName(QStringLiteral("kind%1").arg(row));
                for (const auto each : {Kind::Value, Kind::Slider, Kind::Switch}) {
                    kind->addItem(NameOf(each), static_cast<int>(each));
                }
                kind->setCurrentIndex(kind->findData(static_cast<int>(item.kind)));
                table_->setCellWidget(row, kKind, kind);
                QObject::connect(kind, &QComboBox::activated, &dialog_, [&, row, kind](int) {
                    if (auto* changed = Current()) {
                        changed->items[static_cast<std::size_t>(row)].kind = static_cast<Kind>(kind->currentData().toInt());
                        table_->setCurrentCell(row, kTarget);
                        ShowItem();
                        UpdateItem();
                    }
                });
            }
        }
        table_->setCurrentCell(std::min(select, table_->rowCount() - 1), kTarget);
    }
    ShowItem();
    UpdateItem();
}

void FormsWindow::Fill(int select) {
    {
        const QSignalBlocker quiet(list_);
        list_->clear();
        for (const auto& form : forms_) {
            auto* item = new QListWidgetItem(QString::fromStdString(form.name), list_);
            item->setFlags(item->flags() | Qt::ItemIsEditable);
        }
        list_->setCurrentRow(std::min(select, list_->count() - 1));
    }
    ShowForm(0);
}

void FormsWindow::AddItem(FormItem item) {
    if (auto* form = Current()) {
        const int at = table_->currentRow() < 0 ? static_cast<int>(form->items.size()) : table_->currentRow() + 1;
        form->items.insert(form->items.begin() + at, std::move(item));
        ShowForm(at);
    }
}

void FormsWindow::ConnectSettings() {
    QObject::connect(list_, &QListWidget::currentRowChanged, &dialog_, [&](int) { ShowForm(0); });
    QObject::connect(list_, &QListWidget::itemChanged, &dialog_, [&](QListWidgetItem* item) {
        forms_.at(static_cast<std::size_t>(list_->row(item))).name = item->text().trimmed().toStdString();
        UpdateItem();
    });
    QObject::connect(table_, &QTableWidget::currentCellChanged, &dialog_, [&](int, int, int, int) { ShowItem(); });
    QObject::connect(table_, &QTableWidget::itemChanged, &dialog_, [&](QTableWidgetItem* item) {
        if (auto* form = Current(); form && item->column() == kLabel) {
            form->items.at(static_cast<std::size_t>(item->row())).label = item->text().trimmed().toStdString();
            UpdateItem();
        }
    });
    for (auto [box, value] : {std::pair(low_, &FormItem::low), std::pair(high_, &FormItem::high), std::pair(step_, &FormItem::step)}) {
        QObject::connect(box, &QDoubleSpinBox::valueChanged, &dialog_, [&, member = value](double typed) {
            if (auto* item = CurrentItem()) {
                item->*member = typed * units_.Factor(units_.KindOf(item->target));
                UpdateItem();
            }
        });
    }
    QObject::connect(settings_, &QLineEdit::textChanged, &dialog_, [&](const QString& typed) {
        auto* item = CurrentItem();
        const auto read = document::ParseSettings(typed.toStdString());
        message_->setText(read ? QString() : DesktopWorkspace::tr("Write what the button sets as name = value, with a semicolon between them."));
        if (item && read) {
            item->set = units_.FormulasFor(*read, item->set);
            UpdateItem();
        }
    });
    QObject::connect(opens_, &QCheckBox::toggled, &dialog_, [&](bool on) {
        if (auto* form = Current()) {
            form->opensWithDocument = on;
            UpdateItem();
        }
    });
}

void FormsWindow::FillFieldMenu() {
    fieldMenu_->clear();
    auto* parameters = fieldMenu_->addMenu(DesktopWorkspace::tr("Parameter"));
    for (const auto& p : workspace_.session_.ListGlobalParameters()) {
        parameters->addAction(QString::fromStdString(p.name), &dialog_, [&, name = p.name]() {
            FormItem item;
            item.kind = Kind::Value;
            item.target = name;
            AddItem(std::move(item));
        });
    }
    parameters->setEnabled(!parameters->isEmpty());
    auto* properties = fieldMenu_->addMenu(DesktopWorkspace::tr("Property"));
    const auto addProperty = [&](const std::string& name) {
        properties->addAction(QString::fromStdString(name), &dialog_, [&, name]() {
            FormItem item;
            item.kind = Kind::Property;
            item.target = name;
            AddItem(std::move(item));
        });
    };
    for (const auto& field : document::kPropertyFields) {
        addProperty(field.name);
    }
    for (const auto& own : document::ParseProjectProperties(workspace_.session_.Record(document::kProjectRecord)).own) {
        addProperty(own.name);
    }
    auto* features = fieldMenu_->addMenu(DesktopWorkspace::tr("Switch a Feature"));
    for (const auto& f : workspace_.session_.ListFeatures()) {
        features->addAction(QString::fromStdString(f.name.empty() ? f.id : f.name), &dialog_, [&, id = f.id]() {
            FormItem item;
            item.kind = Kind::Include;
            item.target = id;
            AddItem(std::move(item));
        });
    }
    features->setEnabled(!features->isEmpty());
    fieldMenu_->addSeparator();
    fieldMenu_->addAction(DesktopWorkspace::tr("Text"), &dialog_, [&]() {
        FormItem item;
        item.label = DesktopWorkspace::tr("Text").toStdString();
        AddItem(std::move(item));
    });
    fieldMenu_->addAction(DesktopWorkspace::tr("Button"), &dialog_, [&]() {
        FormItem item;
        item.kind = Kind::Button;
        item.label = DesktopWorkspace::tr("Button").toStdString();
        AddItem(std::move(item));
    });
}

void FormsWindow::ConnectOrder() {
    QObject::connect(removeField_, &QPushButton::clicked, &dialog_, [&]() {
        if (const int row = table_->currentRow(); CurrentItem()) {
            auto& items = Current()->items;
            items.erase(items.begin() + row);
            ShowForm(std::max(0, row - 1));
        }
    });
    const auto move = [this](int by) {
        const int row = table_->currentRow();
        if (auto* form = Current(); CurrentItem() && row + by >= 0 && row + by < static_cast<int>(form->items.size())) {
            std::swap(form->items[static_cast<std::size_t>(row)], form->items[static_cast<std::size_t>(row + by)]);
            ShowForm(row + by);
        }
    };
    QObject::connect(up_, &QPushButton::clicked, &dialog_, [move]() { move(-1); });
    QObject::connect(down_, &QPushButton::clicked, &dialog_, [move]() { move(1); });
}

void FormsWindow::OnAdd() {
    std::string name;
    for (int number = 1; name.empty(); ++number) {
        const std::string candidate = DesktopWorkspace::tr("Form%1").arg(number).toStdString();
        if (std::none_of(forms_.begin(), forms_.end(), [&](const auto& form) { return form.name == candidate; })) {
            name = candidate;
        }
    }
    // It starts with the parameters that matter.
    InputForm form{name, {}, false};
    for (const auto& [parameter, note] : document::ReadParameterNotes(workspace_.session_)) {
        if (note.isKey) {
            FormItem item;
            item.kind = Kind::Value;
            item.target = parameter;
            form.items.push_back(std::move(item));
        }
    }
    forms_.push_back(std::move(form));
    Fill(static_cast<int>(forms_.size()) - 1);
}

bool FormsWindow::Store() {
    if (forms_ != document::ReadForms(workspace_.session_)) {
        const auto result = document::StoreForms(workspace_.session_, forms_);
        message_->setText(QString::fromStdString(result.error));
        if (!result.ok) {
            return false;
        }
        emit workspace_.DocumentMutated();
    }
    UpdateItem();
    return true;
}

// The forms are edited in the window, and go into the document together when the user saves them.
void DesktopWorkspace::OnShowForms() {
    FormsWindow(*this).Run();
}

} // namespace spark3d::ui::desktop
