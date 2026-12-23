// Cooling with air: the surroundings, and the parts and the air in the 3D view.
#include "parameter_dialog.hpp"
#include "simulation.hpp"

#include "spark3d/kernel/kernel_adapter.hpp"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>
#include <QLocale>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using kernel::Vec3;
using simulation::AirQuantity;
using simulation::Quantity;

namespace {

constexpr std::array<Vec3, 6> kWays{Vec3{0, 0, 1}, Vec3{0, 0, -1}, Vec3{1, 0, 0}, Vec3{-1, 0, 0}, Vec3{0, 1, 0}, Vec3{0, -1, 0}};
constexpr int kLines = 0; // In the list of places where the air is shown. The cuts are the ones after the parts
constexpr int kFirstCut = 2;
constexpr double kAround = 0.4; // Of the size of the parts: how much air around them is shown

} // namespace

QStringList Simulation::UpwardNames() {
    return {tr("Z"), tr("-Z"), tr("X"), tr("-X"), tr("Y"), tr("-Y")};
}

int Simulation::UpwardIndex(const Vec3& up) {
    const auto place = std::ranges::max_element(kWays, {}, [&up](const Vec3& way) { return way.x * up.x + way.y * up.y + way.z * up.z; });
    return static_cast<int>(place - kWays.begin());
}

Vec3 Simulation::UpwardAt(int index) {
    return kWays.at(static_cast<std::size_t>(std::clamp(index, 0, static_cast<int>(kWays.size()) - 1)));
}

void Simulation::OnSurroundings() {
    auto study = CurrentStudy();
    if (!study) {
        return;
    }
    auto& air = study->air;
    ParameterDialog panel(tr("Surroundings"), &workspace_);
    auto* celsius = panel.AddNumber(QStringLiteral("airTemperature"), tr("Air at:"), tr(" °C"), air.celsius, -100.0, 1000.0, 1);
    auto* up = panel.AddChoice(QStringLiteral("airUp"), tr("Upward is:"), UpwardNames());
    up->setCurrentIndex(UpwardIndex(air.up));
    up->setToolTip(tr("Warm air rises this way, so a board that stands on its edge is cooled in another way than one that lies flat."));
    auto* radiates = panel.AddNumber(QStringLiteral("emissivity"), tr("Surfaces radiate:"), tr(" %"), 100.0 * air.emissivity, 0.0, 100.0, 0);
    auto* limit = panel.AddNumber(QStringLiteral("temperatureLimit"), tr("Report parts above:"), tr(" °C"), air.limit, -100.0, 5000.0, 1);
    auto* note = panel.AddNote(QStringLiteral("surroundingsNote"));
    note->setWordWrap(true);
    note->setText(tr("Boards, plastic and paint radiate about 90 % of the heat that they could, bare metal about 10 %."));
    const bool accepted = panel.Run();
    if (accepted) {
        air = {celsius->value(), UpwardAt(up->currentIndex()), 0.01 * radiates->value(), limit->value()};
    }
    EndPanel();
    if (accepted) {
        const QString text = QString::fromStdString(simulation::NumberText(air.celsius));
        Store(std::move(*study), 0, tr("The air around the parts has %1 °C.").arg(text));
    }
}

std::optional<kernel::BoundingBox> Simulation::BoxOf(const Study& study) const {
    std::optional<kernel::BoundingBox> all;
    for (const auto& id : simulation::BodiesOf(study)) {
        const auto box = workspace_.session_.GetBodyBoundingBox(id);
        if (!box) {
            continue;
        }
        const auto& b = box.value;
        if (!all) {
            all = b;
            continue;
        }
        all->min = {std::min(all->min.x, b.min.x), std::min(all->min.y, b.min.y), std::min(all->min.z, b.min.z)};
        all->max = {std::max(all->max.x, b.max.x), std::max(all->max.y, b.max.y), std::max(all->max.z, b.max.z)};
    }
    return all;
}

void Simulation::PlaceFan(const viewport::SelectionInfo& item, QDoubleSpinBox& diameter, const std::array<QDoubleSpinBox*, 3>& middle, QComboBox& direction) const {
    const auto& session = workspace_.session_;
    const auto mainAxis = [](const Vec3& v) {
        const std::array sizes{std::abs(v.x), std::abs(v.y), std::abs(v.z)};
        return static_cast<std::size_t>(std::ranges::max_element(sizes) - sizes.begin());
    };
    kernel::BoundingBox b;
    std::size_t axis = 0;
    double across = 0.0;
    if (item.kind == viewport::SelectionKind::Edge) {
        const auto edges = session.ListEdges(item.bodyId);
        const auto found = std::ranges::find(edges, item.subId, &document::EdgeRef::id);
        if (found == edges.end() || found->info.curveType != kernel::EdgeCurveType::Circle) {
            return;
        }
        b = {found->info.center, found->info.center};
        axis = mainAxis(found->info.axis);
        across = 2.0 * found->info.radius;
    } else {
        const auto faces = session.ListFaces(item.bodyId);
        const auto found = std::ranges::find(faces, item.subId, &document::FaceRef::id);
        if (found == faces.end()) {
            return;
        }
        b = found->info.bounds;
        const std::array sizes{b.SizeX(), b.SizeY(), b.SizeZ()};
        if (found->info.surfaceType == kernel::FaceSurfaceType::Cylinder) {
            // The two directions across the hole are as wide as each other.
            double best = 1.0e300;
            for (std::size_t a = 0; a < 3; ++a) {
                const double other = std::abs(sizes.at((a + 1) % 3) - sizes.at((a + 2) % 3));
                if (other < best) {
                    best = other;
                    axis = a;
                }
            }
            across = std::max(sizes.at((axis + 1) % 3), sizes.at((axis + 2) % 3));
        } else if (found->info.surfaceType == kernel::FaceSurfaceType::Plane) {
            axis = mainAxis(found->info.normal);
            across = std::min(diameter.value(), std::min(sizes.at((axis + 1) % 3), sizes.at((axis + 2) % 3)));
        } else {
            return;
        }
    }
    diameter.setValue(across);
    middle[0]->setValue(0.5 * (b.min.x + b.max.x));
    middle[1]->setValue(0.5 * (b.min.y + b.max.y));
    middle[2]->setValue(0.5 * (b.min.z + b.max.z));
    // X, -X, Y, -Y, Z and -Z. It blows into the study.
    const auto* study = editor_.Get().Active();
    const auto all = (study ? BoxOf(*study) : std::nullopt).value_or(b);
    const std::array inward{all.min.x + all.max.x - b.min.x - b.max.x, all.min.y + all.max.y - b.min.y - b.max.y, all.min.z + all.max.z - b.min.z - b.max.z};
    direction.setCurrentIndex(2 * static_cast<int>(axis) + (inward.at(axis) < 0.0 ? 1 : 0));
}

kernel::BoundingBox Simulation::AirRegion(const Solved& solved) const {
    const auto& nodes = solved.result.mesh.nodes;
    kernel::BoundingBox box{nodes.front(), nodes.front()};
    for (const auto& p : nodes) {
        box.min = {std::min(box.min.x, p.x), std::min(box.min.y, p.y), std::min(box.min.z, p.z)};
        box.max = {std::max(box.max.x, p.x), std::max(box.max.y, p.y), std::max(box.max.z, p.z)};
    }
    const double more = kAround * std::hypot(box.SizeX(), box.SizeY(), box.SizeZ());
    return {{box.min.x - more, box.min.y - more, box.min.z - more}, {box.max.x + more, box.max.y + more, box.max.z + more}};
}

viewport::ResultSurface Simulation::AirSurface(const Solved& solved, Quantity quantity, int view, double part) const {
    const auto& result = solved.result;
    const auto& air = result.cooling->air;
    const auto region = AirRegion(solved);
    const bool warm = quantity == Quantity::AirTemperature;
    // The parts themselves, which the case would hide without a cut
    auto parts = Surface(solved, 0, Quantity::Temperature, 0.0);
    viewport::ResultSurface out;
    out.bodyId = result.study.bodyId;
    std::vector<double> scale; // What the colors go by
    const auto add = [&out, &scale](const simulation::ColoredSurface& piece, std::vector<std::array<int, 3>>& to, bool isColored) {
        const int first = static_cast<int>(out.points.size());
        out.points.insert(out.points.end(), piece.points.begin(), piece.points.end());
        out.values.insert(out.values.end(), piece.values.begin(), piece.values.end());
        for (const auto& t : piece.triangles) {
            to.push_back({t[0] + first, t[1] + first, t[2] + first});
        }
        if (isColored) {
            scale.insert(scale.end(), piece.values.begin(), piece.values.end());
        }
    };
    const simulation::ColoredSurface whole{std::move(parts.points), std::move(parts.triangles), std::move(parts.values)};
    if (view >= kFirstCut) {
        const int axis = std::min(view - kFirstCut, 2);
        const auto a = static_cast<std::size_t>(axis);
        const std::array low{region.min.x, region.min.y, region.min.z};
        const std::array wide{region.SizeX(), region.SizeY(), region.SizeZ()};
        const double place = low.at(a) + part * wide.at(a);
        // Half of the parts goes, the one that the home view sees first: at the right, in front or above.
        auto half = region;
        switch (axis) {
        case 0: half.max.x = place; break;
        case 1: half.min.y = place; break;
        default: half.max.z = place; break;
        }
        add(simulation::ClipTo(whole, half), warm ? out.triangles : out.plainTriangles, warm);
        add(simulation::ClipTo(simulation::SliceParts(air, a, place), region), warm ? out.flatTriangles : out.plainTriangles, warm);
        add(simulation::ClipTo(simulation::SliceAir(air, a, place, warm ? AirQuantity::Temperature : AirQuantity::Speed), region), out.flatTriangles, true);
        out.showMesh = mesh_->isChecked();
    } else if (view == kLines) {
        add(whole, out.plainTriangles, false);
        out.seeThrough = true;
        std::vector<simulation::FlowLine> lines;
        for (const auto& line : solved.airLines) {
            lines.push_back({line.points, line.speeds, line.temperatures});
        }
        for (auto& line : simulation::ClipTo(lines, region)) {
            auto& along = out.lines.emplace_back(std::move(line.points), warm ? std::move(line.pressures) : std::move(line.speeds)); // The temperatures took the place of the pressures.
            scale.insert(scale.end(), along.values.begin(), along.values.end());
        }
    }
    const auto range = simulation::RangeOf(scale);
    out.low = range.low.value;
    out.high = range.high.value;
    QString title = QStringLiteral("%1\n(%2)").arg(warm ? tr("Temperature") : tr("Speed of the air"), QString::fromUtf8(simulation::UnitOf(quantity)));
    if (IsOutOfDate(result.study.id)) {
        title += QLatin1Char('\n') + tr("OUT OF DATE");
    }
    out.title = title.toStdString();
    return out;
}

QString Simulation::CoolingMessage(const simulation::CoolingResult& cooling) {
    const auto hottest = std::ranges::max_element(cooling.parts, {}, &simulation::CoolingResult::Part::hottest);
    return tr("The hottest part is %1 with %2 °C.").arg(QString::fromStdString(hottest->name), QLocale().toString(hottest->hottest, 'f', 1));
}

} // namespace spark3d::ui::desktop
