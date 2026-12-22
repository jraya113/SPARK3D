#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_path.hpp"
#include "ribbon_builder.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/presentation/presentation_engine.hpp"
#endif

#include <QFileDialog>
#include <QMessageBox>
#include <QTabWidget>
#include <QToolButton>

#include <map>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildPresentationTab() {
    // Presentation tab — Inventor grouped panels (Create | Publish)
    auto* btnSeq = MakeLargeButton(this, tr("Storyboard"), QStringLiteral("revolve"));
    auto* btnMbom = MakeLargeButton(this, tr("MBOM /\nBOP"), QStringLiteral("fx"));
    auto* btnPubHtml = MakeLargeButton(this, tr("Export\nHTML"), QStringLiteral("viz"));
    auto* btnPubPdf = MakeLargeButton(this, tr("Export\nPDF"), QStringLiteral("stl"));
    connect(btnSeq, &QToolButton::clicked, this, &DesktopWorkspace::OnShowStoryboard);
    connect(btnMbom, &QToolButton::clicked, this, &DesktopWorkspace::OnShowMbomBop);
    connect(btnPubHtml, &QToolButton::clicked, this, &DesktopWorkspace::OnPublishHtml);
    connect(btnPubPdf, &QToolButton::clicked, this, &DesktopWorkspace::OnPublishPdf);
    ribbon_->addTab(
        MakeRibbonTab(ribbon_, {
            {tr("Create"), {btnSeq, btnMbom}},
            {tr("Publish"), {btnPubHtml, btnPubPdf}},
        }),
        tr("Presentation"));
}

void DesktopWorkspace::OnShowStoryboard() {
#ifdef SPARK3D_HAS_PRESENTATION
    presentation::PresentationDocument doc;
    doc.title = "SPARK3D Assembly Sequence";
    const auto bodies = session_.ListBodies();
    std::map<std::string, kernel::Shape> partShapes;
    for (const auto& b : bodies) {
        auto s = session_.GetBodyShape(b.id);
        if (s) {
            partShapes[b.id] = s.value;
        }
    }
    const auto order = presentation::PresentationEngine::AutoSequenceParts(
        partShapes, {0.0, 0.0, 1.0}, 100.0, 6);
    QString summary = tr("Auto-sequenced %1 part(s):\n").arg(order.size());
    for (std::size_t i = 0; i < order.size(); ++i) {
        summary += QStringLiteral("%1. %2\n").arg(i + 1).arg(QString::fromStdString(order[i]));
    }
    QMessageBox::information(this, tr("Presentation Storyboard"), summary);
    emit StatusMessage(tr("Collision-aware auto-sequence computed."));
#else
    emit StatusMessage(tr("Presentation module not enabled in this build."));
#endif
}

void DesktopWorkspace::OnShowMbomBop() {
#ifdef SPARK3D_HAS_PRESENTATION
    presentation::PresentationDocument doc;
    int idx = 1;
    for (const auto& b : session_.ListBodies()) {
        doc.partCatalog.push_back({b.id, b.name, "PN-" + std::to_string(idx), "Aluminum 6061", 1});
        presentation::BuildStep step;
        step.id = "step_" + std::to_string(idx);
        step.orderIndex = idx;
        step.title = "Install " + b.name;
        step.instructionText = "Position and fasten " + b.id;
        step.partStates.push_back({b.id, true, {}, {0, 0, 1}, 0.0});
        doc.steps.push_back(step);
        ++idx;
    }
    const auto mbom = presentation::PresentationEngine::GenerateMbom(doc);
    const auto bop = presentation::PresentationEngine::GenerateBop(doc);
    QString text = tr("MBOM (%1 items):\n").arg(mbom.size());
    for (const auto& r : mbom) {
        text += QStringLiteral("  %1. %2 [%3] Qty %4\n")
                    .arg(r.itemNo)
                    .arg(QString::fromStdString(r.name), QString::fromStdString(r.partId))
                    .arg(r.quantity);
    }
    text += tr("\nBOP (%1 steps):\n").arg(bop.size());
    for (const auto& r : bop) {
        text += QStringLiteral("  Step %1: %2\n")
                    .arg(r.stepNumber)
                    .arg(QString::fromStdString(r.title));
    }
    QMessageBox::information(this, tr("MBOM & Bill of Process"), text);
#else
    emit StatusMessage(tr("Presentation module not enabled in this build."));
#endif
}

void DesktopWorkspace::OnPublishHtml() {
#ifdef SPARK3D_HAS_PRESENTATION
    const QString file = QFileDialog::getSaveFileName(
        this, tr("Export HTML Manual"), QStringLiteral("work_instructions.html"),
        tr("HTML Files (*.html)"));
    if (file.isEmpty()) {
        return;
    }
    presentation::PresentationDocument doc;
    io::AssemblyDocument asmDoc;
    int idx = 1;
    for (const auto& b : session_.ListBodies()) {
        auto s = session_.GetBodyShape(b.id);
        if (s) {
            asmDoc.roots.push_back({b.name, s.value, {}, false, {}, {}});
        }
        doc.partCatalog.push_back({b.id, b.name, "PN-" + std::to_string(idx), "Aluminum", 1});
        presentation::BuildStep st;
        st.id = "step_" + std::to_string(idx);
        st.orderIndex = idx;
        st.title = "Install " + b.name;
        st.instructionText = "Align and install " + b.id;
        st.partStates.push_back({b.id, true, {}, {0, 0, 1}, 0.0});
        doc.steps.push_back(st);
        ++idx;
    }
    const auto res = presentation::PresentationEngine::ExportInteractiveHtml(
        doc, asmDoc, ToPath(file));
    emit StatusMessage(res.ok ? tr("Exported HTML manual.")
                              : QString::fromStdString(res.error));
#endif
}

void DesktopWorkspace::OnPublishPdf() {
#ifdef SPARK3D_HAS_PRESENTATION
    const QString file = QFileDialog::getSaveFileName(
        this, tr("Export Work Instruction PDF"), QStringLiteral("work_instructions.pdf"),
        tr("PDF Files (*.pdf)"));
    if (file.isEmpty()) {
        return;
    }
    presentation::PresentationDocument doc;
    int idx = 1;
    for (const auto& b : session_.ListBodies()) {
        doc.partCatalog.push_back({b.id, b.name, "PN-" + std::to_string(idx), "Aluminum", 1});
        presentation::BuildStep st;
        st.id = "step_" + std::to_string(idx);
        st.orderIndex = idx;
        st.title = "Install " + b.name;
        st.instructionText = "Align and fasten " + b.id;
        st.partStates.push_back({b.id, true, {}, {0, 0, 1}, 0.0});
        doc.steps.push_back(st);
        ++idx;
    }
    const auto res = presentation::PresentationEngine::ExportWorkInstructionPdf(
        doc, ToPath(file));
    emit StatusMessage(res.ok ? tr("Exported printable PDF work instructions.")
                              : QString::fromStdString(res.error));
#endif
}

} // namespace spark3d::ui::desktop
