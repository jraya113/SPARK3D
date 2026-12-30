#include "tool_table_dialog.hpp"

#include "machining_forms.hpp"
#include "settings.hpp"
#include "spark3d/machining/job.hpp"
#include "value_box.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

using machining::Tool;
using machining::ToolShape;

namespace {

constexpr const char* kToolsKey = "cam/tools";

enum Column { NumberColumn, NameColumn, ShapeColumn, DiameterColumn, CornerColumn, CutLengthColumn, ReachColumn, HolderColumn, EdgesColumn, ColumnCount };

/// The columns with a length
constexpr std::pair<Column, double Tool::*> kLengths[] = {{DiameterColumn, &Tool::diameter}, {CornerColumn, &Tool::corner},
                                                          {CutLengthColumn, &Tool::cutLength}, {ReachColumn, &Tool::reach},
                                                          {HolderColumn, &Tool::holder}};

QSpinBox* MakeCount(int value, int least, int most, QWidget* parent) {
    auto* box = new QSpinBox(parent);
    box->setRange(least, most);
    box->setValue(value);
    return box;
}

} // namespace

ToolTableDialog::ToolTableDialog(std::vector<Tool> tools, document::LengthUnit unit, QWidget* parent) : QDialog(parent), unit_(unit) {
    setObjectName(QStringLiteral("toolTableDialog"));
    setWindowTitle(tr("Tool Table"));
    resize(980, 380);
    auto* layout = new QVBoxLayout(this);
    table_ = new QTableWidget(0, ColumnCount, this);
    table_->setObjectName(QStringLiteral("toolTable"));
    table_->setHorizontalHeaderLabels({tr("Number"), tr("Name"), tr("Shape"), tr("Diameter"), tr("Corner radius"), tr("Cutting length"),
                                       tr("Out of the holder"), tr("Holder diameter"), tr("Edges")});
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setSelectionMode(QAbstractItemView::SingleSelection);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table_->horizontalHeader()->setSectionResizeMode(NameColumn, QHeaderView::Stretch);
    layout->addWidget(table_);
    message_ = new QLabel(this);
    message_->setObjectName(QStringLiteral("toolMessage"));
    message_->setWordWrap(true);
    message_->setTextFormat(Qt::PlainText);
    layout->addWidget(message_);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    const auto add = [&](const char* name, const QString& text, const QString& tip, void (ToolTableDialog::*slot)()) {
        auto* button = buttons->addButton(text, QDialogButtonBox::ActionRole);
        button->setObjectName(QString::fromLatin1(name));
        button->setToolTip(tip);
        button->setAutoDefault(false);
        connect(button, &QPushButton::clicked, this, slot);
    };
    add("addTool", tr("Add"), tr("Adds an end mill"), &ToolTableDialog::Add);
    add("removeTool", tr("Remove"), tr("Takes the selected tool out of this setup"), &ToolTableDialog::Remove);
    add("takeTool", tr("From My Tools..."), tr("Adds one of the tools that this computer remembers"), &ToolTableDialog::TakeRemembered);
    add("rememberTools", tr("Remember"), tr("Keeps these tools on this computer, for other documents"), &ToolTableDialog::Remember);
    connect(buttons, &QDialogButtonBox::accepted, this, &ToolTableDialog::Accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    layout->addWidget(buttons);
    for (const auto& tool : tools) {
        AddRow(tool);
    }
}

void ToolTableDialog::AddRow(const Tool& tool) {
    const int row = table_->rowCount();
    table_->insertRow(row);
    table_->setCellWidget(row, NumberColumn, MakeCount(tool.number, 1, 999, table_));
    table_->setCellWidget(row, NameColumn, new QLineEdit(QString::fromStdString(tool.name), table_));
    auto* shape = new QComboBox(table_);
    shape->addItems({tr("Flat"), tr("Ball"), tr("Bull nose")});
    shape->setCurrentIndex(static_cast<int>(tool.shape));
    table_->setCellWidget(row, ShapeColumn, shape);
    for (const auto& [column, member] : kLengths) {
        auto* box = new ValueBox({}, table_);
        box->setDecimals(3);
        box->setRange(0.0, 1000.0);
        box->ShowAsLength(unit_);
        box->SetNumber(tool.*member);
        table_->setCellWidget(row, column, box);
    }
    table_->setCellWidget(row, EdgesColumn, MakeCount(tool.edges, 1, 20, table_));
    auto* corner = table_->cellWidget(row, CornerColumn);
    const auto showCorner = [shape, corner]() { corner->setEnabled(shape->currentIndex() == static_cast<int>(ToolShape::Bull)); };
    connect(shape, &QComboBox::currentIndexChanged, corner, showCorner);
    showCorner();
    table_->selectRow(row);
}

std::vector<Tool> ToolTableDialog::Tools() const {
    std::vector<Tool> out;
    for (int row = 0; row < table_->rowCount(); ++row) {
        Tool tool;
        tool.number = static_cast<QSpinBox*>(table_->cellWidget(row, NumberColumn))->value();
        tool.name = static_cast<QLineEdit*>(table_->cellWidget(row, NameColumn))->text().trimmed().toStdString();
        tool.shape = static_cast<ToolShape>(static_cast<QComboBox*>(table_->cellWidget(row, ShapeColumn))->currentIndex());
        for (const auto& [column, member] : kLengths) {
            tool.*member = static_cast<ValueBox*>(table_->cellWidget(row, column))->value();
        }
        if (tool.shape != ToolShape::Bull) {
            tool.corner = 0.0;
        }
        tool.edges = static_cast<QSpinBox*>(table_->cellWidget(row, EdgesColumn))->value();
        out.push_back(std::move(tool));
    }
    return out;
}

int ToolTableDialog::FreeNumber() const {
    int most = 0;
    for (const auto& tool : Tools()) {
        most = std::max(most, tool.number);
    }
    return std::min(999, most + 1);
}

void ToolTableDialog::Add() {
    Tool tool;
    tool.number = FreeNumber();
    AddRow(tool);
}

void ToolTableDialog::Remove() {
    if (table_->currentRow() >= 0) {
        table_->removeRow(table_->currentRow());
    }
}

std::vector<Tool> ToolTableDialog::Remembered() {
    const auto read = machining::ToolsFromJson(Settings().value(QLatin1String(kToolsKey)).toString().toStdString());
    return read ? read.value : std::vector<Tool>{};
}

void ToolTableDialog::TakeRemembered() {
    const auto known = Remembered();
    if (known.empty()) {
        message_->setText(tr("This computer remembers no tools yet. Enter some here and choose Remember."));
        return;
    }
    QStringList names;
    for (const auto& tool : known) {
        names << MachiningForms::NameOf(tool, unit_);
    }
    bool isChosen = false;
    const QString name = QInputDialog::getItem(this, tr("My Tools"), tr("Tool:"), names, 0, false, &isChosen);
    if (!isChosen) {
        return;
    }
    Tool tool = known[static_cast<std::size_t>(names.indexOf(name))];
    const auto own = Tools();
    if (std::any_of(own.begin(), own.end(), [&](const Tool& each) { return each.number == tool.number; })) {
        tool.number = FreeNumber();
    }
    AddRow(tool);
}

void ToolTableDialog::Remember() {
    if (const QString problem = Problem(); !problem.isEmpty()) {
        message_->setText(problem);
        return;
    }
    // Tools with the same number are replaced.
    auto known = Remembered();
    for (const auto& tool : Tools()) {
        std::erase_if(known, [&](const Tool& each) { return each.number == tool.number; });
        known.push_back(tool);
    }
    std::sort(known.begin(), known.end(), [](const Tool& a, const Tool& b) { return a.number < b.number; });
    Settings().setValue(QLatin1String(kToolsKey), QString::fromStdString(machining::ToJson(known)));
    message_->setText(tr("This computer remembers %1 tools.").arg(known.size()));
}

QString ToolTableDialog::Problem() const {
    const auto tools = Tools();
    if (tools.empty()) {
        return tr("Add at least one tool.");
    }
    for (std::size_t i = 0; i < tools.size(); ++i) {
        if (const auto problem = machining::ProblemOf(tools[i]); !problem.empty()) {
            return tr("Tool %1: %2").arg(tools[i].number).arg(QString::fromStdString(problem));
        }
        for (std::size_t j = i + 1; j < tools.size(); ++j) {
            if (tools[i].number == tools[j].number) {
                return tr("Two tools have the number %1.").arg(tools[i].number);
            }
        }
    }
    return {};
}

void ToolTableDialog::Accept() {
    if (const QString problem = Problem(); !problem.isEmpty()) {
        message_->setText(problem);
        return;
    }
    accept();
}

} // namespace spark3d::ui::desktop
