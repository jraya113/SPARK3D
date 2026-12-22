#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/document/feature_params.hpp"

#include <QComboBox>
#include <QDoubleSpinBox>
#include <QTabWidget>
#include <QToolButton>

#include <algorithm>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildSurfacesTab() {
    const auto large = [this](const char* name, const QString& text, const char* icon, auto onClick) {
        return MakeLargeButton(this, {QString::fromLatin1(name), text, QString::fromLatin1(icon), onClick});
    };
    ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Create"),
              {large("patchButton", tr("Boundary\nPatch"), "plane", [this]() { OnBoundaryPatch(); }),
               large("loftSurfaceButton", tr("Loft\nSurface"), "loft", [this]() { OnLoftSurface(); })}},
             {tr("Modify"),
              {MakeSmallButtons(
                   this,
                   {{QStringLiteral("extendButton"), tr("Extend"), QStringLiteral("extrude"), [this]() { OnExtendSurface(); }},
                    {QStringLiteral("trimButton"), tr("Trim"), QStringLiteral("trim"), [this]() { OnTrimSurface(); }}}),
               large("stitchButton", tr("Stitch"), "shell", [this]() { OnStitch(); }),
               large("thickenButton", tr("Thicken"), "extrude", [this]() { OnThicken(); })}}}),
        tr("Surfaces"));
}

void DesktopWorkspace::OnBoundaryPatch() {
    const bool onEdge = selection_.kind == viewport::SelectionKind::Edge;
    if (!onEdge && !RequireSelection(viewport::SelectionKind::Face,
                                     tr("Select a face or a round edge to patch first."))) {
        return;
    }
    auto f = NewFeature(document::FeatureType::BoundaryPatch, "Boundary Patch");
    f.targetBodyId = selection_.bodyId;
    if (onEdge) {
        f.targetEdgeIds = {selection_.subId};
    } else {
        f.targetFaceId = selection_.subId;
    }
    Commit(f, tr("Created boundary patch surface."));
}

void DesktopWorkspace::OnLoftSurface() {
    ParameterDialog dlg(tr("Loft Surface"), this);
    const auto* bottom = dlg.AddLength(QStringLiteral("radiusBottom"), tr("Section 1 Radius:"), 20.0, 1.0, 500.0);
    const auto* top = dlg.AddLength(QStringLiteral("radiusTop"), tr("Section 2 Radius:"), 12.0, 1.0, 500.0);
    const auto* height = dlg.AddLength(QStringLiteral("height"), tr("Height:"), 30.0, 1.0, 500.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::LoftSurface, "Loft Surface");
    f.origin = FreeSpot(std::max(bottom->value(), top->value()));
    f.parameters = {{document::param::kRadiusBottom, bottom->value()},
                    {document::param::kRadiusTop, top->value()},
                    {document::param::kHeight, height->value()}};
    Commit(f, tr("Created loft surface."));
}

void DesktopWorkspace::OnExtendSurface() {
    if (!RequireSelection(viewport::SelectionKind::Face, tr("Select a flat face to extend first."))) {
        return;
    }
    ParameterDialog dlg(tr("Extend Surface"), this);
    const auto* distance = dlg.AddLength(QStringLiteral("distance"), tr("Extension Distance:"), 5.0, 0.5, 200.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = OnSelectedFace(document::FeatureType::ExtendSurface, "Extended Surface");
    f.parameters = {{document::param::kDistance, distance->value()}};
    Commit(f, tr("Created a surface %1 mm larger than the face on each side.").arg(distance->value(), 0, 'f', 1));
}

void DesktopWorkspace::OnTrimSurface() {
    const auto surface = TargetBody(tr("Select the surface to trim first."));
    if (!surface) {
        return;
    }
    ParameterDialog dlg(tr("Trim Surface"), this);
    auto* tool = dlg.AddChoice(QStringLiteral("tool"), tr("Cut away the part inside:"), {});
    for (const auto& body : session_.ListBodies()) {
        if (body.id != *surface) {
            tool->addItem(QString::fromStdString(body.id));
        }
    }
    if (tool->count() == 0) {
        Refuse(tr("Add a solid body that crosses the surface first."));
        return;
    }
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::TrimSurface, "Trim");
    f.targetBodyId = *surface;
    f.toolBodyId = tool->currentText().toStdString();
    Commit(f, tr("Trimmed the surface."));
}

void DesktopWorkspace::OnStitch() {
    auto f = NewFeature(document::FeatureType::StitchSurfaces, "Stitch");
    for (const auto& body : session_.ListBodies()) {
        if (session_.ValidateBody(body.id).solidCount == 0) {
            f.toolBodyIds.push_back(body.id);
        }
    }
    if (f.toolBodyIds.size() < 2) {
        Refuse(tr("Add at least 2 surfaces first."));
        return;
    }
    if (Commit(f, {})) {
        const auto made = session_.ListFeatures().back().outputBodyId;
        emit StatusMessage(session_.ValidateBody(made).solidCount > 0
                               ? tr("Stitched %1 surfaces into a solid.").arg(f.toolBodyIds.size())
                               : tr("Stitched %1 surfaces into one open surface.").arg(f.toolBodyIds.size()));
    }
}

void DesktopWorkspace::OnThicken() {
    if (!RequireSelection(viewport::SelectionKind::Face, tr("Select the face to thicken first."))) {
        return;
    }
    ParameterDialog dlg(tr("Thicken"), this);
    const auto* thickness = dlg.AddLength(QStringLiteral("thickness"), tr("Thickness:"), 2.5, 0.2, 50.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = OnSelectedFace(document::FeatureType::ThickenFace, "Thicken");
    f.parameters = {{document::param::kThickness, thickness->value()}};
    Commit(f, tr("Created a solid %1 mm thick.").arg(thickness->value(), 0, 'f', 1));
}

} // namespace spark3d::ui::desktop
