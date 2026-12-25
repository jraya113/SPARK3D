#include "panel_presets.hpp"

#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "settings.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonDocument>
#include <QJsonObject>
#include <QToolButton>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kNoPreset = 0;
constexpr int kLastUsed = 1;
constexpr int kFirstOwn = 2;

QString KeyOf(const QString& command) {
    return QStringLiteral("presets/") + command;
}

/// Everything that is kept for a command: "last", and "own" with the presets by name.
QJsonObject Stored(const QString& command) {
    return QJsonDocument::fromJson(Settings().value(KeyOf(command)).toByteArray()).object();
}

void Store(const QString& command, const QJsonObject& all) {
    auto settings = Settings();
    settings.setValue(KeyOf(command), QJsonDocument(all).toJson(QJsonDocument::Compact));
}

/// A choice whose entries are the same in every document. The others list bodies, sketches or lines.
bool IsGeneral(const QComboBox* choice) {
    if (choice->objectName().isEmpty() || choice->objectName() == QLatin1String("body") ||
        choice->objectName() == QLatin1String("preset")) {
        return false;
    }
    for (int i = 0; i < choice->count(); ++i) {
        if (!choice->itemData(i).isNull()) {
            return false;
        }
    }
    return choice->count() > 0;
}

/// Where a new body goes and what it does to others depends on the model.
bool IsResult(const QComboBox* choice) {
    return choice->objectName() == QLatin1String("operation");
}

QJsonObject Read(const ParameterDialog& panel) {
    QJsonObject values;
    for (const auto* choice : panel.findChildren<QComboBox*>()) {
        if (IsGeneral(choice) && !IsResult(choice)) {
            values[choice->objectName()] = choice->currentIndex();
        }
    }
    for (const auto* check : panel.findChildren<QCheckBox*>()) {
        values[check->objectName()] = check->isChecked();
    }
    for (const auto* box : panel.findChildren<ValueBox*>()) {
        const QString formula = box->Formula();
        values[box->objectName()] = formula.isEmpty() ? QJsonValue(box->value()) : QJsonValue(formula);
    }
    return values;
}

void Write(const ParameterDialog& panel, const QJsonObject& values) {
    // The choices come first, because they decide which numbers there are.
    for (auto* choice : panel.findChildren<QComboBox*>()) {
        const auto value = values.value(choice->objectName());
        if (IsGeneral(choice) && !IsResult(choice) && value.isDouble() && value.toInt() < choice->count()) {
            choice->setCurrentIndex(value.toInt());
        }
    }
    for (auto* check : panel.findChildren<QCheckBox*>()) {
        if (const auto value = values.value(check->objectName()); value.isBool()) {
            check->setChecked(value.toBool());
        }
    }
    for (auto* box : panel.findChildren<ValueBox*>()) {
        const auto value = values.value(box->objectName());
        if (value.isString()) {
            box->SetFormula(value.toString()); // Without its parameters, the field stays as it is.
        } else if (value.isDouble()) {
            box->setValue(value.toDouble());
        }
    }
}

/// What the panel held that the user accepted with "+".
struct Kept {
    QString command;
    QJsonObject values;
    QVariant type; // Of a constraint or a joint
};

Kept& KeptValues() {
    static Kept kept;
    return kept;
}

} // namespace

void KeepWhenRepeated(ParameterDialog& panel, const QString& command) {
    if (auto [of, values, type] = std::exchange(KeptValues(), {}); of == command) {
        if (auto* choice = panel.findChild<QComboBox*>(QStringLiteral("type")); choice && type.isValid()) {
            values = {}; // The next one holds other faces, at a distance of its own.
            choice->setCurrentIndex(std::max(0, choice->findData(type)));
        }
        for (const char* place : {"x", "y", "z", "offsetU", "offsetV", "edgeDistance1", "edgeDistance2"}) {
            values.remove(QLatin1String(place)); // The next one goes elsewhere.
        }
        Write(panel, values);
    }
    QObject::connect(&panel, &QDialog::accepted, &panel, [&panel, command]() {
        if (ParameterDialog::WillRepeat()) {
            const auto* type = panel.findChild<QComboBox*>(QStringLiteral("type"));
            KeptValues() = {command, Read(panel), type ? type->currentData() : QVariant()};
        }
    });
}

PresetRow::PresetRow(ParameterDialog& panel, QString command)
    : QWidget(&panel),
      panel_(panel),
      command_(std::move(command)) {
    setObjectName(QStringLiteral("presetRow"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(10, 6, 10, 4);
    row->setSpacing(3);
    list_ = new QComboBox(this);
    list_->setObjectName(QStringLiteral("preset"));
    list_->setToolTip(tr("Settings that you have kept for this command"));
    list_->setFocusPolicy(Qt::ClickFocus);
    row->addWidget(list_, 1);
    auto* add = new QToolButton(this);
    add->setObjectName(QStringLiteral("savePreset"));
    add->setToolTip(tr("Keep these settings under a name"));
    add->setFocusPolicy(Qt::NoFocus);
    SetThemedIcon(add, QStringLiteral("save"), 18);
    row->addWidget(add);
    remove_ = new QToolButton(this);
    remove_->setObjectName(QStringLiteral("removePreset"));
    remove_->setToolTip(tr("Forget this preset"));
    remove_->setFocusPolicy(Qt::NoFocus);
    SetThemedIcon(remove_, QStringLiteral("delete"), 18);
    row->addWidget(remove_);
    List({});
    connect(list_, &QComboBox::activated, this, &PresetRow::Apply);
    connect(add, &QToolButton::clicked, this, &PresetRow::AskForName);
    connect(remove_, &QToolButton::clicked, this, &PresetRow::Remove);
    connect(&panel, &QDialog::accepted, this, [this]() {
        auto all = Stored(command_);
        all[QStringLiteral("last")] = Read(panel_);
        Store(command_, all);
    });
}

void PresetRow::List(const QString& chosen) {
    const auto all = Stored(command_);
    const auto own = all.value(QStringLiteral("own")).toObject();
    list_->clear();
    list_->addItems({tr("No Preset"), tr("Last Used")});
    list_->addItems(own.keys());
    const int at = chosen.isEmpty() ? -1 : list_->findText(chosen);
    list_->setCurrentIndex(at >= kFirstOwn ? at : kNoPreset);
    remove_->setEnabled(list_->currentIndex() >= kFirstOwn);
}

void PresetRow::Apply(int index) {
    remove_->setEnabled(index >= kFirstOwn);
    if (index == kNoPreset) {
        return;
    }
    const auto all = Stored(command_);
    Write(panel_, index == kLastUsed
                      ? all.value(QStringLiteral("last")).toObject()
                      : all.value(QStringLiteral("own")).toObject().value(list_->itemText(index)).toObject());
}

void PresetRow::AskForName() {
    bool isGiven = false;
    const QString name = QInputDialog::getText(&panel_, tr("Save Preset"), tr("Name:"), QLineEdit::Normal,
                                               list_->currentIndex() >= kFirstOwn ? list_->currentText() : QString(), &isGiven)
                             .trimmed();
    if (isGiven && !name.isEmpty()) {
        Save(name);
    }
}

void PresetRow::Save(const QString& name) {
    auto all = Stored(command_);
    auto own = all.value(QStringLiteral("own")).toObject();
    own[name] = Read(panel_);
    all[QStringLiteral("own")] = own;
    Store(command_, all);
    List(name);
}

void PresetRow::Remove() {
    if (list_->currentIndex() < kFirstOwn) {
        return;
    }
    auto all = Stored(command_);
    auto own = all.value(QStringLiteral("own")).toObject();
    own.remove(list_->currentText());
    all[QStringLiteral("own")] = own;
    Store(command_, all);
    List({});
}

} // namespace spark3d::ui::desktop
