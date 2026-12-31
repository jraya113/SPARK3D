#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_dialogs.hpp"
#include "picked_file.hpp"
#include "ribbon_builder.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "assembly_manual_command.hpp"
#include "document_exports.hpp"
#include "work_instructions.hpp"
#include "background_work.hpp"
#include "spark3d/presentation/presentation_engine.hpp"
#endif

#include <QEventLoop>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QProgressDialog>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>

#include <atomic>
#include <chrono>
#include <future>
#include <map>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildPresentationTab() {
    // Presentation tab — Inventor grouped panels (Presentation | View | Create | Animation | Publish)
    auto* btnSeq = MakeLargeButton(this, tr("Storyboard"), QStringLiteral("storyboard"));
    auto* btnMbom = MakeLargeButton(this, tr("MBOM /\nBOP"), QStringLiteral("process-plan"));
    auto* btnPubHtml = MakeLargeButton(this, tr("Export\nHTML"), QStringLiteral("export-html"));
    auto* btnPubPdf = MakeLargeButton(this, tr("Export\nPDF"), QStringLiteral("export-pdf"));
    btnSeq->setObjectName(QStringLiteral("storyboardButton"));
    btnSeq->setToolTip(tr("Plans the order in which the parts go together"));
    btnMbom->setObjectName(QStringLiteral("mbomButton"));
    btnMbom->setToolTip(tr("Shows the manufacturing bill of materials and the process plan"));
    btnPubHtml->setObjectName(QStringLiteral("exportHtmlButton"));
    btnPubHtml->setToolTip(tr("Writes the work instructions to a web page"));
    btnPubPdf->setObjectName(QStringLiteral("exportPdfButton"));
    btnPubPdf->setToolTip(tr("Writes the work instructions to a PDF file"));
    connect(btnSeq, &QToolButton::clicked, this, &DesktopWorkspace::OnShowStoryboard);
    connect(btnMbom, &QToolButton::clicked, this, &DesktopWorkspace::OnShowMbomBop);
    connect(btnPubHtml, &QToolButton::clicked, this, &DesktopWorkspace::OnPublishHtml);
    connect(btnPubPdf, &QToolButton::clicked, this, &DesktopWorkspace::OnPublishPdf);
#ifdef SPARK3D_HAS_PRESENTATION
    const auto makeManual = [this]() {
        if (!RequireBodies()) {
            return;
        }
        ManualSource source{session_, documentName_, PartLines(), {exploded_.spacing, exploded_.moved}, hiddenBodies_, {}, {}, {}};
        for (const auto& look : PartColors()) {
            if (look.color) {
                source.colors[look.bodyId] = *look.color;
            }
        }
        auto views = presentation_ ? PresentedViews() : document::PresentationViews{};
        auto* view = presentation_ ? views.Find(presentation_->shown) : nullptr;
        if (view) {
            source.camera = view->camera;
            source.steps = view->steps;
        }
        const auto made = MakeAssemblyManual(this, source);
        if (view && made.isAccepted) {
            view->steps = made.steps;
            StoreViews(views, tr("This view keeps the steps of the manual."));
        }
        if (made.written) {
            ReportFile(*made.written, tr("Saved the assembly manual: %1").arg(ShownFile(made.file)));
        }
    };
#endif
    ribbon_->addTab(
        MakeRibbonTab(ribbon_, {
            {tr("Presentation"),
             {MakeLargeButton(this, {QStringLiteral("savePresentationButton"), tr("Save as\nPresentation"), QStringLiteral("new-presentation"),
                                     [this]() { OnSaveAsPresentation(); }, tr("Saves views of this model in a file of their own")}),
              MakeSmallButtons(this, {{QStringLiteral("openModelButton"), tr("Open Model"), QStringLiteral("open-part"),
                                       [this]() { OnOpenPresentedModel(); }, tr("Opens the part or assembly that the presentation shows")},
                                      {QStringLiteral("updatePresentationButton"), tr("Update"), QStringLiteral("update-parts"),
                                       [this]() { OnUpdatePresentation(); }, tr("Reads the model again after it has changed")}})}},
            {tr("View"),
             {MakeLargeButton(this, CommandItem("presentationExplodeButton", tr("Exploded\nView"), "asm.explode",
                                                tr("Draws the parts apart, to show how they go together"))),
              MakeSmallButtons(this, {{QStringLiteral("newViewButton"), tr("New View"), QStringLiteral("new-view"),
                                       [this]() { OnNewView(); }, tr("Keeps what you see now as one more view")},
                                      {QStringLiteral("saveViewCameraButton"), tr("Save Camera"), QStringLiteral("save-view"),
                                       [this]() { OnSaveViewCamera(); }, tr("Lets this view look from where the camera is now")}})}},
            {tr("Create"), {btnSeq, btnMbom}},
#ifdef SPARK3D_HAS_ANIMATION
            {tr("Animation"),
             {MakeLargeButton(this, {QStringLiteral("animationButton"), tr("Animation"), QStringLiteral("animation"),
                                     [this]() { OnShowAnimation(); }, tr("Move the model and save it as a video")})}},
#endif
#ifdef SPARK3D_HAS_PRESENTATION
            {tr("Publish"),
             {MakeLargeButton(this, {QStringLiteral("assemblyManualButton"), tr("Assembly\nManual"), QStringLiteral("assembly-manual"), makeManual,
                                     tr("Makes a PDF file with pictures that show how the parts go together, step by step")}),
              btnPubHtml, btnPubPdf}},
#else
            {tr("Publish"), {btnPubHtml, btnPubPdf}},
#endif
        }),
        tr("Presentation"));
}

std::optional<std::vector<std::string>> DesktopWorkspace::SequenceBodies() {
#ifdef SPARK3D_HAS_PRESENTATION
    std::map<std::string, kernel::Shape> parts;
    for (const auto& body : session_.ListBodies()) {
        if (auto shape = session_.GetBodyShape(body.id)) {
            parts[body.id] = shape.value;
        }
    }
    std::atomic<bool> cancelled = false;
    QProgressDialog progress(tr("Finding an assembly order for %1 parts…").arg(parts.size()), tr("Cancel"), 0, 0, this);
    progress.setObjectName(QStringLiteral("sequenceProgress"));
    progress.setWindowTitle(tr("Storyboard"));
    progress.setWindowModality(Qt::WindowModal); // Keeps the document unchanged meanwhile.
    connect(&progress, &QProgressDialog::canceled, this, [&cancelled]() { cancelled = true; });

    auto work = std::async(std::launch::async, [&parts, &cancelled]() {
        return presentation::PresentationEngine::AutoSequenceParts(
            parts, {0.0, 0.0, 1.0}, 100.0, 6, &cancelled);
    });
    QEventLoop loop;
    QTimer poll;
    connect(&poll, &QTimer::timeout, &loop, [&work, &loop]() {
        if (work.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            loop.quit();
        }
    });
    poll.start(20);
    progress.show();
    loop.exec();
    auto order = work.get();
    if (cancelled) {
        Refuse(tr("Cancelled. No assembly order was made."));
        return std::nullopt;
    }
    return order;
#else
    Refuse(tr("Presentation module not enabled in this build."));
    return std::nullopt;
#endif
}

void DesktopWorkspace::OnShowStoryboard() {
    if (!RequireBodies()) {
        return;
    }
    const auto order = SequenceBodies();
    if (!order) {
        return;
    }
    QString summary = tr("Auto-sequenced %1 part(s):\n").arg(order->size());
    for (std::size_t i = 0; i < order->size(); ++i) {
        summary += QStringLiteral("%1. %2\n").arg(i + 1).arg(QString::fromStdString((*order)[i]));
    }
    QMessageBox::information(this, tr("Presentation Storyboard"), summary);
    emit StatusMessage(tr("Collision-aware auto-sequence computed."));
}

void DesktopWorkspace::OnShowMbomBop() {
#ifdef SPARK3D_HAS_PRESENTATION
    if (!RequireBodies()) {
        return;
    }
    const auto doc = WorkInstructions(session_, "Work Instructions", activeMaterialName_.toStdString());
    const auto mbom = presentation::PresentationEngine::GenerateMbom(doc);
    const auto bop = presentation::PresentationEngine::GenerateBop(doc);
    QString text = tr("MBOM (%1 items):\n").arg(mbom.size());
    for (const auto& r : mbom) {
        text += tr("  %1. %2 [%3], %4, Qty %5\n")
                    .arg(r.itemNo)
                    .arg(QString::fromStdString(r.name), QString::fromStdString(r.partId),
                         QString::fromStdString(r.material))
                    .arg(r.quantity);
    }
    text += tr("\nBOP (%1 steps):\n").arg(bop.size());
    for (const auto& r : bop) {
        text += tr("  Step %1: %2\n").arg(r.stepNumber).arg(QString::fromStdString(r.title));
    }
    QMessageBox::information(this, tr("MBOM & Bill of Process"), text);
#else
    Refuse(tr("Presentation module not enabled in this build."));
#endif
}

void DesktopWorkspace::OnPublishHtml() {
#ifdef SPARK3D_HAS_PRESENTATION
    if (!RequireBodies()) {
        return;
    }
    const QString file = files::SaveFileName(
        this, tr("Export HTML Manual"), QStringLiteral("work_instructions.html"), tr("HTML Files (*.html)"));
    if (file.isEmpty()) {
        return;
    }
    const auto title = QFileInfo(NameWithEnding(file)).completeBaseName().toStdString();
    const auto instructions = WorkInstructions(session_, title, activeMaterialName_.toStdString());
    const auto model = AssemblyOf(session_, title);
    ReportFile(WriteInBackground(this, tr("Export HTML Manual"), file, [&](const std::filesystem::path& path) {
                   return presentation::PresentationEngine::ExportInteractiveHtml(instructions, model, path);
               }),
               tr("Exported HTML manual: %1").arg(ShownFile(file)));
#else
    Refuse(tr("Presentation module not enabled in this build."));
#endif
}

void DesktopWorkspace::OnPublishPdf() {
#ifdef SPARK3D_HAS_PRESENTATION
    if (!RequireBodies()) {
        return;
    }
    const QString file = files::SaveFileName(
        this, tr("Export Work Instruction PDF"), QStringLiteral("work_instructions.pdf"), tr("PDF Files (*.pdf)"));
    if (file.isEmpty()) {
        return;
    }
    const auto title = QFileInfo(NameWithEnding(file)).completeBaseName().toStdString();
    const auto instructions = WorkInstructions(session_, title, activeMaterialName_.toStdString());
    ReportFile(WriteInBackground(this, tr("Export Work Instruction PDF"), file, [&](const std::filesystem::path& path) {
                   return presentation::PresentationEngine::ExportWorkInstructionPdf(instructions, path);
               }),
               tr("Exported PDF work instructions: %1").arg(ShownFile(file)));
#else
    Refuse(tr("Presentation module not enabled in this build."));
#endif
}

} // namespace spark3d::ui::desktop
