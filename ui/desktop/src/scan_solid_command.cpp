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

/// The panel that makes a solid from a scan
class ScanSolidPanel {
public:
    explicit ScanSolidPanel(DesktopWorkspace& workspace) : workspace_(workspace) {}

    void Run();

private:
    using Kind = viewport::SelectionKind;

    void Look();
    bool MakeSolid();
    void SetAside();

    DesktopWorkspace& workspace_;
    QString title_;
    ParameterDialog panel_{title_, &workspace_};
    PickField* body_ = nullptr;
    PickField* surfaces_ = nullptr;
    QLabel* facts_ = nullptr;
    QCheckBox* rounded_ = nullptr;
    QCheckBox* fill_ = nullptr;
    ValueBox* gap_ = nullptr;
    QCheckBox* hide_ = nullptr;
    OpenScan open_;
    std::optional<std::pair<std::string, std::vector<std::string>>> last_; // What `places` belongs to
    document::OpenPlaces places_;
    bool isBusy_ = false;
    document::ScanSolidRequest request_;
    QString text_;
};

void ScanSolidPanel::Run() {
    title_ = DesktopWorkspace::tr("Make Solid");
    body_ = AddBody(panel_, QStringLiteral("scanBody"), DesktopWorkspace::tr("Scan:"), DesktopWorkspace::tr("Select a mesh"),
                    OnlyBody(workspace_.session_, workspace_.selection_.bodyId, true));
    surfaces_ = panel_.AddPickField(QStringLiteral("surfaces"), DesktopWorkspace::tr("Surfaces:"),
                                    {nullptr, DesktopWorkspace::tr("Select the surfaces of the scan"), {Kind::Body}, true, true, false, true, {}});
    std::vector<viewport::SelectionInfo> offered;
    for (const auto& each : workspace_.session_.ListBodies()) {
        const auto shape = workspace_.session_.GetBodyShape(each.id);
        if (shape && !kernel::IsMesh(shape.value) && workspace_.session_.ValidateBody(each.id).solidCount == 0) {
            offered.push_back({Kind::Body, each.id, {}, -1, each.id});
        }
    }
    panel_.SetItems(surfaces_, offered);
    facts_ = panel_.AddNote(QStringLiteral("facts"));
    rounded_ = panel_.AddCheck(QStringLiteral("roundings"), DesktopWorkspace::tr("Rounded edges as Fillet steps"), true);
    rounded_->setToolTip(DesktopWorkspace::tr(
        "The surfaces of rounded edges are left out. Fillet steps take their place, so that the radius can be changed."));
    fill_ = panel_.AddCheck(QStringLiteral("fill"), DesktopWorkspace::tr("Follow the scan where surfaces are missing"), true);
    fill_->setToolTip(DesktopWorkspace::tr(
        "When the surfaces alone do not close, smooth surfaces and small flat faces take the shape of the scan there."));
    gap_ = panel_.AddLength(QStringLiteral("gap"), DesktopWorkspace::tr("Join surfaces closer than (0 = automatic):"), 0.0, 0.0, 1000.0);
    gap_->setToolTip(DesktopWorkspace::tr("Pieces of the same surface that differ by less become one"));
    hide_ = panel_.AddCheck(QStringLiteral("hideScan"), DesktopWorkspace::tr("Hide the scan afterwards"), true);

    QObject::connect(&panel_, &ParameterDialog::ValueChanged, &panel_, [this]() { Look(); });
    QObject::connect(&panel_, &ParameterDialog::FieldActivated, &workspace_, [&, this]() {
        workspace_.ShowPickField(*panel_.ActiveField());
        Look();
    });
    panel_.SetCheck([&]() {
        if (!open_.mesh) {
            return open_.problem.isEmpty() ? DesktopWorkspace::tr("Select a mesh") : open_.problem;
        }
        return surfaces_->items.empty() ? DesktopWorkspace::tr("Select the surfaces of the scan") : QString();
    });
    Look();
    const bool isAccepted = panel_.Run();
    if (workspace_.viewport_) {
        workspace_.viewport_->SetPainting(std::nullopt);
    }
    workspace_.ShowHiddenBodies();
    workspace_.ResetPicking();
    if (!isAccepted) {
        return;
    }

    if (!MakeSolid()) {
        return;
    }
    // What was not used would only cover the solid.
    SetAside();
}

void ScanSolidPanel::Look() {
    if (isBusy_) {
        return;
    }
    isBusy_ = true;
    Follow(open_, workspace_.session_, *body_, &workspace_, title_);
    const std::pair now{open_.id, surfaces_->Ids(Kind::Body)};
    if (last_ != now) {
        last_ = now;
        places_ = {};
        if (open_.mesh) {
            std::vector<kernel::Shape> shapes;
            for (const auto& id : now.second) {
                if (const auto shape = workspace_.session_.GetBodyShape(id)) {
                    shapes.push_back(shape.value);
                }
            }
            auto found = kernel::Result<document::OpenPlaces>::Failure({});
            const kernel::Triangles mesh{open_.mesh->Points(), open_.mesh->Corners()};
            if (Work(&workspace_, title_, DesktopWorkspace::tr("Looking for places without a surface…"), mesh.corners.size(),
                     [&](const std::atomic<bool>& stop) {
                         found = document::FindOpenPlaces(mesh, shapes, 4.0 * open_.mesh->UsualReach(), &stop);
                     }) &&
                found) {
                places_ = std::move(found.value);
            }
        }
    }
    isBusy_ = false;
    QString text = open_.problem;
    if (open_.mesh && now.second.empty()) {
        text = DesktopWorkspace::tr("There is no surface yet. Use Fit Surfaces first.");
    } else if (!places_.isOpen.empty()) {
        text =
            places_.share < 0.0005
                ? DesktopWorkspace::tr("The whole scan has surfaces.")
                : DesktopWorkspace::tr(
                      "%1 % of the scan has no surface. It is red. Small gaps close by themselves, and in larger ones the solid follows the scan.")
                      .arg(workspace_.locale().toString(100.0 * places_.share, 'f', 1));
    }
    facts_->setText(text);
    facts_->setVisible(!text.isEmpty());
    if (!workspace_.viewport_) {
        return;
    }
    std::vector<std::string> hidden(workspace_.hiddenBodies_.begin(), workspace_.hiddenBodies_.end());
    workspace_.viewport_->SetPainting(std::nullopt);
    if (!places_.isOpen.empty()) {
        auto painting = Surface(*open_.mesh);
        painting.colors.reserve(places_.isOpen.size());
        for (const char isOpen : places_.isOpen) {
            painting.colors.push_back(isOpen ? kNoSurface : kHasSurface);
        }
        workspace_.viewport_->SetPainting(painting);
        if (panel_.ActiveField() != surfaces_) { // They would cover the colors, but have to be seen to be picked.
            hidden.insert(hidden.end(), now.second.begin(), now.second.end());
        }
    }
    workspace_.viewport_->SetHiddenBodies(hidden);
}

bool ScanSolidPanel::MakeSolid() {
    request_.scanBodyId = open_.id;
    request_.surfaceBodyIds = surfaces_->Ids(Kind::Body);
    request_.tolerance = gap_->value() > 0.0 ? gap_->value() : open_.mesh->UsualReach();
    request_.roundings = rounded_->isChecked();
    request_.fill = fill_->isChecked();
    if (workspace_.Unit() == document::LengthUnit::Inch) {
        request_.steps = {25.4 / 2, 25.4 / 4, 25.4 / 8, 25.4 / 16, 25.4 / 32, 0.254};
    }
    const auto changed = workspace_.session_.Copy();
    auto made = kernel::Result<document::ScanSolid>::Failure({});
    if (!RunInBackground(&workspace_, title_, DesktopWorkspace::tr("Joining the surfaces…"), QStringLiteral("scanProgress"),
                         [&](const std::atomic<bool>& stop) { made = document::MakeScanSolid(*changed, request_, &stop); })) {
        emit workspace_.StatusMessage(DesktopWorkspace::tr("Cancelled. Nothing has changed."));
        return false;
    }
    if (!made) {
        workspace_.Refuse(
            DesktopWorkspace::tr(
                "%1. Make Solid shows the places without a surface in red. Fit Freeform Surface covers sculpted places.")
                .arg(QString::fromStdString(made.error)));
        return false;
    }
    const auto& solid = made.value;
    QStringList done{DesktopWorkspace::tr("Solid made")};
    if (solid.scanVolume > 0.0) {
        const double apart = 100.0 * std::abs(solid.volume - solid.scanVolume) / solid.scanVolume;
        done << DesktopWorkspace::tr("its volume is within %1 % of the scan")
                    .arg(workspace_.locale().toString(std::max(0.1, std::ceil(10.0 * apart) / 10.0), 'f', 1));
    }
    if (solid.roundings > 0) {
        done << DesktopWorkspace::tr("rounded edges: %1").arg(solid.roundings);
    }
    text_ = done.join(QStringLiteral(", ")) + u'.';
    if (solid.roundingsLeft > 0) {
        text_ += u' ' + DesktopWorkspace::tr("Rounded edges that could not be made: %1. Their surfaces are still there.").arg(solid.roundingsLeft);
    }
    if (solid.isFilled) {
        text_ += u' ' + DesktopWorkspace::tr("It follows the scan where the surfaces left it open, and has %1 faces.").arg(solid.faces);
        if (solid.facets > 0) {
            text_ += u' ' + DesktopWorkspace::tr("%1 of them are small flat ones, where nothing smooth fits.").arg(solid.facets);
        }
        if (solid.surfacesLeft > 0) {
            text_ += u' ' + DesktopWorkspace::tr("Surfaces that were not needed and are hidden: %1.").arg(solid.surfacesLeft);
        }
    }
    if (solid.freeLeft > 0) {
        text_ += u' ' + DesktopWorkspace::tr("Freeform surfaces that did not fit and were left out: %1.").arg(solid.freeLeft);
    }
    if (solid.open > 0.01) {
        text_ += u' ' + DesktopWorkspace::tr("The surfaces left about %1 % of the part open, so compare it with Scan Deviation.")
                            .arg(std::lround(100.0 * solid.open));
    }
    if (!workspace_.Report(workspace_.session_.Adopt("Make Solid", *changed), text_)) {
        return false;
    }
    return true;
}

void ScanSolidPanel::SetAside() {
    std::vector<std::string> aside;
    if (hide_->isChecked()) {
        aside.push_back(open_.id);
    }
    for (const auto& each : workspace_.session_.ListBodies()) {
        if (std::find(request_.surfaceBodyIds.begin(), request_.surfaceBodyIds.end(), each.id) != request_.surfaceBodyIds.end()) {
            aside.push_back(each.id);
        }
    }
    if (!aside.empty()) {
        workspace_.HideBodies(aside);
        emit workspace_.StatusMessage(text_);
    }
}

void DesktopWorkspace::OnScanSolid() {
    if (!RequireBodies()) {
        return;
    }
    ScanSolidPanel(*this).Run();
}

} // namespace spark3d::ui::desktop
