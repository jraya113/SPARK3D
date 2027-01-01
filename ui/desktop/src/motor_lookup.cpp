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

#include <optional>

namespace spark3d::ui::desktop {

using services::motors::ListedMotor;
using services::motors::ThrustCurveClient;

namespace {

QString Tr(const char* text) {
    return QCoreApplication::translate("MotorLookup", text);
}

} // namespace

namespace {

/// The window that looks for rocket motors
class MotorSearch {
public:
    MotorSearch(QWidget* parent, double largest, const QUrl& address) : parent_(parent), largest_(largest), address_(address) {}

    std::optional<rocketry::Motor> Run();

private:
    void BuildWindow();
    void Find();
    void Take();

    QWidget* parent_;
    double largest_;
    const QUrl& address_;
    QDialog dialog_{parent_};
    QLineEdit* text_ = nullptr;
    QPushButton* search_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QLabel* note_ = nullptr;
    QDialogButtonBox* buttons_ = nullptr;
    QPushButton* ok_ = nullptr;
    ThrustCurveClient client_{address_.isEmpty() ? ThrustCurveClient() : ThrustCurveClient(address_)};
    std::vector<ListedMotor> motors_;
    std::optional<rocketry::Motor> chosen_;
};

std::optional<rocketry::Motor> MotorSearch::Run() {
    BuildWindow();

    QObject::connect(search_, &QPushButton::clicked, &dialog_, [this]() { Find(); });
    QObject::connect(list_, &QTreeWidget::itemSelectionChanged, &dialog_,
                     [&] { ok_->setEnabled(!list_->selectedItems().isEmpty()); });
    QObject::connect(list_, &QTreeWidget::itemDoubleClicked, &dialog_, [this]() { Take(); });
    QObject::connect(buttons_, &QDialogButtonBox::accepted, &dialog_, [this]() { Take(); });
    QObject::connect(buttons_, &QDialogButtonBox::rejected, &dialog_, &QDialog::reject);
    list_->header()->setSortIndicator(-1, Qt::AscendingOrder);
    list_->setSortingEnabled(true);
    text_->setFocus();
    return dialog_.exec() == QDialog::Accepted ? chosen_ : std::nullopt;
}

void MotorSearch::BuildWindow() {
    dialog_.setObjectName(QStringLiteral("motorLookup"));
    dialog_.setWindowTitle(Tr("Look Up Motor"));
    dialog_.resize(940, 520);
    auto* column = new QVBoxLayout(&dialog_);
    auto* line = new QHBoxLayout;
    text_ = new QLineEdit(&dialog_);
    text_->setObjectName(QStringLiteral("lookupText"));
    text_->setPlaceholderText(Tr("A motor such as C6 or a class such as H, and the maker if you like"));
    text_->setClearButtonEnabled(true);
    search_ = new QPushButton(Tr("Search"), &dialog_);
    search_->setObjectName(QStringLiteral("lookupSearch"));
    search_->setDefault(true);
    line->addWidget(text_);
    line->addWidget(search_);
    column->addLayout(line);
    list_ = new QTreeWidget(&dialog_);
    list_->setObjectName(QStringLiteral("lookupRows"));
    list_->setHeaderLabels({Tr("Maker"), Tr("Motor"), Tr("Class"), Tr("Diameter (mm)"), Tr("Length (mm)"), Tr("Impulse (Ns)"),
                            Tr("Average thrust (N)"), Tr("Burn time (s)"), Tr("Sold")});
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    column->addWidget(list_);
    note_ = new QLabel(Tr("The search goes to ThrustCurve.org. Only what you type here is sent."), &dialog_);
    note_->setObjectName(QStringLiteral("lookupNote"));
    note_->setWordWrap(true);
    column->addWidget(note_);
    buttons_ = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog_);
    ok_ = buttons_->button(QDialogButtonBox::Ok);
    ok_->setAutoDefault(false);
    ok_->setEnabled(false);
    column->addWidget(buttons_);
}

void MotorSearch::Find() {
    const auto query = services::motors::ReadQuery(text_->text().toStdString());
    if (!query) {
        note_->setText(Tr("Type a motor such as C6 or a class such as H."));
        return;
    }
    note_->setText(Tr("Searching..."));
    list_->clear();
    motors_.clear();
    client_.Search(*query, [&](services::motors::MotorList found) {
        if (!found.error.empty()) {
            note_->setText(QString::fromStdString(found.error));
            return;
        }
        int tooThick = 0;
        QList<QTreeWidgetItem*> rows;
        for (auto& listed : found.motors) {
            const auto& m = listed.motor;
            if (largest_ > 0.0 && m.diameter > largest_) {
                ++tooThick;
                continue;
            }
            auto* row = NewRow({QString::fromStdString(m.manufacturer), QString::fromStdString(m.name),
                                QString::fromStdString(listed.impulseClass), QString::number(1000.0 * m.diameter, 'f', 1),
                                QString::number(1000.0 * m.length, 'f', 1), QString::number(listed.impulse, 'f', 1),
                                QString::number(listed.averageThrust, 'f', 1), QString::number(listed.burnTime, 'f', 1),
                                listed.isSold ? Tr("Yes") : Tr("No longer")});
            row->setData(0, Qt::UserRole, static_cast<qulonglong>(motors_.size()));
            rows << row;
            motors_.push_back(std::move(listed));
        }
        list_->addTopLevelItems(rows);
        for (int i = 0; i < list_->columnCount(); ++i) {
            list_->resizeColumnToContents(i);
        }
        QString result = rows.isEmpty() ? Tr("No motor was found.") : Tr("%1 motors found.").arg(rows.size());
        if (tooThick > 0) {
            result += QLatin1Char(' ') + Tr("Too thick for this rocket: %1 more.").arg(tooThick);
        }
        note_->setText(result);
    });
}

void MotorSearch::Take() {
    const auto selected = list_->selectedItems();
    if (selected.isEmpty()) {
        return;
    }
    ok_->setEnabled(false);
    note_->setText(Tr("Downloading the thrust of the motor..."));
    client_.Download(motors_[static_cast<std::size_t>(selected.front()->data(0, Qt::UserRole).toULongLong())],
                     [&](services::motors::FoundMotor found) {
                         if (found.motor) {
                             chosen_ = std::move(found.motor);
                             dialog_.accept();
                             return;
                         }
                         note_->setText(QString::fromStdString(found.error));
                         ok_->setEnabled(!list_->selectedItems().isEmpty());
                     });
}

} // namespace

std::optional<rocketry::Motor> LookUpMotor(QWidget* parent, double largest, const QUrl& address) {
    return MotorSearch(parent, largest, address).Run();
}

} // namespace spark3d::ui::desktop
