#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "picked_file.hpp"
#include "ribbon_builder.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "document_exports.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#endif

#include <QDate>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QMessageBox>
#include <QTabWidget>
#include <QToolButton>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildDrawingTab() {
    // Drawing tab — Inventor grouped panels (Create | Annotate | Export)
    auto* btnDwgOrtho = MakeLargeButton(this, tr("Base\nViews"), QStringLiteral("base-views"));
    auto* btnDwgSec = MakeLargeButton(this, tr("Section"), QStringLiteral("drawing-section"));
    auto* btnDwgDet = MakeLargeButton(this, tr("Detail"), QStringLiteral("detail-view"));
    auto* btnDwgDim = MakeLargeButton(this, tr("Dimension"), QStringLiteral("drawing-dimension"));
    auto* btnDwgExp = MakeLargeButton(this, tr("Export\nPDF"), QStringLiteral("export-pdf"));
    btnDwgOrtho->setObjectName(QStringLiteral("baseViewsButton"));
    btnDwgOrtho->setToolTip(tr("Projects the model to the front and reports the edges that show"));
    btnDwgSec->setObjectName(QStringLiteral("drawingSectionButton"));
    btnDwgSec->setToolTip(tr("Cuts the model at a height and reports the edges that show"));
    btnDwgDet->setObjectName(QStringLiteral("detailViewButton"));
    btnDwgDet->setToolTip(tr("Enlarges the middle of the front view and reports the edges that show"));
    btnDwgDim->setObjectName(QStringLiteral("drawingDimensionButton"));
    btnDwgDim->setToolTip(tr("Shows the overall size of the model"));
    btnDwgExp->setObjectName(QStringLiteral("exportDrawingButton"));
    btnDwgExp->setToolTip(tr("Writes a drawing with the front view to a PDF file"));
    connect(btnDwgOrtho, &QToolButton::clicked, this, [this]() {
#ifdef SPARK3D_HAS_PRESENTATION
        const auto bodies = session_.ListBodies();
        if (bodies.empty()) {
            emit StatusMessage(tr("No solid body to project."));
            return;
        }
        const auto shape = AllBodies(session_);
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

        const auto shape = AllBodies(session_);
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
        const auto shape = AllBodies(session_);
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
        const auto shape = AllBodies(session_);
        if (!shape) return;
        const auto front = io::IoPipeline::ProjectOrthographic(shape.value, io::OrthoView::Front);
        if (!front.ok) return;
        const auto cls = io::IoPipeline::BuildCenterlines(front.value);
        const auto bb = kernel::KernelAdapter::ComputeBoundingBox(shape.value);
        QString msg = tr("Overall size of %1 bodies\n\n").arg(bodies.size());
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
        if (!RequireBodies()) {
            return;
        }
        const QString file = QFileDialog::getSaveFileName(
            this, tr("Export 2D Drawing PDF"), QStringLiteral("drawing.pdf"), tr("PDF Files (*.pdf)"));
        if (file.isEmpty()) {
            return;
        }
        const auto model = AllBodies(session_);
        if (!model) {
            Refuse(QString::fromStdString(model.error));
            return;
        }
        const auto drawing = FrontViewDrawing(
            model.value, QFileInfo(file).completeBaseName().toStdString(), activeMaterialName_.toStdString(),
            QDate::currentDate().toString(Qt::ISODate).toStdString());
        if (!drawing) {
            Refuse(QString::fromStdString(drawing.error));
            return;
        }
        ReportFile(WritePickedFile(file, [&](const std::filesystem::path& path) {
                       return io::IoPipeline::ExportMultiSheetPdf2D(drawing.value, path);
                   }),
                   tr("Exported drawing: %1").arg(file));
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
