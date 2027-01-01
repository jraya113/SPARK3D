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

/// The window for design rules
class RulesWindow {
public:
    explicit RulesWindow(DesktopWorkspace& workspace) : workspace_(workspace) {}

    void Run();

private:
    void BuildEditor();
    void BuildButtons();
    document::DesignRule* Current();
    void Update();
    void ShowCurrent();
    void Fill(int select);
    void Say(const QString& text, bool isProblem);
    void ConnectInputs();
    void OnAdd();
    void OnInsertMenuAboutToShow();
    bool ApplyAll();

    DesktopWorkspace& workspace_;
    QDialog dialog_{&workspace_};
    QVBoxLayout* layout_ = nullptr;
    QListWidget* list_ = nullptr;
    CodeEditor* editor_ = nullptr;
    QLabel* message_ = nullptr;
    QPushButton* addButton__ = nullptr;
    QPushButton* removeButton_ = nullptr;
    QPushButton* insertButton_ = nullptr;
    QMenu* insertMenu_ = nullptr;
    QPushButton* applyButton_ = nullptr;
    QPushButton* close_ = nullptr;
    std::vector<document::DesignRule> rules_;
    QStringList names_;
};

void RulesWindow::Run() {
    dialog_.setWindowTitle(DesktopWorkspace::tr("Rules"));
    dialog_.setObjectName(QStringLiteral("rulesDialog"));
    dialog_.resize(860, 520);
    layout_ = new QVBoxLayout(&dialog_);
    auto* hint =
        new QLabel(DesktopWorkspace::tr(
                       "Rules run after every change. They can set parameters, switch features on and off, and refuse values."),
                   &dialog_);
    hint->setWordWrap(true);
    layout_->addWidget(hint);

    BuildEditor();

    BuildButtons();

    rules_ = workspace_.session_.Rules();
    for (const auto& p : workspace_.session_.ListGlobalParameters()) {
        names_ << QString::fromStdString(p.name);
    }
    editor_->SetNames(names_);

    ConnectInputs();
    QObject::connect(addButton__, &QPushButton::clicked, &dialog_, [this] { OnAdd(); });
    QObject::connect(removeButton_, &QPushButton::clicked, &dialog_, [&]() {
        if (const int row = list_->currentRow(); Current()) {
            rules_.erase(rules_.begin() + row);
            Fill(std::max(0, row - 1));
        }
    });
    QObject::connect(insertMenu_, &QMenu::aboutToShow, &dialog_, [this] { OnInsertMenuAboutToShow(); });
    QObject::connect(applyButton_, &QPushButton::clicked, &dialog_, [this]() { return ApplyAll(); });
    QObject::connect(close_, &QPushButton::clicked, &dialog_, &QDialog::close);
    Fill(0);
    for (;;) {
        dialog_.exec();
        if (rules_ == workspace_.session_.Rules()) {
            return;
        }
        const auto answer = QMessageBox::question(&workspace_, DesktopWorkspace::tr("Rules"), DesktopWorkspace::tr("Use the changed rules?"),
                                                  QMessageBox::Yes | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Yes);
        if (answer == QMessageBox::Discard || (answer == QMessageBox::Yes && ApplyAll())) {
            return;
        }
    }
}

void RulesWindow::BuildEditor() {
    auto* parts = new QSplitter(&dialog_);
    list_ = new QListWidget(parts);
    list_->setObjectName(QStringLiteral("ruleList"));
    editor_ = new CodeEditor(kKeywords, kFunctions, parts);
    editor_->setObjectName(QStringLiteral("ruleText"));
    editor_->setPlaceholderText(DesktopWorkspace::tr("if (width > 100) { holes := 4; } else { holes := 2; }"));
    parts->setStretchFactor(0, 1);
    parts->setStretchFactor(1, 4);
    layout_->addWidget(parts, 1);

    message_ = new QLabel(&dialog_);
    message_->setObjectName(QStringLiteral("ruleMessage"));
    message_->setWordWrap(true);
    layout_->addWidget(message_);
}

void RulesWindow::BuildButtons() {
    auto* buttons = new QHBoxLayout;
    const auto addButton = [&](const char* name, const QString& text) {
        auto* button = new QPushButton(text, &dialog_);
        button->setObjectName(QString::fromLatin1(name));
        button->setAutoDefault(false);
        buttons->addWidget(button);
        return button;
    };
    addButton__ = addButton("addRule", DesktopWorkspace::tr("Add"));
    removeButton_ = addButton("deleteRule", DesktopWorkspace::tr("Delete"));
    insertButton_ = addButton("insertInRule", DesktopWorkspace::tr("Insert"));
    insertMenu_ = new QMenu(insertButton_);
    insertButton_->setMenu(insertMenu_);
    buttons->addStretch();
    applyButton_ = addButton("applyRules", DesktopWorkspace::tr("Apply"));
    close_ = addButton("closeRules", DesktopWorkspace::tr("Close"));
    layout_->addLayout(buttons);
}

document::DesignRule* RulesWindow::Current() {
    const int row = list_->currentRow();
    return row >= 0 && row < static_cast<int>(rules_.size()) ? &rules_[static_cast<std::size_t>(row)] : nullptr;
}

void RulesWindow::Update() {
    const bool any = Current() != nullptr;
    for (QWidget* part : {static_cast<QWidget*>(editor_), static_cast<QWidget*>(removeButton_), static_cast<QWidget*>(insertButton_)}) {
        part->setEnabled(any);
    }
    applyButton_->setEnabled(rules_ != workspace_.session_.Rules());
}

void RulesWindow::ShowCurrent() {
    const QSignalBlocker quiet(editor_);
    editor_->setPlainText(Current() ? QString::fromStdString(Current()->text) : QString());
    Update();
}

void RulesWindow::Fill(int select) {
    {
        const QSignalBlocker quiet(list_);
        list_->clear();
        for (const auto& rule : rules_) {
            auto* item = new QListWidgetItem(QString::fromStdString(rule.name), list_);
            item->setFlags(item->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsEditable);
            item->setCheckState(rule.enabled ? Qt::Checked : Qt::Unchecked);
        }
        list_->setCurrentRow(std::min(select, list_->count() - 1));
    }
    ShowCurrent();
}

void RulesWindow::Say(const QString& text, bool isProblem) {
    message_->setStyleSheet(isProblem ? QStringLiteral("color: %1;").arg(CurrentTheme().error.name()) : QString());
    message_->setText(text);
}

void RulesWindow::ConnectInputs() {
    QObject::connect(list_, &QListWidget::currentRowChanged, &dialog_, [&](int) { ShowCurrent(); });
    QObject::connect(list_, &QListWidget::itemChanged, &dialog_, [&](QListWidgetItem* item) {
        auto& rule = rules_.at(static_cast<std::size_t>(list_->row(item)));
        rule.name = item->text().trimmed().toStdString();
        rule.enabled = item->checkState() == Qt::Checked;
        Update();
    });
    QObject::connect(editor_, &QPlainTextEdit::textChanged, &dialog_, [&]() {
        if (auto* rule = Current()) {
            rule->text = editor_->toPlainText().toStdString();
        }
        Update();
    });
}

void RulesWindow::OnAdd() {
    std::string name;
    for (int number = 1; name.empty(); ++number) {
        const std::string candidate = DesktopWorkspace::tr("Rule%1").arg(number).toStdString();
        if (std::none_of(rules_.begin(), rules_.end(), [&](const auto& rule) { return rule.name == candidate; })) {
            name = candidate;
        }
    }
    rules_.push_back({name, {}, true});
    Fill(static_cast<int>(rules_.size()) - 1);
    editor_->setFocus();
}

void RulesWindow::OnInsertMenuAboutToShow() {
    insertMenu_->clear();
    const auto addText = [&](QMenu* menu, const QString& label, const QString& text) {
        menu->addAction(label, &dialog_, [this, editor = editor_, text]() {
            editor->insertPlainText(text);
            editor->setFocus();
        });
    };
    auto* parameters = insertMenu_->addMenu(DesktopWorkspace::tr("Parameter"));
    for (const auto& name : names_) {
        addText(parameters, name, name);
    }
    parameters->setEnabled(!names_.isEmpty());
    auto* features = insertMenu_->addMenu(DesktopWorkspace::tr("Switch a Feature"));
    for (const auto& f : workspace_.session_.ListFeatures()) {
        const QString name = QString::fromStdString(f.name.empty() ? f.id : f.name);
        addText(features, name,
                QStringLiteral("include('%1', %2);\n")
                    .arg(name, names_.isEmpty() ? QStringLiteral("true") : names_.front() + QStringLiteral(" > 0")));
    }
    features->setEnabled(!features->isEmpty());
    insertMenu_->addSeparator();
    addText(insertMenu_, DesktopWorkspace::tr("If ... Else"), QStringLiteral("if ( > ) {\n    \n} else {\n    \n}\n"));
    addText(insertMenu_, DesktopWorkspace::tr("Refuse a Value"), QStringLiteral("if ( < ) refuse('');\n"));
    addText(insertMenu_, DesktopWorkspace::tr("Show a Note"), QStringLiteral("note('');\n"));
}

bool RulesWindow::ApplyAll() {
    const auto result = workspace_.session_.SetRules(rules_);
    if (!result.ok) {
        const QString error = QString::fromStdString(result.error);
        Say(error, true);
        // "Rule Sizes: line 3: ..." leads to that line.
        static const QRegularExpression kLine(QStringLiteral("^Rule (.*?): line (\\d+): "));
        if (const auto match = kLine.match(error); match.hasMatch()) {
            if (const auto rows = list_->findItems(match.captured(1), Qt::MatchExactly); !rows.isEmpty()) {
                list_->setCurrentItem(rows.front());
                editor_->GoToLine(match.captured(2).toInt());
            }
        }
        return false;
    }
    QStringList notes{DesktopWorkspace::tr("The rules are in use.")};
    for (const auto& note : result.notes) {
        notes << QString::fromStdString(note);
    }
    Say(notes.join(QLatin1Char('\n')), false);
    emit workspace_.DocumentMutated();
    Update();
    return true;
}

// The rules are edited in the window, and go into the document together when the user applies them.
void DesktopWorkspace::OnShowRules() {
    RulesWindow(*this).Run();
}

} // namespace spark3d::ui::desktop
