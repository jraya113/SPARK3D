// The bill of materials of the document.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "material_catalog.hpp"
#include "part_number.hpp"
#include "picked_file.hpp"
#include "spark3d/document/bill_of_materials.hpp"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSaveFile>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <functional>

namespace spark3d::ui::desktop {

namespace {

using document::BomLine;

QString Quoted(QString text) {
    return QLatin1Char('"') + text.replace(QLatin1Char('"'), QStringLiteral("\"\"")) + QLatin1Char('"');
}

/// The rows as they are shown, without the levels: the item number tells them.
QByteArray AsCsv(const QTreeWidget& tree) {
    QStringList lines;
    const auto line = [&](const std::function<QString(int)>& text) {
        QStringList cells;
        for (int c = 0; c < tree.columnCount(); ++c) {
            cells << Quoted(text(c));
        }
        lines << cells.join(QLatin1Char(','));
    };
    line([&](int c) { return tree.headerItem()->text(c); });
    const std::function<void(const QTreeWidgetItem*)> add = [&](const QTreeWidgetItem* item) {
        line([&](int c) { return item->text(c); });
        for (int i = 0; i < item->childCount(); ++i) {
            add(item->child(i));
        }
    };
    for (int i = 0; i < tree.topLevelItemCount(); ++i) {
        add(tree.topLevelItem(i));
    }
    // Excel only reads UTF-8 when the file starts with this mark.
    return "\xEF\xBB\xBF" + lines.join(QStringLiteral("\r\n")).toUtf8() + "\r\n";
}

} // namespace

std::vector<BomLine> DesktopWorkspace::PartLines() const {
    const auto& plain = *materials::Find("Generic");
    return document::BillOfMaterials(
        session_, activeMaterial_.name, plain.name, [&](const std::string& name, const document::ComponentPart* part) {
            if (!part) {
                return MaterialNamed(name).density;
            }
            const auto material = MaterialOf(part->properties, name); // Can be one that only the file of the part has
            return material ? material->density : plain.density;
        });
}

QString DesktopWorkspace::PartNumberOf(const BomLine& line) {
    if (!line.partNumber.empty()) {
        return QString::fromStdString(line.partNumber);
    }
    return QString::fromStdString(line.file.empty() ? PartNumber(line.bodies.front()) : line.name);
}

QString DesktopWorkspace::PartNameOf(const BomLine& line) {
    const QString name = QString::fromStdString(line.name);
    return line.mirrored ? tr("%1 (opposite hand)").arg(name) : name;
}

void DesktopWorkspace::OnShowBom() {
    QDialog dialog(this);
    dialog.setObjectName(QStringLiteral("bomDialog"));
    dialog.setWindowTitle(tr("Bill of Materials"));
    dialog.resize(760, 380);
    auto* column = new QVBoxLayout(&dialog);
    auto* view = new QComboBox(&dialog);
    view->setObjectName(QStringLiteral("bomView"));
    view->addItems({tr("Structured"), tr("Parts only")});
    view->setToolTip(tr("Structured shows assemblies with their parts. Parts only counts every single part"));
    column->addWidget(view, 0, Qt::AlignLeft);
    auto* tree = new QTreeWidget(&dialog);
    tree->setObjectName(QStringLiteral("bomTable"));
    tree->setHeaderLabels({tr("Item"), tr("Quantity"), tr("Part Number"), tr("Name"), tr("Material"),
                           tr("Volume (%1³)").arg(QLatin1String(document::SymbolOf(Unit()))), tr("Mass (kg)"), tr("Total Mass (kg)")});
    tree->setAlternatingRowColors(true);
    column->addWidget(tree);

    const auto lines = PartLines();
    const double volume = std::pow(document::MillimetersIn(Unit()), 3.0);
    const std::function<void(QTreeWidgetItem*, const std::vector<BomLine>&, const QString&)> fill =
        [&](QTreeWidgetItem* parent, const std::vector<BomLine>& level, const QString& prefix) {
            int number = 0;
            for (const auto& line : level) {
                const QString item = prefix + QString::number(++number);
                const QStringList cells{item,
                                        QString::number(line.count),
                                        PartNumberOf(line),
                                        PartNameOf(line),
                                        QString::fromStdString(line.material),
                                        QString::number(line.volume / volume, 'f', volume > 1.0 ? 3 : 1),
                                        QString::number(line.massKg, 'f', 4),
                                        QString::number(line.count * line.massKg, 'f', 4)};
                auto* row = parent ? new QTreeWidgetItem(parent, cells) : new QTreeWidgetItem(tree, cells);
                for (const int c : {1, 5, 6, 7}) {
                    row->setTextAlignment(c, Qt::AlignRight | Qt::AlignVCenter);
                }
                fill(row, line.children, item + QLatin1Char('.'));
            }
        };
    const auto show = [&]() {
        tree->clear();
        fill(nullptr, view->currentIndex() == 0 ? lines : document::PartsOnly(lines), {});
        tree->expandAll();
        for (int c = 0; c < tree->columnCount(); ++c) {
            tree->resizeColumnToContents(c);
        }
    };
    connect(view, &QComboBox::currentIndexChanged, &dialog, show);
    show();

    auto* total = new QLabel(tr("Total mass: %1 kg").arg(document::TotalMassKg(lines), 0, 'f', 4), &dialog);
    total->setObjectName(QStringLiteral("bomTotal"));
    column->addWidget(total);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* save = buttons->addButton(tr("Export CSV..."), QDialogButtonBox::ActionRole);
    save->setObjectName(QStringLiteral("bomExport"));
    connect(save, &QPushButton::clicked, &dialog, [&]() {
        const QString file = QFileDialog::getSaveFileName(&dialog, tr("Export Bill of Materials"),
                                                          documentName_ + QStringLiteral(" parts.csv"), tr("CSV Files (*.csv)"));
        if (file.isEmpty()) {
            return;
        }
        QSaveFile out(file);
        // A tablet lets the app write to the picked file only, not beside it.
        out.setDirectWriteFallback(!kCoreCanOpenPickedFiles);
        const QByteArray text = AsCsv(*tree);
        if (out.open(QIODevice::WriteOnly) && out.write(text) == text.size() && out.commit()) {
            emit StatusMessage(tr("Exported %1").arg(file));
        } else {
            Refuse(tr("%1 was not written. %2").arg(file, out.errorString()));
        }
    });
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    column->addWidget(buttons);
    dialog.exec();
}

} // namespace spark3d::ui::desktop
