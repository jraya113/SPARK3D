// Symbols of the user's own, balloons, magnetic lines, and what the lists on a sheet show
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "drawing_canvas.hpp"
#include "drawing_panel.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "spark3d/document/configuration_table.hpp"
#include "spark3d/document/project_properties.hpp"
#include "spark3d/drawing/template.hpp"
#include "value_box.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>

#include <algorithm>
#include <memory>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace spark3d::ui::desktop {

using drawing::Drawing;
using drawing::Sheet;

namespace {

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

bool IsUsed(const Drawing& drawing, int symbol) {
    return std::any_of(drawing.sheets.begin(), drawing.sheets.end(), [&](const Sheet& sheet) {
        return std::any_of(sheet.symbols.begin(), sheet.symbols.end(), [&](const drawing::Symbol& each) {
            const auto* own = std::get_if<drawing::OwnSign>(&each.sign);
            return own && own->symbol == symbol;
        });
    });
}

} // namespace

std::string DesktopWorkspace::MassText(double kilograms) {
    return kilograms <= 0.0 ? std::string() : kilograms < 1.0 ? drawing::NumberText(1000.0 * kilograms, 1) + " g"
                                                              : drawing::NumberText(kilograms, 3) + " kg";
}

std::vector<std::vector<std::string>> DesktopWorkspace::VersionRows() const {
    const auto table = session_.Configurations();
    if (table.rows.empty()) {
        return {};
    }
    const auto features = session_.ListFeatures();
    std::vector<std::vector<std::string>> rows{{"SIZE"}};
    auto& headings = rows.front();
    headings.insert(headings.end(), table.parameters.begin(), table.parameters.end());
    for (const auto& id : table.features) {
        const auto feature = std::find_if(features.begin(), features.end(), [&](const auto& each) { return each.id == id; });
        headings.push_back(feature == features.end() || feature->name.empty() ? id : feature->name);
    }
    for (const auto& property : table.properties) {
        headings.push_back(property == document::kMaterialColumn ? "MATERIAL" : property == document::kAppearanceColumn ? "APPEARANCE" : property);
    }
    for (const auto& version : table.rows) {
        auto& row = rows.emplace_back(std::vector<std::string>{version.name});
        for (const auto& name : table.parameters) {
            const auto value = version.parameters.find(name);
            row.push_back(value == version.parameters.end() ? std::string("-") : value->second);
        }
        for (const auto& id : table.features) {
            const auto isOff = version.suppressed.find(id);
            row.push_back(isOff != version.suppressed.end() && isOff->second ? "NO" : "YES");
        }
        for (const auto& name : table.properties) {
            const auto value = version.properties.find(name);
            row.push_back(value == version.properties.end() || value->second.empty() ? std::string("-") : value->second);
        }
    }
    return rows;
}

void DesktopWorkspace::OnVersionsTable() {
    GoToSheet();
    const auto& info = drawingCanvas_->Info();
    const auto source = info.sources.find(DrawnIdInUse());
    if (source == info.sources.end() ? info.versions.empty() : source->second.versions.empty()) {
        Refuse(tr("This part has only one size. Give it more with Table of Sizes in the Manage tab first."));
        return;
    }
    AddModelTable(drawing::TableKind::Versions, tr("Table of Sizes"));
}

void DesktopWorkspace::EditPartsList(int id) {
    const auto& table = *drawing::FindTable(drawingCanvas_->CurrentSheet(), id);
    const auto shown = table.columns.empty() ? drawing::UsualColumns() : table.columns;
    ParameterDialog panel(tr("Parts List"), this);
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
    const auto& info = drawingCanvas_->Info();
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
    RunDrawingPanel(panel, tr("Parts List"), [&](Drawing&, Sheet& sheet) {
        auto chosen = columns();
        drawing::FindTable(sheet, id)->columns = chosen == drawing::UsualColumns() ? std::vector<drawing::TableColumn>{} : std::move(chosen);
    });
}

void DesktopWorkspace::EditBalloon(drawing::Symbol symbol) {
    ParameterDialog panel(tr("Balloon"), this);
    auto* shape = panel.AddChoice(QStringLiteral("shape"), tr("Shape:"), {tr("Circle"), tr("Circle with the quantity"), tr("Hexagon"), tr("Square"), tr("Only a line")});
    shape->setCurrentIndex(static_cast<int>(std::get<drawing::Balloon>(symbol.sign).shape));
    auto* all = panel.AddCheck(QStringLiteral("all"), tr("All balloons of this drawing, and new ones"), false);
    panel.AddNote(QStringLiteral("note"))->setText(tr("The number comes from the parts list. Drag the balloon or its arrow to move it."));
    const auto chosen = [&]() { return static_cast<drawing::BalloonShape>(std::max(0, shape->currentIndex())); };
    const bool accepted = RunDrawingPanel(panel, tr("Balloon"), [&](Drawing& drawing, Sheet& sheet) {
        if (!all->isChecked()) {
            std::get<drawing::Balloon>(drawing::FindSymbol(sheet, symbol.id)->sign).shape = chosen();
            return;
        }
        for (auto& each : drawing.sheets) {
            for (auto& other : each.symbols) {
                if (auto* balloon = std::get_if<drawing::Balloon>(&other.sign)) {
                    balloon->shape = chosen();
                }
            }
        }
    });
    if (accepted && all->isChecked()) {
        drawingCanvas_->SetBalloonShape(chosen());
    }
}

void DesktopWorkspace::EditMagneticLine(int id) {
    ParameterDialog panel(tr("Magnetic Line"), this);
    auto* even = panel.AddCheck(QStringLiteral("even"), tr("Even distances"), drawing::FindMagnet(drawingCanvas_->CurrentSheet(), id)->isEven);
    panel.AddNote(QStringLiteral("note"))->setText(tr("Drag a note, a balloon or a symbol onto the line, and it sticks. The line is only on the screen, not on paper."));
    RunDrawingPanel(panel, tr("Magnetic Line"), [&](Drawing&, Sheet& sheet) {
        drawing::FindMagnet(sheet, id)->isEven = even->isChecked();
        drawing::PutOnMagnets(sheet);
    });
}

// --- Symbols of the user's own ---

void DesktopWorkspace::OnOwnSymbol() {
    GoToSheet();
    drawingCanvas_->SetTool(DrawingCanvas::Tool::Select);
    const auto symbols = drawing_.Get().symbols;
    ParameterDialog panel(tr("My Symbols"), this);
    QStringList names;
    for (const auto& symbol : symbols) {
        names << QString::fromStdString(symbol.name);
    }
    const int fromSheet = static_cast<int>(names.size());
    names << tr("New, from what is drawn on this sheet") << tr("New, from a DXF file");
    auto* which = panel.AddChoice(QStringLiteral("symbol"), tr("Symbol:"), names);
    auto* remove = panel.AddCheck(QStringLiteral("remove"), tr("Delete this symbol from the drawing"), false);
    auto* note = panel.AddNote(QStringLiteral("note"));
    note->setTextFormat(Qt::PlainText);
    const auto explain = [&]() {
        const int now = which->currentIndex();
        panel.SetShown(remove, now < fromSheet);
        note->setText(now < fromSheet    ? tr("Press OK, and click where the symbol goes.")
                      : now == fromSheet ? tr("Draw the symbol with Line, Rectangle, Circle, Arc and Text first. Then press OK, and draw a frame around it. A text in angle brackets, "
                                              "such as <PART>, asks for its value each time.")
                                         : tr("Uses the lines, circles, arcs and texts of the file. A text in angle brackets, such as <PART>, asks for its value each time."));
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, explain);
    explain();
    panel.SetCheck([&]() {
        const int now = which->currentIndex();
        return now < fromSheet && remove->isChecked() && IsUsed(drawing_.Get(), symbols[static_cast<std::size_t>(now)].id)
                   ? tr("This symbol is still on a sheet. Delete it there first.")
                   : QString();
    });
    if (!panel.Run()) {
        return;
    }
    const int now = which->currentIndex();
    if (now < fromSheet) {
        const int id = symbols[static_cast<std::size_t>(now)].id;
        if (remove->isChecked()) {
            drawingCanvas_->Edit(tr("Delete Symbol"), [&](Drawing& drawing, Sheet&) { std::erase_if(drawing.symbols, [&](const auto& each) { return each.id == id; }); });
        } else {
            drawingCanvas_->PlaceOwnSymbol(id);
        }
        return;
    }
    if (now == fromSheet) {
        const auto& sheet = drawingCanvas_->CurrentSheet();
        if (sheet.sketches.empty() && sheet.notes.empty()) {
            Refuse(tr("There is nothing drawn on this sheet. Draw the symbol with Line, Rectangle, Circle, Arc and Text first."));
            return;
        }
        drawingCanvas_->SetTool(DrawingCanvas::Tool::SymbolFrame);
        return;
    }
    const QString file = files::OpenFileName(this, tr("Open Symbol"), QString(), tr("DXF Files (*.dxf)"));
    if (file.isEmpty()) {
        return;
    }
    auto read = drawing::ReadTitleBlockDxf(ToPath(PickedFile(file).ReadablePath()));
    if (!read) {
        Refuse(tr("%1 was not opened. %2").arg(QFileInfo(file).fileName(), QString::fromStdString(read.error)));
        return;
    }
    if (const auto& sheet = drawingCanvas_->CurrentSheet(); read.value.block.width > sheet.width || read.value.block.height > sheet.height) {
        Refuse(tr("The symbol is %1 x %2 mm. That is larger than the sheet.").arg(read.value.block.width, 0, 'f', 0).arg(read.value.block.height, 0, 'f', 0));
        return;
    }
    MakeOwnSymbol(std::move(read.value.block));
}

void DesktopWorkspace::MakeOwnSymbol(std::optional<drawing::OwnTitleBlock> shape) {
    if (!shape) {
        Refuse(tr("There are no lines and no texts inside this frame. They have to lie in it completely, and texts with an arrow do not count."));
        return;
    }
    std::vector<std::string> taken;
    for (const auto& symbol : drawing_.Get().symbols) {
        taken.push_back(symbol.name);
    }
    ParameterDialog panel(tr("New Symbol"), this);
    auto* name = panel.AddText(QStringLiteral("name"), tr("Name:"), QString::fromStdString(drawing::FreeStyleName(taken, tr("Symbol").toStdString())));
    name->selectAll();
    panel.SetCheck([&]() {
        const std::string typed = name->text().trimmed().toStdString();
        return typed.empty() || std::find(taken.begin(), taken.end(), typed) != taken.end() ? tr("Give the symbol a name that no other one has.") : QString();
    });
    if (!panel.Run()) {
        return;
    }
    int added = 0;
    drawingCanvas_->Edit(tr("New Symbol"), [&](Drawing& drawing, Sheet&) { added = drawing::AddOwnSymbol(drawing, name->text().trimmed().toStdString(), std::move(*shape)); });
    drawingCanvas_->PlaceOwnSymbol(added);
}

void DesktopWorkspace::EditOwnSign(drawing::Symbol symbol) {
    auto sign = std::get<drawing::OwnSign>(symbol.sign);
    const auto* own = drawing::FindOwnSymbol(drawing_.Get(), sign.symbol);
    if (!own) {
        Refuse(tr("The drawing no longer has this symbol."));
        return;
    }
    const QString title = QString::fromStdString(own->name);
    ParameterDialog panel(title, this);
    std::vector<std::pair<std::string, QLineEdit*>> values;
    for (const auto& field : drawing::ExtraFields(*own->shape)) {
        const auto known = sign.values.find(field);
        const QString text = QString::fromStdString(field);
        values.emplace_back(field, panel.AddText(QStringLiteral("value_") + text, text + QLatin1Char(':'), known == sign.values.end() ? QString() : QString::fromStdString(known->second)));
    }
    auto* scale = panel.AddNumber(QStringLiteral("scale"), tr("Size:"), QStringLiteral(" x"), sign.scale, 0.01, 100.0);
    auto* angle = panel.AddAngle(QStringLiteral("angle"), tr("Turned by:"), sign.angle, -360.0, 360.0);
    auto* leader = panel.AddCheck(QStringLiteral("leader"), tr("With an arrow"), sign.hasLeader);
    panel.SetShown(leader, symbol.id != 0 && symbol.view != 0); // A new one has what was clicked.
    RunDrawingPanel(panel, title, [&](Drawing& drawing, Sheet& sheet) {
        sign.values.clear();
        for (const auto& [field, line] : values) {
            sign.values[field] = line->text().trimmed().toStdString();
        }
        sign.scale = scale->value();
        sign.angle = angle->value();
        sign.hasLeader = leader->isChecked();
        symbol.sign = sign;
        if (symbol.id == 0) {
            drawingCanvas_->Stick(sheet, drawing::AddSymbol(drawing, sheet, symbol));
        } else {
            *drawing::FindSymbol(sheet, symbol.id) = symbol;
        }
    });
}

} // namespace spark3d::ui::desktop
