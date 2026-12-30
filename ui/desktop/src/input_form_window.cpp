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

// The forms are edited in the window, and go into the document together when the user saves them.
void DesktopWorkspace::OnShowForms() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Forms"));
    dialog.setObjectName(QStringLiteral("formsDialog"));
    dialog.resize(820, 480);
    auto* layout = new QVBoxLayout(&dialog);
    auto* hint = new QLabel(tr("A form is a window with the values of this document that matter, for people who do not know the rest."), &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto* parts = new QSplitter(&dialog);
    auto* list = new QListWidget(parts);
    list->setObjectName(QStringLiteral("formList"));
    auto* side = new QWidget(parts);
    auto* column = new QVBoxLayout(side);
    column->setContentsMargins(0, 0, 0, 0);
    auto* table = new QTableWidget(0, 3, side);
    table->setObjectName(QStringLiteral("formItems"));
    table->setHorizontalHeaderLabels({tr("Kind"), tr("Shows"), tr("Label")});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->hide();
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    column->addWidget(table, 1);

    auto* range = new QWidget(side); // Of a slider
    auto* rangeRow = new QHBoxLayout(range);
    rangeRow->setContentsMargins(0, 0, 0, 0);
    const auto addNumber = [&](const char* name, const QString& text) {
        rangeRow->addWidget(new QLabel(text, range));
        auto* box = new QDoubleSpinBox(range);
        box->setObjectName(QString::fromLatin1(name));
        box->setDecimals(4);
        box->setRange(-1.0e6, 1.0e6);
        rangeRow->addWidget(box, 1);
        return box;
    };
    auto* low = addNumber("sliderLow", tr("From:"));
    auto* high = addNumber("sliderHigh", tr("To:"));
    auto* step = addNumber("sliderStep", tr("Step:"));
    column->addWidget(range);
    auto* settings = new QLineEdit(side); // Of a button
    settings->setObjectName(QStringLiteral("buttonSettings"));
    settings->setPlaceholderText(tr("What the button sets, such as width = 40; height = width / 2"));
    column->addWidget(settings);

    auto* fieldButtons = new QHBoxLayout;
    const auto addButton = [&](QHBoxLayout* row, const char* name, const QString& text) {
        auto* button = new QPushButton(text, &dialog);
        button->setObjectName(QString::fromLatin1(name));
        button->setAutoDefault(false);
        row->addWidget(button);
        return button;
    };
    auto* addField = addButton(fieldButtons, "addField", tr("Add Field"));
    auto* fieldMenu = new QMenu(addField);
    addField->setMenu(fieldMenu);
    auto* removeField = addButton(fieldButtons, "deleteField", tr("Delete Field"));
    auto* up = addButton(fieldButtons, "fieldUp", tr("Up"));
    auto* down = addButton(fieldButtons, "fieldDown", tr("Down"));
    fieldButtons->addStretch();
    auto* opens = new QCheckBox(tr("Open with the document"), side);
    opens->setObjectName(QStringLiteral("opensWithDocument"));
    fieldButtons->addWidget(opens);
    column->addLayout(fieldButtons);
    parts->setStretchFactor(0, 1);
    parts->setStretchFactor(1, 4);
    layout->addWidget(parts, 1);

    auto* message = new QLabel(&dialog);
    message->setObjectName(QStringLiteral("formsMessage"));
    message->setWordWrap(true);
    message->setStyleSheet(QStringLiteral("color: %1;").arg(CurrentTheme().error.name()));
    layout->addWidget(message);
    auto* buttons = new QHBoxLayout;
    auto* add = addButton(buttons, "addForm", tr("New Form"));
    auto* remove = addButton(buttons, "deleteForm", tr("Delete Form"));
    buttons->addStretch();
    auto* open = addButton(buttons, "openForm", tr("Save and Open"));
    auto* save = addButton(buttons, "saveForms", tr("Save"));
    auto* close = addButton(buttons, "closeForms", tr("Close"));
    layout->addLayout(buttons);

    const ParameterUnits units(session_); // The document stays as it is while this window is open.
    auto forms = document::ReadForms(session_);
    const auto current = [&]() -> InputForm* {
        const int row = list->currentRow();
        return row >= 0 && row < static_cast<int>(forms.size()) ? &forms[static_cast<std::size_t>(row)] : nullptr;
    };
    const auto currentItem = [&]() -> FormItem* {
        auto* form = current();
        const int row = table->currentRow();
        return form && row >= 0 && row < static_cast<int>(form->items.size()) ? &form->items[static_cast<std::size_t>(row)] : nullptr;
    };
    const auto showItem = [&]() {
        const auto* item = currentItem();
        range->setVisible(item && item->kind == Kind::Slider);
        settings->setVisible(item && item->kind == Kind::Button);
        if (item) {
            const QSignalBlocker quietLow(low);
            const QSignalBlocker quietHigh(high);
            const QSignalBlocker quietStep(step);
            const QSignalBlocker quietSettings(settings);
            const double factor = units.Factor(units.KindOf(item->target));
            low->setValue(item->low / factor);
            high->setValue(item->high / factor);
            step->setValue(item->step / factor);
            settings->setText(QString::fromStdString(document::SettingsText(units.Shown(item->set))));
        }
        for (auto* button : {removeField, up, down}) {
            button->setEnabled(item != nullptr);
        }
    };
    const auto update = [&]() {
        const bool any = current() != nullptr;
        for (QWidget* part : std::initializer_list<QWidget*>{table, addField, opens, remove, open}) {
            part->setEnabled(any);
        }
        save->setEnabled(forms != document::ReadForms(session_));
    };
    std::function<void(int)> showForm = [&](int select) {
        {
            const QSignalBlocker quiet(table);
            const QSignalBlocker quietOpens(opens);
            const auto* form = current();
            opens->setChecked(form && form->opensWithDocument);
            table->setRowCount(form ? static_cast<int>(form->items.size()) : 0);
            for (int row = 0; row < table->rowCount(); ++row) {
                const auto& item = form->items[static_cast<std::size_t>(row)];
                const auto feature = item.kind == Kind::Include ? session_.GetFeature(item.target) : std::nullopt;
                auto* target = new QTableWidgetItem(QString::fromStdString(feature ? feature->name : item.target));
                target->setFlags(target->flags() & ~Qt::ItemIsEditable);
                table->setItem(row, kTarget, target);
                table->setItem(row, kLabel, new QTableWidgetItem(QString::fromStdString(item.label)));
                table->removeCellWidget(row, kKind);
                auto* kindItem = new QTableWidgetItem(NameOf(item.kind));
                kindItem->setFlags(kindItem->flags() & ~Qt::ItemIsEditable);
                table->setItem(row, kKind, kindItem);
                if (item.kind == Kind::Value || item.kind == Kind::Slider || item.kind == Kind::Switch) {
                    auto* kind = new QComboBox(table);
                    kind->setObjectName(QStringLiteral("kind%1").arg(row));
                    for (const auto each : {Kind::Value, Kind::Slider, Kind::Switch}) {
                        kind->addItem(NameOf(each), static_cast<int>(each));
                    }
                    kind->setCurrentIndex(kind->findData(static_cast<int>(item.kind)));
                    table->setCellWidget(row, kKind, kind);
                    connect(kind, &QComboBox::activated, &dialog, [&, row, kind](int) {
                        if (auto* changed = current()) {
                            changed->items[static_cast<std::size_t>(row)].kind = static_cast<Kind>(kind->currentData().toInt());
                            table->setCurrentCell(row, kTarget);
                            showItem();
                            update();
                        }
                    });
                }
            }
            table->setCurrentCell(std::min(select, table->rowCount() - 1), kTarget);
        }
        showItem();
        update();
    };
    const auto fill = [&](int select) {
        {
            const QSignalBlocker quiet(list);
            list->clear();
            for (const auto& form : forms) {
                auto* item = new QListWidgetItem(QString::fromStdString(form.name), list);
                item->setFlags(item->flags() | Qt::ItemIsEditable);
            }
            list->setCurrentRow(std::min(select, list->count() - 1));
        }
        showForm(0);
    };
    const auto addItem = [&](FormItem item) {
        if (auto* form = current()) {
            const int at = table->currentRow() < 0 ? static_cast<int>(form->items.size()) : table->currentRow() + 1;
            form->items.insert(form->items.begin() + at, std::move(item));
            showForm(at);
        }
    };

    connect(list, &QListWidget::currentRowChanged, &dialog, [&](int) { showForm(0); });
    connect(list, &QListWidget::itemChanged, &dialog, [&](QListWidgetItem* item) {
        forms.at(static_cast<std::size_t>(list->row(item))).name = item->text().trimmed().toStdString();
        update();
    });
    connect(table, &QTableWidget::currentCellChanged, &dialog, [&](int, int, int, int) { showItem(); });
    connect(table, &QTableWidget::itemChanged, &dialog, [&](QTableWidgetItem* item) {
        if (auto* form = current(); form && item->column() == kLabel) {
            form->items.at(static_cast<std::size_t>(item->row())).label = item->text().trimmed().toStdString();
            update();
        }
    });
    for (auto [box, value] : {std::pair(low, &FormItem::low), std::pair(high, &FormItem::high), std::pair(step, &FormItem::step)}) {
        connect(box, &QDoubleSpinBox::valueChanged, &dialog, [&, member = value](double typed) {
            if (auto* item = currentItem()) {
                item->*member = typed * units.Factor(units.KindOf(item->target));
                update();
            }
        });
    }
    connect(settings, &QLineEdit::textChanged, &dialog, [&](const QString& typed) {
        auto* item = currentItem();
        const auto read = document::ParseSettings(typed.toStdString());
        message->setText(read ? QString() : tr("Write what the button sets as name = value, with a semicolon between them."));
        if (item && read) {
            item->set = units.FormulasFor(*read, item->set);
            update();
        }
    });
    connect(opens, &QCheckBox::toggled, &dialog, [&](bool on) {
        if (auto* form = current()) {
            form->opensWithDocument = on;
            update();
        }
    });
    connect(fieldMenu, &QMenu::aboutToShow, &dialog, [&]() {
        fieldMenu->clear();
        auto* parameters = fieldMenu->addMenu(tr("Parameter"));
        for (const auto& p : session_.ListGlobalParameters()) {
            parameters->addAction(QString::fromStdString(p.name), &dialog, [&, name = p.name]() {
                FormItem item;
                item.kind = Kind::Value;
                item.target = name;
                addItem(std::move(item));
            });
        }
        parameters->setEnabled(!parameters->isEmpty());
        auto* properties = fieldMenu->addMenu(tr("Property"));
        const auto addProperty = [&](const std::string& name) {
            properties->addAction(QString::fromStdString(name), &dialog, [&, name]() {
                FormItem item;
                item.kind = Kind::Property;
                item.target = name;
                addItem(std::move(item));
            });
        };
        for (const auto& field : document::kPropertyFields) {
            addProperty(field.name);
        }
        for (const auto& own : document::ParseProjectProperties(session_.Record(document::kProjectRecord)).own) {
            addProperty(own.name);
        }
        auto* features = fieldMenu->addMenu(tr("Switch a Feature"));
        for (const auto& f : session_.ListFeatures()) {
            features->addAction(QString::fromStdString(f.name.empty() ? f.id : f.name), &dialog, [&, id = f.id]() {
                FormItem item;
                item.kind = Kind::Include;
                item.target = id;
                addItem(std::move(item));
            });
        }
        features->setEnabled(!features->isEmpty());
        fieldMenu->addSeparator();
        fieldMenu->addAction(tr("Text"), &dialog, [&]() {
            FormItem item;
            item.label = tr("Text").toStdString();
            addItem(std::move(item));
        });
        fieldMenu->addAction(tr("Button"), &dialog, [&]() {
            FormItem item;
            item.kind = Kind::Button;
            item.label = tr("Button").toStdString();
            addItem(std::move(item));
        });
    });
    connect(removeField, &QPushButton::clicked, &dialog, [&]() {
        if (const int row = table->currentRow(); currentItem()) {
            auto& items = current()->items;
            items.erase(items.begin() + row);
            showForm(std::max(0, row - 1));
        }
    });
    const auto move = [&](int by) {
        const int row = table->currentRow();
        if (auto* form = current(); currentItem() && row + by >= 0 && row + by < static_cast<int>(form->items.size())) {
            std::swap(form->items[static_cast<std::size_t>(row)], form->items[static_cast<std::size_t>(row + by)]);
            showForm(row + by);
        }
    };
    connect(up, &QPushButton::clicked, &dialog, [&]() { move(-1); });
    connect(down, &QPushButton::clicked, &dialog, [&]() { move(1); });
    connect(add, &QPushButton::clicked, &dialog, [&]() {
        std::string name;
        for (int number = 1; name.empty(); ++number) {
            const std::string candidate = tr("Form%1").arg(number).toStdString();
            if (std::none_of(forms.begin(), forms.end(), [&](const auto& form) { return form.name == candidate; })) {
                name = candidate;
            }
        }
        // It starts with the parameters that matter.
        InputForm form{name, {}, false};
        for (const auto& [parameter, note] : document::ReadParameterNotes(session_)) {
            if (note.isKey) {
                FormItem item;
                item.kind = Kind::Value;
                item.target = parameter;
                form.items.push_back(std::move(item));
            }
        }
        forms.push_back(std::move(form));
        fill(static_cast<int>(forms.size()) - 1);
    });
    connect(remove, &QPushButton::clicked, &dialog, [&]() {
        if (const int row = list->currentRow(); current()) {
            forms.erase(forms.begin() + row);
            fill(std::max(0, row - 1));
        }
    });
    const auto store = [&]() {
        if (forms != document::ReadForms(session_)) {
            const auto result = document::StoreForms(session_, forms);
            message->setText(QString::fromStdString(result.error));
            if (!result.ok) {
                return false;
            }
            emit DocumentMutated();
        }
        update();
        return true;
    };
    connect(save, &QPushButton::clicked, &dialog, store);
    std::string toOpen;
    connect(open, &QPushButton::clicked, &dialog, [&]() {
        if (const auto* form = current(); form && store()) {
            toOpen = form->name;
            dialog.accept();
        }
    });
    connect(close, &QPushButton::clicked, &dialog, &QDialog::reject);
    fill(0);
    for (;;) {
        dialog.exec();
        if (forms == document::ReadForms(session_)) {
            break;
        }
        const auto answer = QMessageBox::question(this, tr("Forms"), tr("Save the changed forms?"),
                                                  QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
        if (answer == QMessageBox::Discard || (answer == QMessageBox::Save && store())) {
            break;
        }
    }
    if (!toOpen.empty()) {
        OpenForm(toOpen);
    }
}

} // namespace spark3d::ui::desktop
