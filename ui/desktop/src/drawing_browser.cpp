// The browser beside a drawing: its sheets, with their border, title block, views and tables.

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "spark3d/ui/desktop/cad_icons.hpp"
#include "drawing_canvas.hpp"
#include "drawing_file_models.hpp"
#include "parameter_dialog.hpp"
#include "workspace_commands.hpp"

#include <QDir>
#include <QFileInfo>
#include <QMenu>
#include <QShortcut>
#include <QTabBar>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

#include <map>

namespace spark3d::ui::desktop {

using drawing::Sheet;
using drawing::TableKind;
using drawing::View;
using drawing::ViewKind;

namespace {

constexpr int kRoleSheet = Qt::UserRole + 1;
constexpr int kRoleItem = Qt::UserRole + 2; // The ID on the sheet
constexpr int kRoleModel = Qt::UserRole + 3; // The ID of drawing::Source

QString NameOf(const View& view, int number) {
    const QString letter = QString::fromStdString(view.name);
    if (!letter.isEmpty() && (!view.flat.empty() || view.kind == ViewKind::Auxiliary || view.kind == ViewKind::Projected)) {
        return letter;
    }
    if (!view.flat.empty()) {
        return DesktopWorkspace::tr("View %1: Flat Pattern").arg(number);
    }
    switch (view.kind) {
    case ViewKind::Section: return DesktopWorkspace::tr("View %1: Section %2").arg(number).arg(letter);
    case ViewKind::Detail: return DesktopWorkspace::tr("View %1: Detail %2").arg(number).arg(letter);
    case ViewKind::Auxiliary: return DesktopWorkspace::tr("View %1: Auxiliary").arg(number);
    case ViewKind::Projected: return view.pictorial ? DesktopWorkspace::tr("View %1: Isometric").arg(number) : DesktopWorkspace::tr("View %1: Projected").arg(number);
    case ViewKind::Draft: return letter.isEmpty() ? DesktopWorkspace::tr("View %1: Draft").arg(number) : letter;
    case ViewKind::Base: break;
    }
    return letter.isEmpty() ? DesktopWorkspace::tr("View %1: Base").arg(number) : letter;
}

QString IconOf(const View& view) {
    if (!view.flat.empty()) {
        return QStringLiteral("flat-pattern-view");
    }
    switch (view.kind) {
    case ViewKind::Section: return QStringLiteral("drawing-section");
    case ViewKind::Detail: return QStringLiteral("detail-view");
    case ViewKind::Auxiliary: return QStringLiteral("auxiliary-view");
    case ViewKind::Projected: return QStringLiteral("projected-view");
    case ViewKind::Draft: return QStringLiteral("draft-view");
    case ViewKind::Base: break;
    }
    return QStringLiteral("base-views");
}

QString NameOf(TableKind kind) {
    switch (kind) {
    case TableKind::Parts: return DesktopWorkspace::tr("Parts List");
    case TableKind::Holes: return DesktopWorkspace::tr("Hole Table");
    case TableKind::Revisions: return DesktopWorkspace::tr("Revision Table");
    case TableKind::Bends: return DesktopWorkspace::tr("Bend Table");
    case TableKind::Welds: return DesktopWorkspace::tr("Weld Table");
    case TableKind::Cuts:
        return DesktopWorkspace::tr("Cut List");
    case TableKind::Harness: return DesktopWorkspace::tr("Harness");
    case TableKind::HarnessWires: return DesktopWorkspace::tr("Wire List");
    case TableKind::HarnessPins: return DesktopWorkspace::tr("Connector List");
    default: return DesktopWorkspace::tr("Table");
    }
}

} // namespace

void DesktopWorkspace::BuildDrawingBrowser(QWidget* pane) {
    drawingBrowser_ = new QTreeWidget(pane);
    drawingBrowser_->setObjectName(QStringLiteral("drawingBrowser"));
    drawingBrowser_->setMinimumWidth(220);
    drawingBrowser_->setHeaderHidden(true);
    drawingBrowser_->setIndentation(16);
    drawingBrowser_->setIconSize(QSize(16, 16));
    drawingBrowser_->setExpandsOnDoubleClick(false); // A double click opens the panel of the item.
    drawingBrowser_->setContextMenuPolicy(Qt::CustomContextMenu);
    drawingBrowser_->hide();
    connect(drawingBrowser_, &QTreeWidget::customContextMenuRequested, this, &DesktopWorkspace::ShowDrawingBrowserMenu);
    // The tree must not be rebuilt while it handles a click, so what changes the drawing comes after it.
    connect(drawingBrowser_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) {
        const int id = item->data(0, kRoleItem).toInt();
        const QVariant sheet = item->data(0, kRoleSheet);
        if (sheet.isValid() && id != 0 && !ParameterDialog::Current()) {
            QMetaObject::invokeMethod(this, [this, id, index = sheet.toInt()]() {
                sheetTabs_->setCurrentIndex(index);
                drawingCanvas_->SelectItem(id);
            }, Qt::QueuedConnection);
        }
    });
    auto* remove = new QShortcut(QKeySequence(Qt::Key_Delete), drawingBrowser_);
    remove->setContext(Qt::WidgetWithChildrenShortcut);
    connect(remove, &QShortcut::activated, this, [this]() { drawingCanvas_->DeleteSelected(); });
    connect(drawingBrowser_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        const int id = item->data(0, kRoleItem).toInt();
        const QVariant sheet = item->data(0, kRoleSheet);
        if (!sheet.isValid()) {
            return;
        }
        QMetaObject::invokeMethod(this, [this, id, index = sheet.toInt()]() {
            sheetTabs_->setCurrentIndex(index);
            if (id != 0) {
                commands_->items.OnEditDrawingItem(id);
            }
        }, Qt::QueuedConnection);
    });
}

void DesktopWorkspace::RefreshDrawingBrowser() {
    std::map<int, bool> wasOpen; // By the ID of the sheet, so that a deleted one leaves the others alone
    for (QTreeWidgetItemIterator it(drawingBrowser_); *it; ++it) {
        if (const int id = (*it)->data(0, Qt::UserRole).toInt(); id != 0) {
            wasOpen[id] = (*it)->isExpanded();
        }
    }
    const QSignalBlocker quiet(drawingBrowser_);
    drawingBrowser_->clear();
    const auto add = [](QTreeWidgetItem* parent, const QString& text, const QString& icon) {
        auto* item = new QTreeWidgetItem(parent, {text});
        item->setIcon(0, MakeCadIcon(icon, 16));
        return item;
    };
    auto* root = new QTreeWidgetItem(drawingBrowser_, {documentName_});
    root->setIcon(0, MakeCadIcon(QStringLiteral("new-drawing"), 16));
    const auto& sheets = drawing_.Get().sheets;
    for (int i = 0; i < static_cast<int>(sheets.size()); ++i) {
        const Sheet& sheet = sheets[static_cast<std::size_t>(i)];
        const bool isShown = i == drawingCanvas_->SheetIndex();
        const auto within = [&](QTreeWidgetItem* parent, const QString& text, const QString& icon, int id) {
            auto* item = add(parent, text, icon);
            item->setData(0, kRoleSheet, i);
            item->setData(0, kRoleItem, id);
            if (!isShown) {
                item->setForeground(0, palette().brush(QPalette::Disabled, QPalette::Text));
            }
            return item;
        };
        auto* row = within(root, sheet.isPrinted ? QString::fromStdString(sheet.name) : tr("%1 (not printed)").arg(QString::fromStdString(sheet.name)), QStringLiteral("new-sheet"), 0);
        row->setData(0, Qt::UserRole, sheet.id);
        if (isShown) {
            QFont bold = drawingBrowser_->font();
            bold.setBold(true);
            row->setFont(0, bold);
        }
        within(row, sheet.block ? tr("My Title Block") : drawing_.Get().standard == drawing::DimensionStandard::Asme ? tr("ASME Title Block") : tr("ISO Title Block"),
               QStringLiteral("title-block"), 0);
        std::map<int, QTreeWidgetItem*> rows; // A view stands below the one that it comes from.
        int number = 0;
        for (const View& view : sheet.views) {
            const auto parent = rows.find(view.parent);
            rows[view.id] = within(parent == rows.end() ? row : parent->second, NameOf(view, ++number), IconOf(view), view.id);
        }
        for (const auto& table : sheet.tables) {
            within(row, NameOf(table.kind), QStringLiteral("custom-table"), table.id);
        }
        for (const auto& [id, view] : rows) {
            view->setExpanded(true);
        }
        const auto known = wasOpen.find(sheet.id);
        row->setExpanded(known == wasOpen.end() ? isShown : known->second);
    }
    root->setExpanded(true);
    if (drawingFile_ && !drawing_.Get().sources.empty()) {
        auto* models = add(root, tr("Models"), QStringLiteral("folder"));
        for (const auto& source : drawing_.Get().sources) {
            const QString file = QString::fromStdString(source.file);
            const auto it = drawingFile_->models.find(source.id);
            const bool isLost = it == drawingFile_->models.end() || !it->second.error.isEmpty();
            using Kind = DrawnModel::Kind;
            const Kind kind = isLost ? Kind::Part : it->second.kind;
            auto* row = add(models, QFileInfo(file).completeBaseName(),
                            kind == Kind::Presentation ? QStringLiteral("new-presentation") : kind == Kind::Assembly ? QStringLiteral("assembly") : QStringLiteral("part"));
            row->setData(0, kRoleModel, source.id);
            row->setToolTip(0, isLost && it != drawingFile_->models.end() ? it->second.error : QDir::toNativeSeparators(file));
            if (isLost) {
                row->setText(0, tr("%1 (missing)").arg(row->text(0)));
                row->setForeground(0, QColor(200, 60, 50));
            }
        }
        models->setExpanded(true);
    }
    MarkInDrawingBrowser();
}

void DesktopWorkspace::MarkInDrawingBrowser() {
    const QSignalBlocker quiet(drawingBrowser_);
    const int selected = drawingCanvas_->Selected();
    for (QTreeWidgetItemIterator it(drawingBrowser_); *it; ++it) {
        if (selected != 0 && (*it)->data(0, kRoleItem).toInt() == selected) {
            drawingBrowser_->setCurrentItem(*it);
            return;
        }
    }
    drawingBrowser_->setCurrentItem(nullptr);
}

void DesktopWorkspace::ShowDrawingBrowserMenu(const QPoint& at) {
    const auto* item = drawingBrowser_->itemAt(at);
    const auto run = [this](auto command) {
        return [this, command]() { ParameterDialog::RunCommand(this, command); };
    };
    QMenu menu(drawingBrowser_);
    if (item && item->data(0, kRoleModel).isValid()) {
        const int id = item->data(0, kRoleModel).toInt();
        menu.addAction(tr("Open"), this, run([this, id]() {
                           if (const auto* source = drawing::FindSource(drawing_.Get(), id)) {
                               OpenInTab(QString::fromStdString(source->file));
                           }
                       }));
        const auto* source = drawing::FindSource(drawing_.Get(), id);
        AddLocationAction(menu, source ? QString::fromStdString(source->file) : QString());
        menu.addAction(tr("Replace Model..."), this, run([this, id]() { OnReplaceDrawnModel(id); }));
        menu.addSeparator();
    }
    if (item && item->data(0, kRoleSheet).isValid()) {
        const int index = item->data(0, kRoleSheet).toInt();
        const int id = item->data(0, kRoleItem).toInt();
        if (id != 0) {
            menu.addAction(tr("Edit..."), this, [this, index, id]() {
                sheetTabs_->setCurrentIndex(index);
                commands_->items.OnEditDrawingItem(id);
            });
            menu.addAction(tr("Delete"), this, [this, index, id]() {
                sheetTabs_->setCurrentIndex(index);
                drawingCanvas_->SelectItem(id);
                drawingCanvas_->DeleteSelected();
            });
        } else {
            menu.addAction(tr("Activate"), this, [this, index]() { sheetTabs_->setCurrentIndex(index); })->setEnabled(index != drawingCanvas_->SheetIndex());
            menu.addAction(tr("Edit Sheet..."), this, run([this, index]() {
                               sheetTabs_->setCurrentIndex(index);
                               commands_->sheets.OnEditSheet();
                           }));
            menu.addAction(tr("Delete Sheet"), this, run([this, index]() {
                               sheetTabs_->setCurrentIndex(index);
                               commands_->sheets.OnDeleteSheet();
                           }))
                ->setEnabled(drawing_.Get().sheets.size() > 1);
        }
        menu.addSeparator();
    }
    menu.addAction(tr("New Sheet"), this, run([this]() { commands_->sheets.OnNewSheet(); }));
    menu.exec(drawingBrowser_->viewport()->mapToGlobal(at));
}

} // namespace spark3d::ui::desktop
