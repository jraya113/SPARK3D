#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "code_editor.hpp"
#include "spark3d/document/design_rules.hpp"
#include "theme.hpp"

#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSplitter>
#include <QVBoxLayout>

#include <algorithm>
#include <string>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

const QStringList kKeywords{QStringLiteral("if"),     QStringLiteral("else"),  QStringLiteral("for"),   QStringLiteral("while"),
                            QStringLiteral("repeat"), QStringLiteral("until"), QStringLiteral("var"),   QStringLiteral("switch"),
                            QStringLiteral("case"),   QStringLiteral("default"), QStringLiteral("and"), QStringLiteral("or"),
                            QStringLiteral("not"),    QStringLiteral("true"),  QStringLiteral("false"), QStringLiteral("break")};
const QStringList kFunctions{QStringLiteral("include"), QStringLiteral("suppress"), QStringLiteral("refuse"), QStringLiteral("note"),
                             QStringLiteral("min"),     QStringLiteral("max"),      QStringLiteral("round"),  QStringLiteral("floor"),
                             QStringLiteral("ceil"),    QStringLiteral("abs"),      QStringLiteral("sqrt"),   QStringLiteral("clamp")};

} // namespace

// The rules are edited in the window, and go into the document together when the user applies them.
void DesktopWorkspace::OnShowRules() {
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Rules"));
    dialog.setObjectName(QStringLiteral("rulesDialog"));
    dialog.resize(860, 520);
    auto* layout = new QVBoxLayout(&dialog);
    auto* hint = new QLabel(tr("Rules run after every change. They can set parameters, switch features on and off, and refuse values."), &dialog);
    hint->setWordWrap(true);
    layout->addWidget(hint);

    auto* parts = new QSplitter(&dialog);
    auto* list = new QListWidget(parts);
    list->setObjectName(QStringLiteral("ruleList"));
    auto* editor = new CodeEditor(kKeywords, kFunctions, parts);
    editor->setObjectName(QStringLiteral("ruleText"));
    editor->setPlaceholderText(tr("if (width > 100) { holes := 4; } else { holes := 2; }"));
    parts->setStretchFactor(0, 1);
    parts->setStretchFactor(1, 4);
    layout->addWidget(parts, 1);

    auto* message = new QLabel(&dialog);
    message->setObjectName(QStringLiteral("ruleMessage"));
    message->setWordWrap(true);
    layout->addWidget(message);

    auto* buttons = new QHBoxLayout;
    const auto addButton = [&](const char* name, const QString& text) {
        auto* button = new QPushButton(text, &dialog);
        button->setObjectName(QString::fromLatin1(name));
        button->setAutoDefault(false);
        buttons->addWidget(button);
        return button;
    };
    auto* add = addButton("addRule", tr("Add"));
    auto* remove = addButton("deleteRule", tr("Delete"));
    auto* insert = addButton("insertInRule", tr("Insert"));
    auto* insertMenu = new QMenu(insert);
    insert->setMenu(insertMenu);
    buttons->addStretch();
    auto* apply = addButton("applyRules", tr("Apply"));
    auto* close = addButton("closeRules", tr("Close"));
    layout->addLayout(buttons);

    auto rules = session_.Rules();
    QStringList names;
    for (const auto& p : session_.ListGlobalParameters()) {
        names << QString::fromStdString(p.name);
    }
    editor->SetNames(names);

    const auto current = [&]() -> document::DesignRule* {
        const int row = list->currentRow();
        return row >= 0 && row < static_cast<int>(rules.size()) ? &rules[static_cast<std::size_t>(row)] : nullptr;
    };
    const auto update = [&]() {
        const bool any = current() != nullptr;
        for (QWidget* part : {static_cast<QWidget*>(editor), static_cast<QWidget*>(remove), static_cast<QWidget*>(insert)}) {
            part->setEnabled(any);
        }
        apply->setEnabled(rules != session_.Rules());
    };
    const auto showCurrent = [&]() {
        const QSignalBlocker quiet(editor);
        editor->setPlainText(current() ? QString::fromStdString(current()->text) : QString());
        update();
    };
    const auto fill = [&](int select) {
        {
            const QSignalBlocker quiet(list);
            list->clear();
            for (const auto& rule : rules) {
                auto* item = new QListWidgetItem(QString::fromStdString(rule.name), list);
                item->setFlags(item->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsEditable);
                item->setCheckState(rule.enabled ? Qt::Checked : Qt::Unchecked);
            }
            list->setCurrentRow(std::min(select, list->count() - 1));
        }
        showCurrent();
    };
    const auto say = [&](const QString& text, bool isProblem) {
        message->setStyleSheet(isProblem ? QStringLiteral("color: %1;").arg(CurrentTheme().error.name()) : QString());
        message->setText(text);
    };

    connect(list, &QListWidget::currentRowChanged, &dialog, [&](int) { showCurrent(); });
    connect(list, &QListWidget::itemChanged, &dialog, [&](QListWidgetItem* item) {
        auto& rule = rules.at(static_cast<std::size_t>(list->row(item)));
        rule.name = item->text().trimmed().toStdString();
        rule.enabled = item->checkState() == Qt::Checked;
        update();
    });
    connect(editor, &QPlainTextEdit::textChanged, &dialog, [&]() {
        if (auto* rule = current()) {
            rule->text = editor->toPlainText().toStdString();
        }
        update();
    });
    connect(add, &QPushButton::clicked, &dialog, [&]() {
        std::string name;
        for (int number = 1; name.empty(); ++number) {
            const std::string candidate = tr("Rule%1").arg(number).toStdString();
            if (std::none_of(rules.begin(), rules.end(), [&](const auto& rule) { return rule.name == candidate; })) {
                name = candidate;
            }
        }
        rules.push_back({name, {}, true});
        fill(static_cast<int>(rules.size()) - 1);
        editor->setFocus();
    });
    connect(remove, &QPushButton::clicked, &dialog, [&]() {
        if (const int row = list->currentRow(); current()) {
            rules.erase(rules.begin() + row);
            fill(std::max(0, row - 1));
        }
    });
    connect(insertMenu, &QMenu::aboutToShow, &dialog, [&]() {
        insertMenu->clear();
        const auto addText = [&](QMenu* menu, const QString& label, const QString& text) {
            menu->addAction(label, &dialog, [editor, text]() {
                editor->insertPlainText(text);
                editor->setFocus();
            });
        };
        auto* parameters = insertMenu->addMenu(tr("Parameter"));
        for (const auto& name : names) {
            addText(parameters, name, name);
        }
        parameters->setEnabled(!names.isEmpty());
        auto* features = insertMenu->addMenu(tr("Switch a Feature"));
        for (const auto& f : session_.ListFeatures()) {
            const QString name = QString::fromStdString(f.name.empty() ? f.id : f.name);
            addText(features, name, QStringLiteral("include('%1', %2);\n").arg(name, names.isEmpty() ? QStringLiteral("true") : names.front() + QStringLiteral(" > 0")));
        }
        features->setEnabled(!features->isEmpty());
        insertMenu->addSeparator();
        addText(insertMenu, tr("If ... Else"), QStringLiteral("if ( > ) {\n    \n} else {\n    \n}\n"));
        addText(insertMenu, tr("Refuse a Value"), QStringLiteral("if ( < ) refuse('');\n"));
        addText(insertMenu, tr("Show a Note"), QStringLiteral("note('');\n"));
    });
    const auto applyAll = [&]() {
        const auto result = session_.SetRules(rules);
        if (!result.ok) {
            const QString error = QString::fromStdString(result.error);
            say(error, true);
            // "Rule Sizes: line 3: ..." leads to that line.
            static const QRegularExpression kLine(QStringLiteral("^Rule (.*?): line (\\d+): "));
            if (const auto match = kLine.match(error); match.hasMatch()) {
                if (const auto rows = list->findItems(match.captured(1), Qt::MatchExactly); !rows.isEmpty()) {
                    list->setCurrentItem(rows.front());
                    editor->GoToLine(match.captured(2).toInt());
                }
            }
            return false;
        }
        QStringList notes{tr("The rules are in use.")};
        for (const auto& note : result.notes) {
            notes << QString::fromStdString(note);
        }
        say(notes.join(QLatin1Char('\n')), false);
        emit DocumentMutated();
        update();
        return true;
    };
    connect(apply, &QPushButton::clicked, &dialog, applyAll);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::close);
    fill(0);
    for (;;) {
        dialog.exec();
        if (rules == session_.Rules()) {
            return;
        }
        const auto answer = QMessageBox::question(this, tr("Rules"), tr("Use the changed rules?"),
                                                  QMessageBox::Yes | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Yes);
        if (answer == QMessageBox::Discard || (answer == QMessageBox::Yes && applyAll())) {
            return;
        }
    }
}

} // namespace spark3d::ui::desktop
