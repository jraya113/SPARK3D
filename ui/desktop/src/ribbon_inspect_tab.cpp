#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "ribbon_builder.hpp"

#include <QMessageBox>
#include <QTabWidget>
#include <QToolButton>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildInspectTab() {
    // Inspect tab — Inventor grouped panels (Display | Analysis)
    auto* btnFit = MakeLargeButton(this, tr("Zoom\nAll"), QStringLiteral("fit"));
    auto* btnShadedEdges = MakeLargeButton(this, tr("Shaded +\nEdges"), QStringLiteral("box"));
    auto* btnWireframe = MakeLargeButton(this, tr("Wireframe"), QStringLiteral("rect"));
    auto* btnMeasure = MakeLargeButton(this, tr("Measure"), QStringLiteral("dimension"));
    auto* btnValidate = MakeLargeButton(this, tr("Validate\nB-Rep"), QStringLiteral("hole"));
    connect(btnFit, &QToolButton::clicked, this, [this]() { if (viewport_) viewport_->FitAll(); });
    connect(btnShadedEdges, &QToolButton::clicked, this, [this]() { if (viewport_) viewport_->SetDisplayMode(viewport::DisplayMode::ShadedWithEdges); });
    connect(btnWireframe, &QToolButton::clicked, this, [this]() { if (viewport_) viewport_->SetDisplayMode(viewport::DisplayMode::Wireframe); });
    connect(btnMeasure, &QToolButton::clicked, this, [this]() {
        const auto bodies = session_.ListBodies();
        if (bodies.empty()) {
            QMessageBox::information(this, tr("Measure"), tr("No solid bodies in document."));
            return;
        }
        QString msg;
        for (const auto& b : bodies) {
            msg += tr("Body: %1\n  Volume: %2 mm³\n  Bounds: %3 × %4 × %5 mm\n  Faces: %6   Edges: %7\n\n")
                       .arg(QString::fromStdString(b.id))
                       .arg(b.volume, 0, 'f', 2)
                       .arg(b.bounds.SizeX(), 0, 'f', 2)
                       .arg(b.bounds.SizeY(), 0, 'f', 2)
                       .arg(b.bounds.SizeZ(), 0, 'f', 2)
                       .arg(b.faceCount)
                       .arg(b.edgeCount);
        }
        if (selection_.kind != viewport::SelectionKind::None) {
            const auto& sel = selection_;
            msg += tr("Selected: %1").arg(QString::fromStdString(sel.label.empty() ? sel.bodyId : sel.label));
        }
        QMessageBox::information(this, tr("Measure"), msg);
    });
    connect(btnValidate, &QToolButton::clicked, this, [this]() {
        std::string err;
        if (session_.ValidateAll(&err)) emit StatusMessage(tr("B-Rep check passed: all bodies valid."));
        else emit StatusMessage(QString::fromStdString(err));
    });
    ribbon_->addTab(
        MakeRibbonTab(ribbon_, {
            {tr("Display"), {btnFit, btnShadedEdges, btnWireframe}},
            {tr("Analysis"), {btnMeasure, btnValidate}},
        }),
        tr("Inspect"));
}

} // namespace spark3d::ui::desktop
