// What the parts list and a table of the user's own show.
#include "drawing_table_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "drawing_panel.hpp"
#include "file_dialogs.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "spark3d/document/parameter_sheet.hpp"
#include "spark3d/document/project_properties.hpp"
#include "spark3d/ui/files/picked_address.hpp"

#include <QApplication>
#include <QClipboard>
#include <QGridLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QShortcut>
#include <QSignalBlocker>
#include <QTableWidget>

#include <algorithm>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using drawing::Drawing;
using drawing::Sheet;

namespace {

constexpr int kMostRows = 200;
constexpr int kMostColumns = 20;

QString NameOfColumn(const std::string& key) {
    static const std::vector<std::pair<std::string, QString>> kNames{{"item", DesktopWorkspace::tr("Item number")},
                                                                     {"qty", DesktopWorkspace::tr("Quantity")},
                                                                     {"number", DesktopWorkspace::tr("Part number")},
                                                                     {"name", DesktopWorkspace::tr("Name")},
                                                                     {"description", DesktopWorkspace::tr("Description")},
                                                                     {"material", DesktopWorkspace::tr("Material")},
                                                                     {"revision", DesktopWorkspace::tr("Revision")},
                                                                     {"configuration", DesktopWorkspace::tr("Size of the part, from its table")},
                                                                     {"mass", DesktopWorkspace::tr("Mass of one")},
                                                                     {"totalMass", DesktopWorkspace::tr("Mass of all")}};
    const auto it = std::find_if(kNames.begin(), kNames.end(), [&](const auto& each) { return each.first == key; });
    if (it == kNames.end() && key.starts_with(drawing::kPropertyColumn)) {
        const auto name = QString::fromStdString(key.substr(drawing::kPropertyColumn.size()));
        return DesktopWorkspace::tr("Property: %1").arg(name.left(1) + name.mid(1).toLower());
    }
    return it == kNames.end() ? QString::fromStdString(key) : it->second;
}

/// The columns that a parts list can have: the fixed ones, the usual properties, and the own properties of the parts.
std::vector<std::string> ColumnKeys(const std::vector<drawing::Part>& parts) {
    std::vector<std::string> keys{"item", "qty", "number", "name", "description", "material", "revision", "configuration", "mass", "totalMass"};
    const auto add = [&](const std::string& name) {
        const auto key = std::string(drawing::kPropertyColumn) + name;
        // These three have columns already.
        if (name != "PART NUMBER" && name != "DESCRIPTION" && name != "REVISION" && std::find(keys.begin(), keys.end(), key) == keys.end()) {
            keys.push_back(key);
        }
    };
    for (const auto& field : document::kPropertyFields) {
        add(QString::fromUtf8(field.name).toUpper().toStdString());
    }
    for (const auto& part : parts) {
        for (const auto& [key, text] : part.values) {
            if (key.starts_with(drawing::kPropertyColumn)) {
                add(key.substr(drawing::kPropertyColumn.size()));
            }
        }
    }
    return keys;
}

QString CellText(const QTableWidget& table, int row, int column) {
    const auto* item = table.item(row, column);
    return item ? item->text().trimmed() : QString();
}

/// Puts texts into the table from this cell on. The table grows when they need more room.
void Fill(QTableWidget& table, int row, int column, const std::vector<std::vector<std::string>>& rows) {
    std::size_t wide = 0;
    for (const auto& each : rows) {
        wide = std::max(wide, each.size());
    }
    table.setRowCount(std::min(kMostRows, std::max(table.rowCount(), row + static_cast<int>(rows.size()))));
    table.setColumnCount(std::min(kMostColumns, std::max(table.columnCount(), column + static_cast<int>(wide))));
    for (int r = row; r < table.rowCount() && r - row < static_cast<int>(rows.size()); ++r) {
        const auto& texts = rows[static_cast<std::size_t>(r - row)];
        for (int c = column; c < table.columnCount() && c - column < static_cast<int>(texts.size()); ++c) {
            table.setItem(r, c, new QTableWidgetItem(QString::fromStdString(texts[static_cast<std::size_t>(c - column)])));
        }
    }
}

} // namespace

void DrawingTableCommands::EditPartsList(int id) {
    const auto& table = *drawing::FindTable(workspace_.drawingCanvas_->CurrentSheet(), id);
    const auto shown = table.columns.empty() ? drawing::UsualColumns() : table.columns;
    ParameterDialog panel(tr("Parts List"), &workspace_);
    auto* list = panel.AddList(QStringLiteral("columns"), tr("Columns, from left to right:"), true);
    const auto add = [&](const drawing::TableColumn& column, bool isShown) {
        auto* entry = new QListWidgetItem(NameOfColumn(column.key));
        entry->setData(Qt::UserRole, QString::fromStdString(column.key));
        entry->setData(Qt::UserRole + 1, QString::fromStdString(drawing::TitleOf(column)));
        entry->setFlags((entry->flags() | Qt::ItemIsUserCheckable) & ~Qt::ItemIsDropEnabled);
        entry->setCheckState(isShown ? Qt::Checked : Qt::Unchecked);
        list->addItem(entry);
    };
    for (const auto& column : shown) {
        add(column, true);
    }
    const auto& info = workspace_.drawingCanvas_->Info();
    auto parts = info.parts;
    for (const auto& [source, its] : info.sources) {
        parts.insert(parts.end(), its.parts.begin(), its.parts.end());
    }
    for (const auto& key : ColumnKeys(parts)) {
        if (std::none_of(shown.begin(), shown.end(), [&](const auto& column) { return column.key == key; })) {
            add({key, {}}, false);
        }
    }
    auto* title = panel.AddText(QStringLiteral("title"), tr("Heading:"), QString());
    auto* up = panel.AddButton(QStringLiteral("moveLeft"), tr("Move Left"));
    auto* down = panel.AddButton(QStringLiteral("moveRight"), tr("Move Right"));
    panel.AddNote(QStringLiteral("note"))->setText(tr("Click a column to give it another heading."));
    list->setCurrentRow(0);
    const auto showTitle = [&]() {
        if (const auto* entry = list->currentItem()) {
            title->setText(entry->data(Qt::UserRole + 1).toString());
        }
    };
    showTitle();
    connect(list, &QListWidget::currentRowChanged, &panel, showTitle);
    connect(title, &QLineEdit::textEdited, &panel, [&](const QString& typed) {
        if (auto* entry = list->currentItem()) {
            entry->setData(Qt::UserRole + 1, typed); // Tells the panel that something changed
        }
    });
    const auto move = [&](int by) {
        const int from = list->currentRow();
        const int to = from + by;
        if (from >= 0 && to >= 0 && to < list->count()) {
            auto* entry = list->takeItem(from);
            list->insertItem(to, entry);
            list->setCurrentItem(entry);
            emit panel.ValueChanged();
        }
    };
    connect(up, &QPushButton::clicked, &panel, [&]() { move(-1); });
    connect(down, &QPushButton::clicked, &panel, [&]() { move(1); });
    const auto columns = [&]() {
        std::vector<drawing::TableColumn> out;
        for (int i = 0; i < list->count(); ++i) {
            const auto* entry = list->item(i);
            if (entry->checkState() != Qt::Checked) {
                continue;
            }
            drawing::TableColumn column{entry->data(Qt::UserRole).toString().toStdString(), {}};
            const std::string typed = entry->data(Qt::UserRole + 1).toString().trimmed().toStdString();
            column.title = typed == drawing::TitleOf(column) ? std::string() : typed;
            out.push_back(std::move(column));
        }
        return out;
    };
    panel.SetCheck([&]() { return columns().empty() ? tr("Choose at least one column.") : QString(); });
    workspace_.RunDrawingPanel(panel, tr("Parts List"), [&](Drawing&, Sheet& sheet) {
        auto chosen = columns();
        drawing::FindTable(sheet, id)->columns = chosen == drawing::UsualColumns() ? std::vector<drawing::TableColumn>{} : std::move(chosen);
    });
}

/// The panel of a table with own texts
class TableEditing {
public:
    TableEditing(DrawingTableCommands& workspace, int id) : workspace_(workspace), id_(id) {}

    void Run();

private:
    int Here(bool row);
    void Button(const char* name, const QString& text, auto run);
    void AddRowButtons();
    void OnReadTable(QTableWidget* table);
    void OnPasteChosen(QTableWidget* table);
    void Change(Drawing& drawing, Sheet& sheet);

    DrawingTableCommands& workspace_;
    int id_;
    ParameterDialog panel_{id_ == 0 ? DrawingTableCommands::tr("Custom Table") : DrawingTableCommands::tr("Edit Table"), &workspace_.workspace_};
    QTableWidget* table_ = nullptr;
    QWidget* buttons_ = nullptr;
    QGridLayout* grid_ = nullptr;
    int shown_ = 0;
};

void TableEditing::Run() {
    table_ = new QTableWidget(4, 3, &panel_);
    table_->setObjectName(QStringLiteral("cells"));
    table_->setMinimumSize(250, 220);
    table_->horizontalHeader()->setDefaultSectionSize(90);
    table_->horizontalHeader()->hide();
    table_->setToolTip(DrawingTableCommands::tr("The first row holds the headings. Ctrl+V pastes cells from a spreadsheet"));
    panel_.AddWidget(table_);
    if (id_ == 0) {
        Fill(*table_, 0, 0,
             {{DrawingTableCommands::tr("Item").toStdString(), DrawingTableCommands::tr("Description").toStdString(),
               DrawingTableCommands::tr("Value").toStdString()}});
    } else {
        const auto& cells = drawing::FindTable(workspace_.workspace_.drawingCanvas_->CurrentSheet(), id_)->cells;
        table_->setRowCount(static_cast<int>(cells.size()));
        table_->setColumnCount(static_cast<int>(cells.front().size()));
        Fill(*table_, 0, 0, cells);
    }
    buttons_ = new QWidget(&panel_);
    grid_ = new QGridLayout(buttons_);
    grid_->setContentsMargins(0, 0, 0, 0);
    panel_.AddWidget(buttons_);
    AddRowButtons();
    Button("readTable", DrawingTableCommands::tr("Read CSV File..."), [this, table = table_] { OnReadTable(table); });
    auto* paste = new QShortcut(QKeySequence::Paste, table_);
    paste->setContext(Qt::WidgetShortcut);
    QObject::connect(paste, &QShortcut::activated, &panel_, [this, table = table_] { OnPasteChosen(table); });
    QObject::connect(table_, &QTableWidget::cellChanged, &panel_, [this]() { emit panel_.ValueChanged(); });

    shown_ = id_;
    if (workspace_.workspace_.RunDrawingPanel(
            panel_, id_ == 0 ? DrawingTableCommands::tr("Custom Table") : DrawingTableCommands::tr("Edit Table"),
            [this](Drawing& drawing, Sheet& sheet) { Change(drawing, sheet); })) {
        workspace_.workspace_.drawingCanvas_->SelectItem(shown_);
    }
}

int TableEditing::Here(bool row) {
    return row ? std::max(0, table_->currentRow()) : std::max(0, table_->currentColumn());
}

void TableEditing::Button(const char* name, const QString& text, auto run) {
    auto* made = new QPushButton(text, buttons_);
    made->setObjectName(QString::fromLatin1(name));
    made->setAutoDefault(false);
    const int count = grid_->count();
    grid_->addWidget(made, count / 2, count % 2);
    workspace_.connect(made, &QPushButton::clicked, &panel_, [this, table = table_, run]() {
        {
            const QSignalBlocker quiet(table);
            run();
        }
        table->viewport()->update();
        emit panel_.ValueChanged();
    });
}

void TableEditing::AddRowButtons() {
    Button("addRow", DrawingTableCommands::tr("Add Row"), [this, table = table_]() {
        if (table->rowCount() < kMostRows) {
            table->insertRow(table->currentRow() < 0 ? table->rowCount() : Here(true) + 1);
        }
    });
    Button("addColumn", DrawingTableCommands::tr("Add Column"), [this, table = table_]() {
        if (table->columnCount() < kMostColumns) {
            table->insertColumn(table->currentColumn() < 0 ? table->columnCount() : Here(false) + 1);
        }
    });
    Button("removeRow", DrawingTableCommands::tr("Remove Row"), [this, table = table_]() {
        if (table->rowCount() > 1) {
            table->removeRow(table->currentRow() < 0 ? table->rowCount() - 1 : Here(true));
        }
    });
    Button("removeColumn", DrawingTableCommands::tr("Remove Column"), [this, table = table_]() {
        if (table->columnCount() > 1) {
            table->removeColumn(table->currentColumn() < 0 ? table->columnCount() - 1 : Here(false));
        }
    });
}

void TableEditing::OnReadTable(QTableWidget* table) {
    const QString file = files::OpenFileName(&workspace_.workspace_, DrawingTableCommands::tr("Read Table"), QString(),
                                             DrawingTableCommands::tr("Tables (*.csv *.txt)"));
    picked::File source(file);
    if (file.isEmpty() || !source.open(QIODevice::ReadOnly)) {
        return;
    }
    const auto read = document::ReadCsv(source.read(1'000'000).toStdString());
    if (!read || read.value.rows.empty()) {
        panel_.SetMessage(read ? DrawingTableCommands::tr("The file is empty.") : QString::fromStdString(read.error));
        return;
    }
    table->clear();
    table->setRowCount(1);
    table->setColumnCount(1);
    Fill(*table, 0, 0, read.value.rows);
}

void TableEditing::OnPasteChosen(QTableWidget* table) {
    std::vector<std::vector<std::string>> rows;
    for (const auto& line : QApplication::clipboard()->text().remove(QLatin1Char('\r')).split(QLatin1Char('\n'))) {
        auto& row = rows.emplace_back();
        for (const auto& cell : line.split(QLatin1Char('\t'))) {
            row.push_back(cell.toStdString());
        }
    }
    if (rows.size() > 1 && rows.back() == std::vector<std::string>{""}) {
        rows.pop_back(); // A spreadsheet ends its last row too.
    }
    {
        const QSignalBlocker quiet(table);
        Fill(*table, Here(true), Here(false), rows);
    }
    table->viewport()->update();
    emit panel_.ValueChanged();
}

void TableEditing::Change(Drawing& drawing, Sheet& sheet) {
    std::vector<std::vector<std::string>> cells;
    for (int row = 0; row < table_->rowCount(); ++row) {
        auto& texts = cells.emplace_back();
        for (int column = 0; column < table_->columnCount(); ++column) {
            texts.push_back(CellText(*table_, row, column).toStdString());
        }
    }
    if (id_ == 0) {
        const auto kind = drawing::TableKind::Custom;
        drawing::Table made{0, kind, drawing::TablePlace(sheet, kind), 0, {}, {}};
        made.cells = std::move(cells);
        shown_ = drawing::AddTable(drawing, sheet, std::move(made));
    } else {
        drawing::FindTable(sheet, id_)->cells = std::move(cells);
    }
}

void DrawingTableCommands::EditCustomTable(int id) {
    workspace_.GoToSheet();
    workspace_.drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    TableEditing(*this, id).Run();
}

} // namespace spark3d::ui::desktop
