#include "plugin_panel.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLineEdit>

#include <algorithm>

namespace spark3d::ui::desktop {

namespace {

using services::plugins::Field;
using services::plugins::FieldKind;
using viewport::SelectionKind;

QString Tr(const char* text) {
    return QCoreApplication::translate("PluginPanel", text);
}

PickField PickFor(const Field& field) {
    PickField pick;
    pick.many = field.many;
    pick.manyBodies = field.many;
    pick.mixed = field.many && field.picksFaces && field.picksEdges;
    pick.optional = field.optional;
    if (field.picksFaces) {
        pick.kinds.push_back(SelectionKind::Face);
    }
    if (field.picksEdges) {
        pick.kinds.push_back(SelectionKind::Edge);
    }
    if (field.picksBodies) {
        pick.kinds.push_back(SelectionKind::Body);
    }
    pick.request = Tr("Select in the 3D view: %1").arg(PlainText(field.label));
    return pick;
}

QJsonValue ItemsOf(const PickField& pick) {
    QJsonArray items;
    for (const auto& item : pick.items) {
        const char* const kind = item.kind == SelectionKind::Face ? "face" : item.kind == SelectionKind::Edge ? "edge" : "body";
        items.append(QJsonObject{{QLatin1String(kind), QString::fromStdString(item.kind == SelectionKind::Body ? item.bodyId : item.subId)}});
    }
    if (pick.many) {
        return items;
    }
    return items.isEmpty() ? QJsonValue() : QJsonValue(items.last());
}

} // namespace

QString PlainText(const std::string& text) {
    return QString::fromStdString(text).replace(QLatin1Char('<'), QChar(0x2039));
}

PluginPanel::PluginPanel(ParameterDialog& panel, const services::plugins::Command& command)
    : panel_(panel) {
    for (const auto& field : command.fields) {
        Add(field);
    }
}

void PluginPanel::Add(const Field& field) {
    const QString key = QString::fromStdString(field.name);
    const QString name = QStringLiteral("answer_") + key;
    const QString label = PlainText(field.label) + QLatin1Char(':');
    const auto number = [&](ValueBox* box) { answers_.emplace_back(key, [box]() { return QJsonValue(box->value()); }); };
    panel_.SetSection(field.kind == FieldKind::Pick ? ParameterDialog::Section::Input : ParameterDialog::Section::Behavior);
    switch (field.kind) {
    case FieldKind::Length: number(panel_.AddLength(name, label, field.value, field.min, field.max)); break;
    case FieldKind::Angle: number(panel_.AddAngle(name, label, field.value, field.min, field.max)); break;
    case FieldKind::Number: number(panel_.AddNumber(name, label, {}, field.value, field.min, field.max)); break;
    case FieldKind::Count:
        number(panel_.AddWholeNumber(name, label, static_cast<int>(field.value), static_cast<int>(field.min), static_cast<int>(field.max)));
        break;
    case FieldKind::YesNo: {
        auto* check = panel_.AddCheck(name, PlainText(field.label), field.value != 0.0);
        answers_.emplace_back(key, [check]() { return QJsonValue(check->isChecked()); });
        break;
    }
    case FieldKind::Choice: {
        QStringList shown;
        QStringList texts;
        for (const auto& choice : field.choices) {
            shown << PlainText(choice);
            texts << QString::fromStdString(choice);
        }
        auto* choice = panel_.AddChoice(name, label, shown);
        choice->setCurrentIndex(static_cast<int>(field.value));
        answers_.emplace_back(key, [choice, texts]() { return QJsonValue(texts.value(choice->currentIndex())); });
        break;
    }
    case FieldKind::Text: {
        auto* text = panel_.AddText(name, label, QString::fromStdString(field.text));
        QObject::connect(text, &QLineEdit::textChanged, &panel_, &ParameterDialog::ValueChanged);
        answers_.emplace_back(key, [text]() { return QJsonValue(text->text()); });
        break;
    }
    case FieldKind::Pick: {
        auto* pick = panel_.AddPickField(name, label, PickFor(field));
        picks_.push_back(pick);
        answers_.emplace_back(key, [pick]() { return ItemsOf(*pick); });
        break;
    }
    }
}

QString PluginPanel::Answers() const {
    QJsonObject out;
    for (const auto& [name, answer] : answers_) {
        out[name] = answer();
    }
    return QString::fromUtf8(QJsonDocument(out).toJson(QJsonDocument::Compact));
}

void PluginPanel::Use(const std::vector<viewport::SelectionInfo>& selected) {
    for (auto* pick : picks_) {
        std::vector<viewport::SelectionInfo> fits;
        std::copy_if(selected.begin(), selected.end(), std::back_inserter(fits), [pick](const auto& item) { return pick->Takes(item.kind); });
        if (!fits.empty()) {
            if (!pick->many) {
                fits.erase(fits.begin(), fits.end() - 1);
            }
            panel_.SetItems(pick, fits);
            break;
        }
    }
    const auto empty = std::find_if(picks_.begin(), picks_.end(), [](const auto* pick) { return pick->items.empty() && !pick->optional; });
    if (empty != picks_.end()) {
        panel_.Activate(*empty);
    }
}

} // namespace spark3d::ui::desktop
