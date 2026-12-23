#include "rocket_lists.hpp"

#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

// Q_INIT_RESOURCE declares a global symbol, so it must be expanded outside every namespace.
static void InitRocketData() {
    Q_INIT_RESOURCE(rocket_data);
}

namespace spark3d::ui::desktop {

using rocketry::CatalogKind;
using rocketry::CatalogPart;
using rocketry::Motor;

namespace {

QString Tr(const char* text) {
    return QCoreApplication::translate("RocketLists", text);
}

std::string DataFile(const char* name) {
    InitRocketData();
    QFile file(QStringLiteral(":/spark3d/rocketry/%1").arg(QLatin1String(name)));
    return file.open(QIODevice::ReadOnly) ? file.readAll().toStdString() : std::string();
}

/// Sorts numbers by value, and all else as text.
class Row final : public QTreeWidgetItem {
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    bool operator<(const QTreeWidgetItem& other) const override {
        const int column = treeWidget() ? treeWidget()->sortColumn() : 0;
        bool isNumber = false;
        bool isOtherNumber = false;
        const double mine = text(column).toDouble(&isNumber);
        const double theirs = other.text(column).toDouble(&isOtherNumber);
        return isNumber && isOtherNumber ? mine < theirs : text(column).localeAwareCompare(other.text(column)) < 0;
    }
};

QString Mm(double meters) {
    return QString::number(1000.0 * meters, 'f', 1);
}

QString Text(const std::string& text) {
    return QString::fromStdString(text);
}

} // namespace

QString MotorClass(const Motor& motor) {
    static const QRegularExpression kNamed(QStringLiteral("^((?:1/[248])?[A-O])[0-9]"));
    const auto named = kNamed.match(Text(motor.name));
    // A tested motor may give slightly more than its class allows, and keeps the class it is sold as.
    return named.hasMatch() ? named.captured(1) : Text(motor.ImpulseClass());
}

const std::vector<Motor>& ReadyMotors() {
    static const auto kMotors = rocketry::ReadRaspMotors(DataFile("motors.eng")).motors;
    return kMotors;
}

const std::vector<CatalogPart>& ReadyParts() {
    static const auto kParts = rocketry::ReadPartsCatalog(DataFile("rocket_parts.csv")).parts;
    return kParts;
}

QTreeWidgetItem* NewRow(const QStringList& cells) {
    return new Row(cells);
}

std::optional<std::size_t> ChooseRow(QWidget* parent, const QString& title, const QStringList& columns,
                                     const std::vector<ListRow>& rows, const QString& note) {
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("readyList"));
    dialog.setWindowTitle(title);
    dialog.resize(820, 520);
    auto* column = new QVBoxLayout(&dialog);
    auto* search = new QLineEdit(&dialog);
    search->setObjectName(QStringLiteral("readySearch"));
    search->setPlaceholderText(Tr("Search"));
    search->setClearButtonEnabled(true);
    column->addWidget(search);
    auto* list = new QTreeWidget(&dialog);
    list->setObjectName(QStringLiteral("readyRows"));
    list->setHeaderLabels(columns);
    list->setRootIsDecorated(false);
    list->setUniformRowHeights(true);
    list->setAlternatingRowColors(false);
    QList<QTreeWidgetItem*> items;
    for (const auto& row : rows) {
        auto* item = NewRow(row.cells);
        item->setData(0, Qt::UserRole, static_cast<qulonglong>(row.index));
        items << item;
    }
    list->addTopLevelItems(items);
    for (int i = 0; i < columns.size(); ++i) {
        list->resizeColumnToContents(i);
        list->setColumnWidth(i, std::min(list->columnWidth(i), 380));
    }
    list->header()->setSortIndicator(-1, Qt::AscendingOrder); // As listed, until a column is clicked
    list->setSortingEnabled(true);
    column->addWidget(list);
    auto* text = new QLabel(note, &dialog);
    text->setWordWrap(true);
    column->addWidget(text);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    auto* ok = buttons->button(QDialogButtonBox::Ok);
    ok->setEnabled(false);
    column->addWidget(buttons);

    QObject::connect(search, &QLineEdit::textChanged, &dialog, [list](const QString& typed) {
        const QStringList words = typed.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        for (int i = 0; i < list->topLevelItemCount(); ++i) {
            auto* item = list->topLevelItem(i);
            QString line;
            for (int c = 0; c < item->columnCount(); ++c) {
                line += item->text(c) + QLatin1Char('\n');
            }
            const bool hidden = !std::ranges::all_of(
                words, [&](const QString& word) { return line.contains(word, Qt::CaseInsensitive); });
            item->setHidden(hidden);
            if (hidden) {
                item->setSelected(false); // OK must not take a row that nobody sees.
            }
        }
    });
    QObject::connect(list, &QTreeWidget::itemSelectionChanged, ok,
                     [list, ok]() { ok->setEnabled(!list->selectedItems().isEmpty()); });
    QObject::connect(list, &QTreeWidget::itemDoubleClicked, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    search->setFocus();
    if (dialog.exec() != QDialog::Accepted || list->selectedItems().isEmpty()) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(list->selectedItems().front()->data(0, Qt::UserRole).toULongLong());
}

const Motor* ChooseReadyMotor(QWidget* parent, double largest) {
    const auto& motors = ReadyMotors();
    std::vector<ListRow> rows;
    for (std::size_t i = 0; i < motors.size(); ++i) {
        const Motor& m = motors[i];
        if (largest > 0.0 && m.diameter > largest) {
            continue;
        }
        rows.push_back({i, {Text(m.manufacturer), Text(m.name), MotorClass(m), Mm(m.diameter), Mm(m.length),
                            QString::number(m.TotalImpulse(), 'f', 1), QString::number(m.AverageThrust(), 'f', 1),
                            QString::number(m.BurnTime(), 'f', 1)}});
    }
    const QString fits = largest > 0.0 ? Tr("Only motors that fit the rocket are listed. ") : QString();
    const auto chosen = ChooseRow(
        parent, Tr("Choose Motor"),
        {Tr("Maker"), Tr("Motor"), Tr("Class"), Tr("Diameter (mm)"), Tr("Length (mm)"), Tr("Impulse (Ns)"),
         Tr("Average thrust (N)"), Tr("Burn time (s)")},
        rows, fits + Tr("Data from ThrustCurve.org. Some of these motors are no longer sold."));
    return chosen ? &motors[*chosen] : nullptr;
}

const CatalogPart* ChooseReadyPart(QWidget* parent, CatalogKind kind) {
    const auto& parts = ReadyParts();
    QStringList columns{Tr("Maker"), Tr("Number"), Tr("Description")};
    if (kind == CatalogKind::Transition) {
        columns << Tr("Front (mm)") << Tr("Back (mm)");
    } else {
        columns << Tr("Diameter (mm)");
    }
    columns << (kind == CatalogKind::Parachute ? Tr("Weight (g)") : Tr("Length (mm)"));
    std::vector<ListRow> rows;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        const CatalogPart& p = parts[i];
        if (p.kind != kind) {
            continue;
        }
        QStringList cells{Text(p.maker), Text(p.number), Text(p.description)};
        if (kind == CatalogKind::Transition || kind == CatalogKind::Parachute) {
            cells << Mm(p.foreDiameter);
        }
        if (kind != CatalogKind::Parachute) {
            cells << Mm(p.aftDiameter);
        }
        cells << (kind == CatalogKind::Parachute ? QString::number(1000.0 * p.mass, 'f', 1) : Mm(p.length));
        rows.push_back({i, cells});
    }
    const auto chosen = ChooseRow(parent, Tr("Choose Ready Part"), columns, rows,
                                  Tr("Data from the OpenRocket parts database. Some of these parts are no longer sold."));
    return chosen ? &parts[*chosen] : nullptr;
}

} // namespace spark3d::ui::desktop
