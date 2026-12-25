#include "scan_panels.hpp"

#include "background_work.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QGuiApplication>
#include <QSignalBlocker>
#include <QTimer>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using scan::RegionKind;

namespace {

constexpr std::size_t kQuickTriangles = 20000; // Up to here, there is nothing to wait for.

/// A color for each kind, in four shades, so that neighbors of the same kind can be told apart.
Color ColorOf(RegionKind kind, std::size_t shade) {
    static constexpr std::array<Color, 6> kColors{{{158, 164, 172}, {74, 144, 217}, {84, 176, 108}, {232, 146, 60}, {176, 106, 200}, {38, 172, 178}}};
    static constexpr std::array<double, 4> kShades{1.0, 0.8, 1.18, 0.66};
    Color color = kColors[static_cast<std::size_t>(kind)];
    for (auto& part : color) {
        part = static_cast<std::uint8_t>(std::min(255.0, part * kShades[shade % kShades.size()]));
    }
    return color;
}

} // namespace

viewport::Painting Surface(const scan::ScanMesh& mesh) {
    viewport::Painting painting;
    painting.points.reserve(mesh.Points().size());
    for (const auto& p : mesh.Points()) {
        painting.points.push_back({static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
    }
    painting.triangles = mesh.Corners();
    return painting;
}

bool Work(QWidget* parent, const QString& title, const QString& text, std::size_t triangles, const std::function<void(const std::atomic<bool>&)>& work) {
    if (triangles > kQuickTriangles) {
        return RunInBackground(parent, title, text, QStringLiteral("scanProgress"), work);
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    work(std::atomic<bool>(false));
    QGuiApplication::restoreOverrideCursor();
    return true;
}

void Follow(OpenScan& open, const document::ICommandSession& session, const PickField& field, QWidget* parent, const QString& title) {
    const std::string id = field.items.empty() ? std::string() : field.BodyId();
    if (id == open.id) {
        return;
    }
    open = {};
    open.id = id;
    if (id.empty()) {
        return;
    }
    const auto shape = session.GetBodyShape(id);
    if (!shape || !kernel::IsMesh(shape.value)) {
        open.problem = DesktopWorkspace::tr("%1 is not a mesh. Import the scan as a mesh, or use Convert to Mesh.").arg(QString::fromStdString(id));
        return;
    }
    const auto triangles = kernel::TrianglesOf(shape.value);
    if (triangles.corners.empty()) {
        open.problem = DesktopWorkspace::tr("%1 has no triangles.").arg(QString::fromStdString(id));
        return;
    }
    auto stored = document::RegionsOf(session, id, triangles);
    std::unique_ptr<scan::ScanMesh> mesh;
    scan::Regions regions;
    const bool isDone = Work(parent, title, DesktopWorkspace::tr("Reading the scan…"), triangles.corners.size(), [&](const std::atomic<bool>& stop) {
        mesh = std::make_unique<scan::ScanMesh>(triangles);
        if (!stored.of.empty() && !stop) {
            std::vector<std::optional<RegionKind>> kinds;
            for (const int kind : stored.kinds) {
                kinds.emplace_back(static_cast<RegionKind>(kind));
            }
            regions = mesh->Fit(stored.of, kinds);
        }
    });
    if (!isDone) {
        open.problem = DesktopWorkspace::tr("Cancelled. Pick the scan again to go on.");
        return;
    }
    open.mesh = std::move(mesh);
    open.stored = std::move(stored);
    open.regions = std::move(regions);
}

bool FindMissing(OpenScan& open, QWidget* parent, const QString& title) {
    if (!open.mesh || open.HasRegions()) {
        return open.mesh != nullptr;
    }
    if (!scan::CanFindRegions()) {
        open.problem = DesktopWorkspace::tr("This version cannot find the sides of a scan. It was built without the CGAL library.");
        open.mesh.reset();
        return false;
    }
    auto found = scan::Result<scan::Regions>::Failure({});
    const bool isDone = Work(parent, title, DesktopWorkspace::tr("Finding the regions of the scan…"), open.mesh->Corners().size(),
                             [&](const std::atomic<bool>& stop) { found = open.mesh->Find({}, [&stop](double) { return !stop; }); });
    if (!isDone || !found) {
        open.problem = isDone ? QString::fromStdString(found.error) : DesktopWorkspace::tr("Cancelled. Pick the scan again to go on.");
        open.mesh.reset();
        return false;
    }
    open.regions = std::move(found.value);
    return true;
}

QString NameOf(RegionKind kind) {
    switch (kind) {
    case RegionKind::Plane: return DesktopWorkspace::tr("Flat");
    case RegionKind::Cylinder: return DesktopWorkspace::tr("Cylinder");
    case RegionKind::Cone: return DesktopWorkspace::tr("Cone");
    case RegionKind::Ball: return DesktopWorkspace::tr("Ball");
    case RegionKind::Ring: return DesktopWorkspace::tr("Ring");
    case RegionKind::Free: break;
    }
    return DesktopWorkspace::tr("Freeform");
}

QString Describe(const scan::Region& region, document::LengthUnit unit) {
    const auto length = [unit](double mm) { return viewport::LengthText(mm, unit, 2); };
    const auto& shape = region.shape;
    const QString across = QStringLiteral("⌀ ") + length(2.0 * shape.radius);
    switch (shape.kind) {
    case RegionKind::Cylinder:
        return region.hollow ? DesktopWorkspace::tr("Cylinder, inside, %1").arg(across) : DesktopWorkspace::tr("Cylinder, outside, %1").arg(across);
    case RegionKind::Ball: return DesktopWorkspace::tr("Ball, %1").arg(across);
    case RegionKind::Cone:
        return DesktopWorkspace::tr("Cone, %1° across").arg(2.0 * shape.halfAngle * 180.0 / std::numbers::pi, 0, 'f', 1);
    case RegionKind::Ring: return DesktopWorkspace::tr("Ring, %1, rounded by %2").arg(across, length(shape.tubeRadius));
    case RegionKind::Plane:
    case RegionKind::Free: break;
    }
    return DesktopWorkspace::tr("%1, about %2 across").arg(NameOf(shape.kind), length(std::sqrt(region.area)));
}

std::vector<Color> ColorsOf(const scan::Regions& regions) {
    std::array<std::size_t, 6> counts{};
    std::vector<Color> colors;
    for (const auto& region : regions.regions) {
        colors.push_back(ColorOf(region.shape.kind, counts[static_cast<std::size_t>(region.shape.kind)]++));
    }
    return colors;
}

std::string OnlyBody(const document::ICommandSession& session, const std::string& selected, bool isMesh) {
    std::vector<std::string> fitting;
    for (const auto& body : session.ListBodies()) {
        const auto shape = session.GetBodyShape(body.id);
        if (shape && kernel::IsMesh(shape.value) == isMesh) {
            fitting.push_back(body.id);
        }
    }
    if (std::find(fitting.begin(), fitting.end(), selected) != fitting.end()) {
        return selected;
    }
    return fitting.size() == 1 ? fitting.front() : std::string();
}

Color Pale(const Color& color) {
    Color out = color;
    for (auto& part : out) {
        part = static_cast<std::uint8_t>(150 + part * 2 / 5);
    }
    return out;
}

PickField* AddBody(ParameterDialog& panel, const QString& name, const QString& label, const QString& request, const std::string& id) {
    PickField wanted;
    wanted.request = request;
    wanted.kinds = {viewport::SelectionKind::Body};
    auto* field = panel.AddPickField(name, label, wanted);
    if (!id.empty()) {
        panel.SetItems(field, {{viewport::SelectionKind::Body, id, {}, -1, id}});
    }
    return field;
}

void TakeClicks(viewport::ViewportWidget* view, bool on) {
    if (!view) {
        return;
    }
    view->SetPlaceClicks(on);
    if (on) {
        QTimer::singleShot(0, view, [view]() {
            const QSignalBlocker quiet(view);
            view->ClearSelection();
        });
    }
}

} // namespace spark3d::ui::desktop
