// Make Solid: joins the surfaces of a scan to one solid.
#include "background_work.hpp"
#include "scan_panels.hpp"
#include "spark3d/document/scan_solid.hpp"
#include "spark3d/scan/exact.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QLabel>

#include <algorithm>
#include <cmath>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

constexpr Color kHasSurface{150, 190, 235};
constexpr Color kNoSurface{214, 52, 52};

} // namespace

void DesktopWorkspace::OnScanSolid() {
    if (!RequireBodies()) {
        return;
    }
    using Kind = viewport::SelectionKind;
    const QString title = tr("Make Solid");
    ParameterDialog panel(title, this);
    auto* body = AddBody(panel, QStringLiteral("scanBody"), tr("Scan:"), tr("Select a mesh"), OnlyBody(session_, selection_.bodyId, true));
    auto* surfaces = panel.AddPickField(QStringLiteral("surfaces"), tr("Surfaces:"),
                                        {nullptr, tr("Select the surfaces of the scan"), {Kind::Body}, true, true, false, true, {}});
    std::vector<viewport::SelectionInfo> offered;
    for (const auto& each : session_.ListBodies()) {
        const auto shape = session_.GetBodyShape(each.id);
        if (shape && !kernel::IsMesh(shape.value) && session_.ValidateBody(each.id).solidCount == 0) {
            offered.push_back({Kind::Body, each.id, {}, -1, each.id});
        }
    }
    panel.SetItems(surfaces, offered);
    auto* facts = panel.AddNote(QStringLiteral("facts"));
    auto* rounded = panel.AddCheck(QStringLiteral("roundings"), tr("Rounded edges as Fillet steps"), true);
    rounded->setToolTip(tr("The surfaces of rounded edges are left out. Fillet steps take their place, so that the radius can be changed."));
    auto* fill = panel.AddCheck(QStringLiteral("fill"), tr("Follow the scan where surfaces are missing"), true);
    fill->setToolTip(tr("When the surfaces alone do not close, smooth surfaces and small flat faces take the shape of the scan there."));
    auto* gap = panel.AddLength(QStringLiteral("gap"), tr("Join surfaces closer than (0 = automatic):"), 0.0, 0.0, 1000.0);
    gap->setToolTip(tr("Pieces of the same surface that differ by less become one"));
    auto* hide = panel.AddCheck(QStringLiteral("hideScan"), tr("Hide the scan afterwards"), true);

    OpenScan open;
    std::optional<std::pair<std::string, std::vector<std::string>>> last; // What `places` belongs to
    document::OpenPlaces places;
    bool isBusy = false;

    const auto look = [&]() {
        if (isBusy) {
            return;
        }
        isBusy = true;
        Follow(open, session_, *body, this, title);
        const std::pair now{open.id, surfaces->Ids(Kind::Body)};
        if (last != now) {
            last = now;
            places = {};
            if (open.mesh) {
                std::vector<kernel::Shape> shapes;
                for (const auto& id : now.second) {
                    if (const auto shape = session_.GetBodyShape(id)) {
                        shapes.push_back(shape.value);
                    }
                }
                auto found = kernel::Result<document::OpenPlaces>::Failure({});
                const kernel::Triangles mesh{open.mesh->Points(), open.mesh->Corners()};
                if (Work(this, title, tr("Looking for places without a surface…"), mesh.corners.size(), [&](const std::atomic<bool>& stop) {
                        found = document::FindOpenPlaces(mesh, shapes, 4.0 * open.mesh->UsualReach(), &stop);
                    }) && found) {
                    places = std::move(found.value);
                }
            }
        }
        isBusy = false;
        QString text = open.problem;
        if (open.mesh && now.second.empty()) {
            text = tr("There is no surface yet. Use Fit Surfaces first.");
        } else if (!places.isOpen.empty()) {
            text = places.share < 0.0005 ? tr("The whole scan has surfaces.")
                                         : tr("%1 % of the scan has no surface. It is red. Small gaps close by themselves, and in larger ones the solid follows the scan.")
                                               .arg(locale().toString(100.0 * places.share, 'f', 1));
        }
        facts->setText(text);
        facts->setVisible(!text.isEmpty());
        if (!viewport_) {
            return;
        }
        std::vector<std::string> hidden(hiddenBodies_.begin(), hiddenBodies_.end());
        viewport_->SetPainting(std::nullopt);
        if (!places.isOpen.empty()) {
            auto painting = Surface(*open.mesh);
            painting.colors.reserve(places.isOpen.size());
            for (const char isOpen : places.isOpen) {
                painting.colors.push_back(isOpen ? kNoSurface : kHasSurface);
            }
            viewport_->SetPainting(painting);
            if (panel.ActiveField() != surfaces) { // They would cover the colors, but have to be seen to be picked.
                hidden.insert(hidden.end(), now.second.begin(), now.second.end());
            }
        }
        viewport_->SetHiddenBodies(hidden);
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, look);
    connect(&panel, &ParameterDialog::FieldActivated, this, [&, this]() {
        ShowPickField(*panel.ActiveField());
        look();
    });
    panel.SetCheck([&]() {
        if (!open.mesh) {
            return open.problem.isEmpty() ? tr("Select a mesh") : open.problem;
        }
        return surfaces->items.empty() ? tr("Select the surfaces of the scan") : QString();
    });
    look();
    const bool isAccepted = panel.Run();
    if (viewport_) {
        viewport_->SetPainting(std::nullopt);
    }
    ShowHiddenBodies();
    ResetPicking();
    if (!isAccepted) {
        return;
    }

    document::ScanSolidRequest request;
    request.scanBodyId = open.id;
    request.surfaceBodyIds = surfaces->Ids(Kind::Body);
    request.tolerance = gap->value() > 0.0 ? gap->value() : open.mesh->UsualReach();
    request.roundings = rounded->isChecked();
    request.fill = fill->isChecked();
    if (Unit() == document::LengthUnit::Inch) {
        request.steps = {25.4 / 2, 25.4 / 4, 25.4 / 8, 25.4 / 16, 25.4 / 32, 0.254};
    }
    const auto changed = session_.Copy();
    auto made = kernel::Result<document::ScanSolid>::Failure({});
    if (!RunInBackground(this, title, tr("Joining the surfaces…"), QStringLiteral("scanProgress"),
                         [&](const std::atomic<bool>& stop) { made = document::MakeScanSolid(*changed, request, &stop); })) {
        emit StatusMessage(tr("Cancelled. Nothing has changed."));
        return;
    }
    if (!made) {
        Refuse(tr("%1. Make Solid shows the places without a surface in red. Fit Freeform Surface covers sculpted places.").arg(QString::fromStdString(made.error)));
        return;
    }
    const auto& solid = made.value;
    QStringList done{tr("Solid made")};
    if (solid.scanVolume > 0.0) {
        const double apart = 100.0 * std::abs(solid.volume - solid.scanVolume) / solid.scanVolume;
        done << tr("its volume is within %1 % of the scan").arg(locale().toString(std::max(0.1, std::ceil(10.0 * apart) / 10.0), 'f', 1));
    }
    if (solid.roundings > 0) {
        done << tr("rounded edges: %1").arg(solid.roundings);
    }
    QString text = done.join(QStringLiteral(", ")) + u'.';
    if (solid.roundingsLeft > 0) {
        text += u' ' + tr("Rounded edges that could not be made: %1. Their surfaces are still there.").arg(solid.roundingsLeft);
    }
    if (solid.isFilled) {
        text += u' ' + tr("It follows the scan where the surfaces left it open, and has %1 faces.").arg(solid.faces);
        if (solid.facets > 0) {
            text += u' ' + tr("%1 of them are small flat ones, where nothing smooth fits.").arg(solid.facets);
        }
        if (solid.surfacesLeft > 0) {
            text += u' ' + tr("Surfaces that were not needed and are hidden: %1.").arg(solid.surfacesLeft);
        }
    }
    if (solid.freeLeft > 0) {
        text += u' ' + tr("Freeform surfaces that did not fit and were left out: %1.").arg(solid.freeLeft);
    }
    if (solid.open > 0.01) {
        text += u' ' + tr("The surfaces left about %1 % of the part open, so compare it with Scan Deviation.").arg(std::lround(100.0 * solid.open));
    }
    if (!Report(session_.Adopt("Make Solid", *changed), text)) {
        return;
    }
    // What was not used would only cover the solid.
    std::vector<std::string> aside;
    if (hide->isChecked()) {
        aside.push_back(open.id);
    }
    for (const auto& each : session_.ListBodies()) {
        if (std::find(request.surfaceBodyIds.begin(), request.surfaceBodyIds.end(), each.id) != request.surfaceBodyIds.end()) {
            aside.push_back(each.id);
        }
    }
    if (!aside.empty()) {
        HideBodies(aside);
        emit StatusMessage(text);
    }
}

} // namespace spark3d::ui::desktop
