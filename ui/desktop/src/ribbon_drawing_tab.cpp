#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_path.hpp"
#include "ribbon_builder.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "spark3d/io/io_pipeline.hpp"
#endif

#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QMessageBox>
#include <QTabWidget>
#include <QToolButton>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildDrawingTab() {
    // Drawing tab — Inventor grouped panels (Create | Annotate | Export)
    auto* btnDwgOrtho = MakeLargeButton(this, tr("Base\nViews"), QStringLiteral("rect"));
    auto* btnDwgSec = MakeLargeButton(this, tr("Section"), QStringLiteral("trim"));
    auto* btnDwgDet = MakeLargeButton(this, tr("Detail"), QStringLiteral("circle"));
    auto* btnDwgDim = MakeLargeButton(this, tr("Dimension"), QStringLiteral("dimension"));
    auto* btnDwgExp = MakeLargeButton(this, tr("Export\nPDF/DXF"), QStringLiteral("stl"));
    connect(btnDwgOrtho, &QToolButton::clicked, this, [this]() {
#ifdef SPARK3D_HAS_PRESENTATION
        const auto bodies = session_.ListBodies();
        if (bodies.empty()) {
            emit StatusMessage(tr("No solid body to project."));
            return;
        }
        const auto shape = session_.GetBodyShape(bodies.front().id);
        if (!shape) return;
        const auto proj = io::IoPipeline::ProjectOrthographic(shape.value, io::OrthoView::Front);
        if (!proj.ok) {
            emit StatusMessage(QString::fromStdString(proj.error));
            return;
        }
        emit StatusMessage(tr("Projected Front View: %1 visible, %2 hidden, %3 outline edges.")
                               .arg(proj.value.visibleSharp.size())
                               .arg(proj.value.hiddenSharp.size())
                               .arg(proj.value.visibleOutline.size()));
#else
        emit StatusMessage(tr("IO module unavailable."));
#endif
    });
    connect(btnDwgSec, &QToolButton::clicked, this, [this]() {
#ifdef SPARK3D_HAS_PRESENTATION
        const auto bodies = session_.ListBodies();
        if (bodies.empty()) {
            emit StatusMessage(tr("No solid body to section."));
            return;
        }
        QDialog dlg(this);
        dlg.setWindowTitle(tr("Section View"));
        auto* form = new QFormLayout(&dlg);
        auto* zSpin = new QDoubleSpinBox(&dlg);
        zSpin->setRange(-500.0, 500.0);
        zSpin->setValue(15.0);
        zSpin->setSuffix(QStringLiteral(" mm"));
        form->addRow(tr("Section Plane Z:"), zSpin);
        auto* btns = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
        connect(btns, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
        connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
        form->addRow(btns);
        if (dlg.exec() != QDialog::Accepted) return;

        const auto shape = session_.GetBodyShape(bodies.front().id);
        if (!shape) return;
        const auto sec = io::IoPipeline::ProjectSectionView(
            shape.value, {{0.0, 0.0, zSpin->value()}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}});
        if (!sec.ok) {
            QMessageBox::warning(this, tr("Section View"), QString::fromStdString(sec.error));
            return;
        }
        emit StatusMessage(tr("Section View at Z=%1 mm: %2 visible edge(s).")
                               .arg(zSpin->value(), 0, 'f', 1).arg(sec.value.visibleSharp.size()));
#else
        emit StatusMessage(tr("IO module unavailable."));
#endif
    });
    connect(btnDwgDet, &QToolButton::clicked, this, [this]() {
#ifdef SPARK3D_HAS_PRESENTATION
        const auto bodies = session_.ListBodies();
        if (bodies.empty()) {
            emit StatusMessage(tr("No solid body for Detail View."));
            return;
        }
        const auto shape = session_.GetBodyShape(bodies.front().id);
        if (!shape) return;
        const auto front = io::IoPipeline::ProjectOrthographic(shape.value, io::OrthoView::Front);
        if (!front.ok) return;
        const auto det = io::IoPipeline::ProjectDetailView(front.value, {0.0, 0.0}, 25.0, 2.0);
        if (!det.ok) {
            QMessageBox::warning(this, tr("Detail View"), QString::fromStdString(det.error));
            return;
        }
        emit StatusMessage(tr("Detail View (2.0×): %1 magnified visible edge(s).")
                               .arg(det.value.visibleSharp.size()));
#else
        emit StatusMessage(tr("IO module unavailable."));
#endif
    });
    connect(btnDwgDim, &QToolButton::clicked, this, [this]() {
#ifdef SPARK3D_HAS_PRESENTATION
        const auto bodies = session_.ListBodies();
        if (bodies.empty()) {
            emit StatusMessage(tr("No solid body to dimension."));
            return;
        }
        const auto shape = session_.GetBodyShape(bodies.front().id);
        if (!shape) return;
        const auto front = io::IoPipeline::ProjectOrthographic(shape.value, io::OrthoView::Front);
        if (!front.ok) return;
        const auto cls = io::IoPipeline::BuildCenterlines(front.value);
        const auto bb = session_.GetBodyBoundingBox(bodies.front().id);
        QString msg = tr("Associative Dimensions for %1\n\n").arg(QString::fromStdString(bodies.front().id));
        if (bb) {
            msg += tr("Width (X): %1 mm\nDepth (Y): %2 mm\nHeight (Z): %3 mm\n")
                       .arg(bb.value.SizeX(), 0, 'f', 2)
                       .arg(bb.value.SizeY(), 0, 'f', 2)
                       .arg(bb.value.SizeZ(), 0, 'f', 2);
        }
        msg += tr("Centerlines generated: %1").arg(cls.size());
        QMessageBox::information(this, tr("Associative Dimensions"), msg);
#else
        emit StatusMessage(tr("IO module unavailable."));
#endif
    });
    connect(btnDwgExp, &QToolButton::clicked, this, [this]() {
#ifdef SPARK3D_HAS_PRESENTATION
        const auto bodies = session_.ListBodies();
        if (bodies.empty()) {
            emit StatusMessage(tr("No solid body to export to 2D drawing."));
            return;
        }
        const QString out = QFileDialog::getSaveFileName(
            this, tr("Export Multi-Sheet 2D Drawing PDF"), QStringLiteral("drawing.pdf"), tr("PDF Files (*.pdf)"));
        if (out.isEmpty()) return;
        const auto shape = session_.GetBodyShape(bodies.front().id);
        if (!shape) return;
        io::DrawingDocument doc;
        doc.title = "SPARK3D Engineering Drawing";
        io::DrawingSheet s;
        s.id = "sheet_1";
        s.name = "Orthographic";
        s.titleBlock.title = "Part1";
        s.titleBlock.partNumber = "SPK-001";
        io::DrawingView v;
        v.id = "v_front";
        v.label = "FRONT";
        v.type = io::DrawingViewType::Orthographic;
        v.orthoView = io::OrthoView::Front;
        v.dimensions = {
            {"d_w", io::DimensionType::LinearHorizontal, "bbox_width", {}, {}, {}, 0.0, "mm", ""},
            {"d_h", io::DimensionType::LinearVertical, "bbox_height", {}, {}, {}, 0.0, "mm", ""},
        };
        s.views = {v};
        doc.sheets = {s};
        if (!io::IoPipeline::UpdateDrawingDocument(doc, shape.value).ok) return;
        const auto res = io::IoPipeline::ExportMultiSheetPdf2D(doc, ToPath(out));
        emit StatusMessage(res.ok ? tr("Exported associative 2D PDF: %1").arg(out)
                                  : QString::fromStdString(res.error));
#else
        emit StatusMessage(tr("IO module unavailable."));
#endif
    });
    ribbon_->addTab(
        MakeRibbonTab(ribbon_, {
            {tr("Create"), {btnDwgOrtho, btnDwgSec, btnDwgDet}},
            {tr("Annotate"), {btnDwgDim}},
            {tr("Export"), {btnDwgExp}},
        }),
        tr("Drawing"));
}

} // namespace spark3d::ui::desktop
