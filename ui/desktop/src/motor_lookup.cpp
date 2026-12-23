#include "motor_lookup.hpp"

#include "rocket_lists.hpp"
#include "spark3d/services/motors/thrustcurve.hpp"

#include <QCoreApplication>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace spark3d::ui::desktop {

using services::motors::ListedMotor;
using services::motors::ThrustCurveClient;

namespace {

QString Tr(const char* text) {
    return QCoreApplication::translate("MotorLookup", text);
}

} // namespace

std::optional<rocketry::Motor> LookUpMotor(QWidget* parent, double largest, const QUrl& address) {
    QDialog dialog(parent);
    dialog.setObjectName(QStringLiteral("motorLookup"));
    dialog.setWindowTitle(Tr("Look Up Motor"));
    dialog.resize(940, 520);
    auto* column = new QVBoxLayout(&dialog);
    auto* line = new QHBoxLayout;
    auto* text = new QLineEdit(&dialog);
    text->setObjectName(QStringLiteral("lookupText"));
    text->setPlaceholderText(Tr("A motor such as C6 or a class such as H, and the maker if you like"));
    text->setClearButtonEnabled(true);
    auto* search = new QPushButton(Tr("Search"), &dialog);
    search->setObjectName(QStringLiteral("lookupSearch"));
    search->setDefault(true);
    line->addWidget(text);
    line->addWidget(search);
    column->addLayout(line);
    auto* list = new QTreeWidget(&dialog);
    list->setObjectName(QStringLiteral("lookupRows"));
    list->setHeaderLabels({Tr("Maker"), Tr("Motor"), Tr("Class"), Tr("Diameter (mm)"), Tr("Length (mm)"), Tr("Impulse (Ns)"),
                           Tr("Average thrust (N)"), Tr("Burn time (s)"), Tr("Sold")});
    list->setRootIsDecorated(false);
    list->setUniformRowHeights(true);
    column->addWidget(list);
    auto* note = new QLabel(Tr("The search goes to ThrustCurve.org. Only what you type here is sent."), &dialog);
    note->setObjectName(QStringLiteral("lookupNote"));
    note->setWordWrap(true);
    column->addWidget(note);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    auto* ok = buttons->button(QDialogButtonBox::Ok);
    ok->setAutoDefault(false);
    ok->setEnabled(false);
    column->addWidget(buttons);

    ThrustCurveClient client = address.isEmpty() ? ThrustCurveClient() : ThrustCurveClient(address);
    std::vector<ListedMotor> motors;
    std::optional<rocketry::Motor> chosen;

    const auto find = [&] {
        const auto query = services::motors::ReadQuery(text->text().toStdString());
        if (!query) {
            note->setText(Tr("Type a motor such as C6 or a class such as H."));
            return;
        }
        note->setText(Tr("Searching..."));
        list->clear();
        motors.clear();
        client.Search(*query, [&](services::motors::MotorList found) {
            if (!found.error.empty()) {
                note->setText(QString::fromStdString(found.error));
                return;
            }
            int tooThick = 0;
            QList<QTreeWidgetItem*> rows;
            for (auto& listed : found.motors) {
                const auto& m = listed.motor;
                if (largest > 0.0 && m.diameter > largest) {
                    ++tooThick;
                    continue;
                }
                auto* row = NewRow({QString::fromStdString(m.manufacturer), QString::fromStdString(m.name),
                                    QString::fromStdString(listed.impulseClass), QString::number(1000.0 * m.diameter, 'f', 1),
                                    QString::number(1000.0 * m.length, 'f', 1), QString::number(listed.impulse, 'f', 1),
                                    QString::number(listed.averageThrust, 'f', 1), QString::number(listed.burnTime, 'f', 1),
                                    listed.isSold ? Tr("Yes") : Tr("No longer")});
                row->setData(0, Qt::UserRole, static_cast<qulonglong>(motors.size()));
                rows << row;
                motors.push_back(std::move(listed));
            }
            list->addTopLevelItems(rows);
            for (int i = 0; i < list->columnCount(); ++i) {
                list->resizeColumnToContents(i);
            }
            QString result = rows.isEmpty() ? Tr("No motor was found.") : Tr("%1 motors found.").arg(rows.size());
            if (tooThick > 0) {
                result += QLatin1Char(' ') + Tr("Too thick for this rocket: %1 more.").arg(tooThick);
            }
            note->setText(result);
        });
    };
    const auto take = [&] {
        const auto selected = list->selectedItems();
        if (selected.isEmpty()) {
            return;
        }
        ok->setEnabled(false);
        note->setText(Tr("Downloading the thrust of the motor..."));
        client.Download(motors[static_cast<std::size_t>(selected.front()->data(0, Qt::UserRole).toULongLong())],
                        [&](services::motors::FoundMotor found) {
                            if (found.motor) {
                                chosen = std::move(found.motor);
                                dialog.accept();
                                return;
                            }
                            note->setText(QString::fromStdString(found.error));
                            ok->setEnabled(!list->selectedItems().isEmpty());
                        });
    };
    QObject::connect(search, &QPushButton::clicked, &dialog, find);
    QObject::connect(list, &QTreeWidget::itemSelectionChanged, &dialog,
                     [&] { ok->setEnabled(!list->selectedItems().isEmpty()); });
    QObject::connect(list, &QTreeWidget::itemDoubleClicked, &dialog, take);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, take);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    list->header()->setSortIndicator(-1, Qt::AscendingOrder);
    list->setSortingEnabled(true);
    text->setFocus();
    return dialog.exec() == QDialog::Accepted ? chosen : std::nullopt;
}

} // namespace spark3d::ui::desktop
