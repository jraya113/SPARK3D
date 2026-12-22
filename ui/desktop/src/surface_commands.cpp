#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "spark3d/document/feature_params.hpp"

#include <QDoubleSpinBox>

#include <algorithm>

namespace spark3d::ui::desktop {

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

} // namespace spark3d::ui::desktop
