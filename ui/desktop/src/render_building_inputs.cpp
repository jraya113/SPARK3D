#include "render_building_inputs.hpp"

#include "render_building.hpp"
#include "spark3d/render/trees.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDate>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QLocale>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QTime>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kSteps = 4; // Of the time in an hour
constexpr double kByLongitude = -12.5; // The lowest value of the time zone says so.
constexpr int kLeapYear = 2028;

void Show(QFormLayout* form, QWidget* input, bool isShown) {
    form->setRowVisible(input, isShown);
}

QString Clock(double hour) {
    const int minutes = std::clamp(static_cast<int>(std::lround(hour * 60.0)), 0, 24 * 60 - 1);
    return QLocale().toString(QTime(minutes / 60, minutes % 60), QLocale::ShortFormat);
}

} // namespace

RenderBuildingInputs::RenderBuildingInputs(Host host, QObject* parent) : QObject(parent), host_(std::move(host)) {}

void RenderBuildingInputs::Change(const char* kind, const std::function<void(RenderSettings&)>& edit) {
    if (!isFilling_) {
        host_.change(QString::fromLatin1(kind), edit);
    }
}

void RenderBuildingInputs::AddSun(QFormLayout& form) {
    sunForm_ = &form;
    auto* page = form.parentWidget();
    byPlace_ = new QCheckBox(tr("Sun by place and time"), page);
    byPlace_->setObjectName(QStringLiteral("renderSunByPlace"));
    byPlace_->setToolTip(tr("Puts the sun where it stands over the place of the building"));
    form.addRow(byPlace_);
    month_ = new QComboBox(page);
    month_->setObjectName(QStringLiteral("renderSunMonth"));
    for (int month = 1; month <= 12; ++month) {
        month_->addItem(QLocale().standaloneMonthName(month));
    }
    form.addRow(tr("Month:"), month_);
    day_ = new QSpinBox(page);
    day_->setObjectName(QStringLiteral("renderSunDay"));
    day_->setRange(1, 31);
    form.addRow(tr("Day:"), day_);
    time_ = new QSlider(Qt::Horizontal, page);
    time_->setObjectName(QStringLiteral("renderSunTime"));
    time_->setRange(0, 24 * kSteps - 1);
    form.addRow(tr("Time:"), time_);
    zone_ = new QDoubleSpinBox(page);
    zone_->setObjectName(QStringLiteral("renderSunZone"));
    zone_->setRange(kByLongitude, 14.0);
    zone_->setSingleStep(0.5);
    zone_->setDecimals(2);
    zone_->setSpecialValueText(tr("By longitude"));
    zone_->setToolTip(tr("How many hours the clocks there are ahead of UTC, with summer time"));
    form.addRow(tr("Hours from UTC:"), zone_);
    sunText_ = new QLabel(page);
    sunText_->setObjectName(QStringLiteral("renderSunText"));
    sunText_->setWordWrap(true);
    form.addRow(sunText_);

    connect(byPlace_, &QCheckBox::toggled, this, [this](bool on) {
        Change("sunByPlace", [on](RenderSettings& s) {
            s.sun.isByPlace = on;
            if (on) {
                s.lighting = render::Lighting::SunAndSky;
                s.lightsFollowCamera = false;
            }
        });
    });
    connect(month_, &QComboBox::currentIndexChanged, this, [this](int index) {
        Change("sunMonth", [index](RenderSettings& s) {
            s.sun.month = index + 1;
            s.sun.day = std::min(s.sun.day, QDate(kLeapYear, s.sun.month, 1).daysInMonth());
        });
    });
    connect(day_, &QSpinBox::valueChanged, this, [this](int day) { Change("sunDay", [day](RenderSettings& s) { s.sun.day = day; }); });
    connect(time_, &QSlider::valueChanged, this,
            [this](int step) { Change("sunTime", [step](RenderSettings& s) { s.sun.hour = static_cast<double>(step) / kSteps; }); });
    connect(zone_, &QDoubleSpinBox::valueChanged, this, [this](double hours) {
        Change("sunZone", [hours](RenderSettings& s) { s.sun.zone = hours < -12.0 ? std::nullopt : std::optional(hours); });
    });
}

void RenderBuildingInputs::AddTrees(QFormLayout& form) {
    treeForm_ = &form;
    trees_ = new QSpinBox(form.parentWidget());
    trees_->setObjectName(QStringLiteral("renderTrees"));
    trees_->setRange(0, render::kMostTrees);
    form.addRow(tr("Trees:"), trees_);
    connect(trees_, &QSpinBox::valueChanged, this, [this](int count) { Change("trees", [count](RenderSettings& s) { s.trees = count; }); });
}

void RenderBuildingInputs::AddPlaces(QFormLayout& form) {
    placeForm_ = &form;
    places_ = new QComboBox(form.parentWidget());
    places_->setObjectName(QStringLiteral("renderPlaces"));
    form.addRow(tr("Look from:"), places_);
    connect(places_, &QComboBox::activated, this, [this](int index) {
        if (building_ && index > 0 && static_cast<std::size_t>(index) <= building_->places.size()) {
            host_.look(CameraAt(building_->places[static_cast<std::size_t>(index) - 1]));
        }
    });
    SetBuilding(nullptr);
}

QString RenderBuildingInputs::NameOf(const bim::EyePlace& place) const {
    using From = bim::EyePlace::From;
    switch (place.from) {
    case From::MinusY: return tr("Outside, front");
    case From::PlusX: return tr("Outside, right");
    case From::PlusY: return tr("Outside, back");
    case From::MinusX: return tr("Outside, left");
    case From::Room: break;
    }
    const QString room = QString::fromStdString(place.room);
    return place.level.empty() ? room : tr("%1: %2").arg(QString::fromStdString(place.level), room);
}

void RenderBuildingInputs::SetBuilding(std::shared_ptr<const RenderBuilding> building) {
    building_ = std::move(building);
    const QSignalBlocker quiet(places_);
    const QString before = places_->currentText();
    places_->clear();
    places_->addItem(tr("Free"));
    for (const auto& place : building_ ? building_->places : std::vector<bim::EyePlace>{}) {
        places_->addItem(NameOf(place));
    }
    places_->setCurrentIndex(std::max(0, places_->findText(before)));
}

QString RenderBuildingInputs::SunText(const RenderSettings& settings) const {
    const auto sun = building_ ? SunOver(*building_, settings.sun) : std::nullopt;
    if (!sun) {
        return tr("Building > Location tells where the building stands.");
    }
    if (sun->height <= 0.0) {
        return tr("%1: the sun has set. The picture shows it on the horizon.").arg(Clock(settings.sun.hour));
    }
    const std::array sides{tr("north"), tr("northeast"), tr("east"), tr("southeast"), tr("south"), tr("southwest"), tr("west"), tr("northwest")};
    const auto side = static_cast<std::size_t>(std::lround(sun->azimuth / 45.0)) % sides.size();
    return tr("%1: the sun stands %2° high in the %3.").arg(Clock(settings.sun.hour)).arg(sun->height, 0, 'f', 0).arg(sides[side]);
}

void RenderBuildingInputs::ShowSettings(const RenderSettings& settings) {
    const bool wasFilling = std::exchange(isFilling_, true);
    const auto& sun = settings.sun;
    const bool isPlaced = building_ && building_->site;
    byPlace_->setChecked(sun.isByPlace);
    byPlace_->setEnabled(isPlaced || sun.isByPlace);
    month_->setCurrentIndex(sun.month - 1);
    day_->setMaximum(QDate(kLeapYear, sun.month, 1).daysInMonth());
    day_->setValue(sun.day);
    time_->setValue(static_cast<int>(std::lround(sun.hour * kSteps)));
    zone_->setValue(sun.zone.value_or(kByLongitude));
    sunText_->setText(SunText(settings));
    trees_->setValue(settings.trees);
    trees_->setEnabled(settings.ground == render::Ground::Surface);
    const bool hasBuilding = building_ != nullptr;
    Show(sunForm_, byPlace_, hasBuilding);
    for (QWidget* input : {static_cast<QWidget*>(month_), static_cast<QWidget*>(day_), static_cast<QWidget*>(time_), static_cast<QWidget*>(zone_)}) {
        Show(sunForm_, input, hasBuilding && sun.isByPlace);
    }
    Show(sunForm_, sunText_, hasBuilding && (sun.isByPlace || !isPlaced));
    Show(treeForm_, trees_, hasBuilding);
    Show(placeForm_, places_, hasBuilding);
    isFilling_ = wasFilling;
}

} // namespace spark3d::ui::desktop
