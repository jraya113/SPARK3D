// The Building tab: heat loss, daylight and sun of the rooms
#include "building_controller.hpp"

#include "background_work.hpp"
#include "building_table.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/bim/heat_loss.hpp"
#include "spark3d/bim/room_light.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QComboBox>
#include <QCoreApplication>
#include <QDate>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLocale>
#include <QScrollBar>
#include <QSpinBox>
#include <QTreeWidget>

#include <algorithm>
#include <cmath>
#include <optional>

namespace spark3d::ui::desktop {

namespace {

constexpr int kId = Qt::UserRole;

QString Number(double value, int decimals = 0) {
    return QString::number(value, 'f', decimals);
}

/// The table of the rooms, and what is asked for each kind of it
class EnergyPanel {
    Q_DECLARE_TR_FUNCTIONS(spark3d::ui::desktop::BuildingController)

public:
    EnergyPanel(ParameterDialog& panel, const bim::IfcDocument& building, const bim::Envelopes& envelopes, std::vector<bim::RoomLight> light)
        : panel_(panel), building_(building), envelopes_(envelopes), light_(std::move(light)),
          what_(panel.AddChoice(QStringLiteral("energy"), tr("Show:"), {tr("Heat loss"), tr("Daylight"), tr("Heat of the sun")})),
          outside_(panel.AddNumber(QStringLiteral("outside"), tr("Coldest day:"), QStringLiteral(" °C"), bim::HeatRules{}.outside, -60.0, 20.0, 1)),
          yearly_(panel.AddNumber(QStringLiteral("yearly"), tr("Average of the year:"), QStringLiteral(" °C"), bim::HeatRules{}.yearly, -20.0, 35.0, 1)),
          inside_(panel.AddNumber(QStringLiteral("inside"), tr("In the rooms:"), QStringLiteral(" °C"), bim::HeatRules{}.inside, 0.0, 40.0, 1)),
          air_(panel.AddNumber(QStringLiteral("airChanges"), tr("Fresh air:"), tr(" times an hour"), bim::HeatRules{}.airChanges, 0.0, 20.0, 2)), month_(nullptr), day_(nullptr),
          zone_(nullptr), table_(nullptr), notes_(nullptr) {
        QStringList months;
        for (int i = 1; i <= 12; ++i) {
            months << QLocale().standaloneMonthName(i);
        }
        month_ = panel.AddChoice(QStringLiteral("month"), tr("Month:"), months);
        month_->setCurrentIndex(6); // July is the hottest month in the north.
        day_ = panel.AddCount(QStringLiteral("day"), tr("Day:"), 21, 1, 31);
        const auto site = building.Site();
        zone_ = panel.AddNumber(QStringLiteral("zone"), tr("Clocks ahead of UTC:"), QStringLiteral(" h"), site ? std::round(site->longitude / 15.0) : 0.0, -12.0, 14.0, 2);
        table_ = AddTable(panel, "rooms", {tr("Room")});
        notes_ = panel.AddNote(QStringLiteral("energyNotes"));
        QObject::connect(what_, &QComboBox::currentIndexChanged, &panel, [this]() { Fill(); });
        QObject::connect(month_, &QComboBox::currentIndexChanged, &panel, [this]() { Fill(); });
        QObject::connect(day_, &QSpinBox::valueChanged, &panel, [this]() { Fill(); });
        for (auto* box : {outside_, yearly_, inside_, air_, zone_}) {
            QObject::connect(box, &QDoubleSpinBox::valueChanged, &panel, [this]() { Fill(); });
        }
        Fill();
    }

    [[nodiscard]] QTreeWidget* Table() const { return table_; }

private:
    void Fill() {
        const int what = what_->currentIndex();
        for (auto* box : {outside_, yearly_, inside_, air_}) {
            panel_.SetShown(box, what == 0);
        }
        for (QWidget* box : std::initializer_list<QWidget*>{month_, day_, zone_}) {
            panel_.SetShown(box, what == 2 && building_.Site().has_value());
        }
        table_->clear();
        text_.clear();
        if (what == 0) {
            FillHeat();
        } else if (what == 1) {
            FillLight();
        } else {
            FillSun();
        }
        FitColumns(table_);
        for (const auto& note : envelopes_.notes) {
            text_ << QString::fromStdString(note);
        }
        notes_->setText(text_.join(QLatin1Char('\n')));
        panel_.FitSoon();
    }

    QTreeWidgetItem* Row(const std::string& id, const QStringList& values) {
        auto* row = new QTreeWidgetItem(table_, values);
        row->setData(0, kId, QString::fromStdString(id));
        for (int i = 1; i < values.size(); ++i) {
            row->setTextAlignment(i, Qt::AlignRight | Qt::AlignVCenter);
        }
        return row;
    }

    void SetHeads(const QStringList& heads) {
        table_->setColumnCount(static_cast<int>(heads.size())); // The heads alone would leave the columns of the longer list.
        table_->setHeaderLabels(heads);
        table_->horizontalScrollBar()->setValue(0);
    }

    void FillHeat() {
        SetHeads({tr("Room"), tr("Area\n(m²)"), tr("Warm\n(°C)"), tr("Walls\n(W)"), tr("Windows,\ndoors (W)"), tr("Floor\n(W)"), tr("Roof\n(W)"), tr("Air\n(W)"), tr("Heat\nneeded (W)"), tr("W/m²"),
                  tr("Radiators\n(W)")});
        double sum = 0.0;
        double area = 0.0;
        const bim::HeatRules rules{outside_->value(), yearly_->value(), inside_->value(), air_->value(), bim::HeatRules{}.bridges};
        for (const auto& each : bim::HeatLossOf(building_, envelopes_, rules)) {
            auto* row = Row(each.id, {QString::fromStdString(each.name), Number(each.area, 1), Number(each.temperature, 1), Number(each.walls), Number(each.windows), Number(each.floor), Number(each.roof),
                                      Number(each.air), Number(each.Total()), each.area > 0.0 ? Number(each.Total() / each.area) : QString(), each.planned > 0.0 ? Number(each.planned) : QString()});
            if (each.planned > 0.0 && each.planned < each.Total()) {
                row->setForeground(10, Qt::red);
            }
            sum += each.Total();
            area += each.area;
        }
        text_ << tr("All rooms need %1 kW, which is %2 W for each m².").arg(Number(sum / 1000.0, 2), area > 0.0 ? Number(sum / area) : QStringLiteral("-"));
        panel_.SetHint(tr("A first estimate after EN 12831 and ISO 6946. Red radiators are too small for their room."));
    }

    void FillLight() {
        SetHeads({tr("Room"), tr("In the middle (%)"), tr("Darkest place (%)"), tr("On average (%)")});
        for (const auto& each : light_) {
            Row(each.id, {QString::fromStdString(each.name), Number(each.daylight, 1), Number(each.least, 1), Number(each.average, 1)});
        }
        panel_.SetHint(tr("The daylight factor: how much of the light outside arrives 0.85 m above the floor under a cloudy sky. From 2 % on average, a room seems bright by day."));
    }

    void FillSun() {
        SetHeads({tr("Room"), tr("At most (W)"), tr("At (hour)"), tr("On this day (kWh)")});
        panel_.SetHint(tr("The heat that the sun brings through the windows on a clear day, with the shadows of the building."));
        const auto site = building_.Site();
        if (!site) {
            text_ << tr("Set the Location of the building first.");
            return;
        }
        constexpr int kYear = 2027;
        const bim::SunMoment day{kYear, month_->currentIndex() + 1, std::min(day_->value(), QDate(kYear, month_->currentIndex() + 1, 1).daysInMonth()), 12.0, zone_->value()};
        for (const auto& each : bim::SunIntoRooms(building_, envelopes_, *site, day)) {
            const auto hour = std::max_element(each.watts.begin(), each.watts.end()) - each.watts.begin();
            Row(each.id, {QString::fromStdString(each.name), Number(each.Most()), each.Most() > 0.0 ? QStringLiteral("%1:30").arg(hour) : QString(), Number(each.KilowattHours(), 2)});
        }
    }

    ParameterDialog& panel_;
    const bim::IfcDocument& building_;
    const bim::Envelopes& envelopes_;
    std::vector<bim::RoomLight> light_;
    QComboBox* what_;
    QDoubleSpinBox* outside_;
    QDoubleSpinBox* yearly_;
    QDoubleSpinBox* inside_;
    QDoubleSpinBox* air_;
    QComboBox* month_;
    QSpinBox* day_;
    QDoubleSpinBox* zone_;
    QTreeWidget* table_;
    QLabel* notes_;
    QStringList text_;
};

} // namespace

void BuildingController::ShowEnergy() {
    const auto building = coordination_->Counted(*record_.Building());
    bim::Result<bim::Envelopes> envelopes;
    std::vector<bim::RoomLight> light;
    if (!RunInBackground(&workspace_, tr("Energy"), tr("Looking at the walls and windows of all rooms…"), QStringLiteral("buildingProgress"), [&](const std::atomic<bool>& stops) {
            envelopes = bim::EnvelopesOf(building);
            if (envelopes && !stops) {
                light = bim::DaylightOf(building, envelopes.value);
            }
        })) {
        return;
    }
    if (!envelopes) {
        workspace_.Refuse(QString::fromStdString(envelopes.error));
        return;
    }
    ParameterDialog panel(tr("Energy"), ParameterDialog::HostOr(&workspace_));
    const EnergyPanel fields(panel, building, envelopes.value, std::move(light));
    connect(fields.Table(), &QTreeWidget::currentItemChanged, this, [this](const QTreeWidgetItem* row) {
        if (row) {
            Select(row->data(0, kId).toString().toStdString());
        }
    });
    panel.OnlyClose();
    static_cast<void>(panel.Run());
}

} // namespace spark3d::ui::desktop
