// Where the building stands on the earth, and the ground around it
#include "building_forms.hpp"

#include "building_clicks.hpp"
#include "building_fields.hpp"
#include "building_way_fields.hpp"
#include "file_dialogs.hpp"
#include "spark3d/bim/picture_places.hpp"
#include "spark3d/bim/plain_text.hpp"
#include "spark3d/bim/site_parts.hpp"

#include <QComboBox>
#include <QFile>
#include <QPlainTextEdit>
#include <QPushButton>

#include <algorithm>
#include <cmath>
#include <optional>

namespace spark3d::ui::desktop {

using bim::IfcDocument;
using bim::Vec3;
using Made = bim::Result<std::string>;

namespace {

constexpr qint64 kMostBytes = 200'000'000; // Of a file with points

QString LinesOf(const std::vector<Vec3>& points, bool withHeight) {
    QStringList lines;
    const auto round = [](double value) { return QString::fromStdString(bim::NumberText(std::round(value * 1000.0) / 1000.0)); };
    for (const auto& p : points) {
        lines << round(p.x) + QLatin1Char(' ') + round(p.y) + (withHeight ? QLatin1Char(' ') + round(p.z) : QString());
    }
    return lines.join(QLatin1Char('\n'));
}

/// The building without its ground, in meters
bim::Aabb3 BoxOf(const IfcDocument& building) {
    std::optional<bim::Aabb3> all;
    for (const auto& part : building.Elements()) {
        if (part.discipline == bim::IfcDiscipline::Site || !(part.bounds.Volume() > 0.0)) {
            continue;
        }
        const auto& b = part.bounds;
        all = all.value_or(b);
        all->min = {std::min(all->min.x, b.min.x), std::min(all->min.y, b.min.y), 0.0};
        all->max = {std::max(all->max.x, b.max.x), std::max(all->max.y, b.max.y), 0.0};
    }
    return all.value_or(bim::Aabb3{{0, 0, 0}, {10, 10, 0}});
}

std::vector<Vec3> CornersAround(const IfcDocument& building, double away) {
    const auto b = BoxOf(building);
    return {{b.min.x - away, b.min.y - away, 0}, {b.max.x + away, b.min.y - away, 0}, {b.max.x + away, b.max.y + away, 0}, {b.min.x - away, b.max.y + away, 0}};
}

/// Surveys count from far away. This is what to take off, so that the middle of the points comes to the middle of the building.
Vec3 ShiftFor(const std::vector<Vec3>& points, const IfcDocument& building) {
    Vec3 low = points.front();
    Vec3 high = low;
    for (const auto& p : points) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    const auto box = BoxOf(building).Center();
    const Vec3 middle{(low.x + high.x) * 0.5, (low.y + high.y) * 0.5, (low.z + high.z) * 0.5};
    constexpr double kNear = 1000.0;
    return std::hypot(middle.x - box.x, middle.y - box.y) < kNear ? Vec3{} : Vec3{std::round(middle.x - box.x), std::round(middle.y - box.y), std::round(middle.z)};
}

} // namespace

bool BuildingForms::AskLocation(IfcDocument& building) {
    ParameterDialog panel(Tr("Location"), host_.window);
    Prepare(panel);
    const auto old = building.Site().value_or(bim::SitePlace{});
    auto* latitude = panel.AddNumber(QStringLiteral("latitude"), Tr("Latitude:"), Tr("°"), old.latitude, -90.0, 90.0, 5);
    auto* longitude = panel.AddNumber(QStringLiteral("longitude"), Tr("Longitude:"), Tr("°"), old.longitude, -180.0, 180.0, 5);
    auto* north = panel.AddNumber(QStringLiteral("north"), Tr("True north:"), Tr("°"), old.north, -360.0, 360.0, 2);
    north->setToolTip(Tr("From the top of the plan clockwise to north"));
    panel.SetHint(Tr("Maps show latitude and longitude. South and west are negative."));
    std::string same;
    return Run(panel, building, same, [&](IfcDocument& made) {
        made.SetSite(bim::SitePlace{latitude->value(), longitude->value(), std::remainder(north->value(), 360.0)});
        return Made::Success({});
    });
}

bool BuildingForms::AskTerrain(IfcDocument& building, std::string& id) {
    ParameterDialog panel(Tr("Terrain"), host_.window);
    Prepare(panel);
    const auto old = bim::TerrainOf(building);
    auto* kind = panel.AddChoice(QStringLiteral("ground"), Tr("Ground:"), {Tr("Around the building, with four heights"), Tr("Measured points")});
    auto* away = panel.AddLength(QStringLiteral("around"), Tr("From the building to its edge:"), 15000.0, 1000.0, 1.0e6);
    const double height = std::round(bim::GroundHeightOf(building) * 100.0) / 100.0 * kMm;
    std::vector<ValueBox*> heights;
    for (const auto& [name, label] : {std::pair{"frontLeft", "Height front left:"}, std::pair{"frontRight", "Height front right:"}, std::pair{"backRight", "Height back right:"}, std::pair{"backLeft", "Height back left:"}}) {
        heights.push_back(panel.AddLength(QString::fromLatin1(name), Tr(label), height, -1.0e6, 1.0e6));
    }
    auto* read = panel.AddButton(QStringLiteral("readPoints"), Tr("Read Points..."));
    auto* lines = panel.AddLines(QStringLiteral("points"), Tr("X, Y and height of each point in meters:"), old ? LinesOf(old->points, true) : QString());
    const PlaceFields zero(panel, QStringLiteral("zero"), Tr("Zero of the building in X:"), Tr("Zero of the building in Y:"), {});
    auto* zeroHeight = panel.AddLength(QStringLiteral("zeroHeight"), Tr("Zero of the building in height:"), 0.0, -1.0e7, 1.0e7);
    for (auto* each : {zero.x, zero.y}) { // Surveys count in thousands of kilometers.
        each->setRange(-1.0e10, 1.0e10);
    }
    auto* depth = panel.AddLength(QStringLiteral("depth"), Tr("Earth below the lowest point:"), (old ? old->depth : 1.0) * kMm, 50.0, 1.0e6);
    std::vector<Vec3> measured = old ? old->points : std::vector<Vec3>{};
    const auto show = [&]() {
        const bool isMeasured = kind->currentIndex() == 1;
        for (auto* each : heights) {
            panel.SetShown(each, !isMeasured);
        }
        panel.SetShown(away, !isMeasured);
        panel.SetShown(lines, isMeasured);
        read->setVisible(isMeasured);
        zero.SetShown(panel, isMeasured);
        panel.SetShown(zeroHeight, isMeasured);
    };
    QObject::connect(kind, &QComboBox::currentIndexChanged, &panel, show);
    QObject::connect(lines, &QPlainTextEdit::textChanged, &panel, [&]() { measured = bim::PointsFrom(lines->toPlainText().toStdString()).value; });
    QObject::connect(read, &QPushButton::clicked, &panel, [&]() {
        const auto points = ReadSurvey();
        if (points.empty()) {
            return;
        }
        const Vec3 shift = ShiftFor(points, building);
        zero.x->setValue(shift.x * kMm);
        zero.y->setValue(shift.y * kMm);
        zeroHeight->setValue(shift.z * kMm);
        const auto few = bim::Thinned(points);
        lines->setPlainText(LinesOf(few, true));
        panel.SetHint(few.size() < points.size() ? Tr("%1 of %2 points are used, spread evenly.").arg(few.size()).arg(points.size()) : Tr("%1 points.").arg(points.size()));
    });
    kind->setCurrentIndex(old ? 1 : 0);
    show();
    return Run(panel, building, id, [&](IfcDocument& made) {
        bim::Terrain terrain{{}, Meters(depth)};
        if (kind->currentIndex() == 0) {
            terrain.points = CornersAround(building, Meters(away));
            for (std::size_t i = 0; i < heights.size(); ++i) {
                terrain.points[i].z = Meters(heights[i]);
            }
        } else {
            const Vec3 from = zero.At();
            for (const auto& p : measured) {
                terrain.points.push_back({p.x - from.x, p.y - from.y, p.z - Meters(zeroHeight)});
            }
        }
        return bim::SetTerrain(made, terrain);
    });
}

std::vector<Vec3> BuildingForms::ReadSurvey() const {
    const auto refuse = [this](const QString& reason) {
        if (host_.refuse) {
            host_.refuse(reason);
        }
        return std::vector<Vec3>{};
    };
    const QString path = files::OpenFileName(host_.window, Tr("Read Points"), {}, Tr("Measured points (*.csv *.txt *.xyz *.pts)"));
    if (path.isEmpty()) {
        return {};
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > kMostBytes) {
        return refuse(Tr("The points could not be read."));
    }
    auto points = bim::PointsFrom(file.readAll().toStdString());
    return points ? std::move(points.value) : refuse(QString::fromStdString(points.error));
}

bool BuildingForms::AskPropertyLine(IfcDocument& building, std::string& id) {
    ParameterDialog panel(Tr("Property Line"), host_.window);
    Prepare(panel);
    const auto old = bim::PropertyLineOf(building);
    std::string level;
    for (const auto& each : building.Levels()) { // Clicks go to the level that is nearest to the ground.
        const auto known = building.FindLevel(level);
        level = !known || std::abs(each.elevationMeters) < std::abs(known->elevationMeters) ? each.globalId : level;
    }
    QStringList names;
    std::vector<const Sketch*> sketches;
    for (const auto& sketch : host_.sketches) {
        if (!sketch.outline.empty()) {
            sketches.push_back(&sketch);
            names << Tr("The outline of %1").arg(sketch.name);
        }
    }
    BuildingClicks clicks(host_.view, BuildingClicks::Kind::Outlines, panel.Unit());
    const WayChoice way(panel, clicks, Tr("Typed corners"), names);
    auto* next = AddNextLength(panel, clicks);
    auto* lines = panel.AddLines(QStringLiteral("corners"), Tr("X and Y of each corner in meters:"), LinesOf(old ? old->corners : CornersAround(building, 10.0), false));
    auto* setback = panel.AddLength(QStringLiteral("setback"), Tr("Walls keep away by:"), (old ? old->setback : 3.0) * kMm, 0.0, 1.0e6);
    setback->setToolTip(Tr("Check lists walls and columns that are closer. 0 for no rule"));
    way.OnChoice(panel, [&]() {
        panel.SetShown(next, way.IsClicked());
        panel.SetShown(lines, way.IsTyped());
    });
    if (old || !clicks.HasView()) {
        way.Box()->setCurrentIndex(clicks.HasView() ? 1 : 0);
    }
    const auto make = [&](IfcDocument& made) {
        bim::PropertyLine line{{}, Meters(setback)};
        if (way.IsClicked()) {
            const auto clicked = clicks.Lines();
            if (clicked.empty()) {
                return NothingClicked();
            }
            line.corners = clicked.back();
        } else if (way.Sketch() >= 0) {
            line.corners = sketches[static_cast<std::size_t>(way.Sketch())]->outline.front();
        } else {
            line.corners = bim::CornersFrom(lines->toPlainText().toStdString());
        }
        const auto done = bim::SetPropertyLine(made, line);
        if (done) {
            panel.SetHint(Tr("%1 m²").arg(bim::AreaOf(line), 0, 'f', 1));
        }
        return done;
    };
    return Run(panel, building, id, make, &clicks, [&]() { return level; });
}

} // namespace spark3d::ui::desktop
