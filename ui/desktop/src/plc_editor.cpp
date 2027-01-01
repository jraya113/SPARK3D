#include "plc_editor.hpp"

#include "code_editor.hpp"
#include "file_dialogs.hpp"
#include "picked_file.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSplitter>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr qint64 kLargestFile = 4 << 20;
constexpr int kCheckAfter = 400; // Milliseconds without typing

const QStringList& Keywords() {
    static const QStringList words =
        QStringLiteral(
            "program end_program function end_function function_block end_function_block var var_input var_output var_in_out var_global var_external "
            "var_temp end_var at retain constant type end_type struct end_struct array of if then elsif else end_if case end_case for to by do end_for "
            "while end_while repeat until end_repeat exit return and or xor not mod true false configuration end_configuration resource end_resource "
            "on task with interval priority bool byte word dword lword sint int dint lint usint uint udint ulint real lreal time string")
            .split(QLatin1Char(' '));
    return words;
}

const QStringList& Functions() {
    static const QStringList words =
        QStringLiteral("ton tof tp ctu ctd ctud r_trig f_trig sr rs abs sqrt ln log exp sin cos tan limit sel mux max min shl shr rol ror len left right mid").split(QLatin1Char(' '));
    return words;
}

} // namespace

PlcEditor::PlcEditor(const QString& reference, std::vector<electronics::PlcTerminal> terminals, const std::string& program, QString name, QWidget* parent)
    : QDialog(parent), terminals_(std::move(terminals)), name_(std::move(name)), text_(new CodeEditor(Keywords(), Functions(), this)), state_(new QLabel(this)), toMistake_(new QPushButton(tr("Go to the Mistake"), this)), wait_(new QTimer(this)) {
    setObjectName(QStringLiteral("plcEditor"));
    setWindowTitle(tr("Program of %1").arg(reference));
    resize(940, 640);
    text_->setObjectName(QStringLiteral("plcText"));
    state_->setObjectName(QStringLiteral("plcState"));
    state_->setTextFormat(Qt::PlainText);
    state_->setWordWrap(true);
    toMistake_->setObjectName(QStringLiteral("plcToMistake"));
    toMistake_->setAutoDefault(false);
    connect(toMistake_, &QPushButton::clicked, this, [this]() { text_->GoToLine(mistakeLine_); });

    auto* all = new QVBoxLayout(this);
    all->addWidget(MakeBar());
    auto* parts = new QSplitter(this);
    parts->addWidget(text_);
    parts->addWidget(MakeTerminals());
    parts->setStretchFactor(0, 1);
    parts->setSizes({680, 240});
    all->addWidget(parts, 1);
    auto* line = new QHBoxLayout;
    line->addWidget(state_, 1);
    line->addWidget(toMistake_);
    all->addLayout(line);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
    use_ = buttons->addButton(tr("Use Program"), QDialogButtonBox::AcceptRole);
    use_->setObjectName(QStringLiteral("plcUse"));
    use_->setAutoDefault(false);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &PlcEditor::reject);
    all->addWidget(buttons);

    wait_->setSingleShot(true);
    wait_->setInterval(kCheckAfter);
    connect(wait_, &QTimer::timeout, this, &PlcEditor::Check);
    text_->setPlainText(program.empty() ? QString::fromUtf8(electronics::PlcExamples().front().program) : QString::fromStdString(program));
    text_->document()->setModified(false);
    connect(text_, &QPlainTextEdit::textChanged, this, [this]() {
        use_->setEnabled(false); // Until it has been checked
        wait_->start();
    });
    Check();
    text_->setFocus();
}

QWidget* PlcEditor::MakeBar() {
    auto* bar = new QWidget(this);
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(0, 0, 0, 0);
    auto* examples = new QComboBox(bar);
    examples->setObjectName(QStringLiteral("plcExamples"));
    examples->setPlaceholderText(tr("Start from an Example…"));
    for (const auto& example : electronics::PlcExamples()) {
        examples->addItem(tr(example.name));
        examples->setItemData(examples->count() - 1, tr(example.about) + QLatin1Char('.'), Qt::ToolTipRole);
    }
    examples->setCurrentIndex(-1);
    examples->setMinimumWidth(240);
    connect(examples, &QComboBox::activated, this, [this, examples](int index) {
        Start(index);
        examples->setCurrentIndex(-1); // So the same one can be taken again.
    });
    row->addWidget(examples);
    row->addStretch(1);
    const QString filter = tr("PLC Programs (*.st *.iecst *.txt)");
    const auto button = [&](const QString& label, const char* name, const auto& action) {
        auto* made = new QPushButton(label, bar);
        made->setObjectName(QLatin1String(name));
        made->setAutoDefault(false);
        connect(made, &QPushButton::clicked, this, action);
        row->addWidget(made);
    };
    button(tr("Open…"), "plcOpen", [this, filter]() {
        if (const auto file = files::OpenFileName(this, tr("Open a PLC Program"), {}, filter); !file.isEmpty()) {
            Open(file);
        }
    });
    button(tr("Save As…"), "plcSave", [this]() {
        if (const auto file = files::SaveFileName(this, tr("Save the PLC Program"), name_, tr("PLC Programs (*.st)")); !file.isEmpty()) {
            Save(file);
        }
    });
    return bar;
}

QWidget* PlcEditor::MakeTerminals() {
    auto* table = new QTableWidget(static_cast<int>(terminals_.size()), 2, this);
    table->setObjectName(QStringLiteral("plcTerminals"));
    table->setHorizontalHeaderLabels({tr("Terminal"), tr("In the program")});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setToolTip(tr("Double-click a terminal to write its place into the program."));
    int row = 0;
    for (const auto& terminal : terminals_) {
        table->setItem(row, 0, new QTableWidgetItem(QString::fromStdString(terminal.name)));
        table->setItem(row, 1, new QTableWidgetItem(QStringLiteral("%1 : %2").arg(QString::fromStdString(terminal.place), QString::fromStdString(terminal.type))));
        ++row;
    }
    connect(table, &QTableWidget::cellDoubleClicked, this, [this](int at, int) {
        const auto& terminal = terminals_[static_cast<std::size_t>(at)];
        text_->insertPlainText(QStringLiteral("AT %1 : %2;").arg(QString::fromStdString(terminal.place), QString::fromStdString(terminal.type)));
        text_->setFocus();
    });
    return table;
}

std::string PlcEditor::Program() const { return text_->toPlainText().toStdString(); }

bool PlcEditor::MayLose(const QString& question) {
    return !text_->document()->isModified() ||
           QMessageBox::question(this, windowTitle(), question, QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Cancel) == QMessageBox::Discard;
}

void PlcEditor::Start(int example) {
    const auto all = electronics::PlcExamples();
    if (example < 0 || static_cast<std::size_t>(example) >= all.size() || !MayLose(tr("The example replaces your program. Discard your changes?"))) {
        return;
    }
    const auto& chosen = all[static_cast<std::size_t>(example)];
    name_ = tr(chosen.name) + QStringLiteral(".st");
    text_->setPlainText(QString::fromUtf8(chosen.program));
    text_->document()->setModified(false);
    Check();
}

bool PlcEditor::Open(const QString& file) {
    if (!MayLose(tr("The file replaces your program. Discard your changes?"))) {
        return false;
    }
    QFile in(file);
    if (!in.open(QIODevice::ReadOnly) || in.size() > kLargestFile) {
        state_->setText(in.isOpen() ? tr("This file is too large for a program.") : tr("The file could not be opened: %1").arg(in.errorString()));
        return false;
    }
    name_ = NameWithEnding(file);
    text_->setPlainText(QString::fromUtf8(in.readAll()));
    text_->document()->setModified(false);
    Check();
    return true;
}

bool PlcEditor::Save(const QString& file) {
    const QString target = IsFileAddress(file) || file.contains(QLatin1Char('.')) ? file : file + QStringLiteral(".st");
    const auto written = WritePickedText(target, text_->toPlainText().toUtf8());
    if (!written) {
        QMessageBox::warning(this, windowTitle(), QString::fromStdString(written.error));
        return false;
    }
    name_ = NameWithEnding(target);
    text_->document()->setModified(false);
    state_->setText(tr("Saved as %1.").arg(name_));
    return true;
}

void PlcEditor::Check() {
    wait_->stop();
    const auto program = Program();
    const auto mistake = electronics::FindPlcMistake(program);
    mistakeLine_ = mistake.line;
    toMistake_->setVisible(mistake.line > 0);
    use_->setEnabled(mistake.text.empty());
    if (!mistake.text.empty()) {
        state_->setText(QString::fromStdString(mistake.text) + QLatin1Char('.'));
        return;
    }
    QStringList missing;
    for (const auto& place : electronics::MissingPlcPlaces(program, terminals_)) {
        missing << QString::fromStdString(place);
    }
    state_->setText(missing.isEmpty() ? tr("The program can run.") : tr("The program can run, but this PLC has no terminal for %1.").arg(missing.join(QStringLiteral(", "))));
}

void PlcEditor::reject() {
    if (MayLose(tr("Discard your changes to the program?"))) {
        QDialog::reject();
    }
}

} // namespace spark3d::ui::desktop
