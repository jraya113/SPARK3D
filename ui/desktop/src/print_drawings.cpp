// Prints the drawings of several documents at once, on paper or as PDF files
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "file_dialogs.hpp"
#include "own_files.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "sheet_painter.hpp"

#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QThread>

#ifdef SPARK3D_HAS_PRINTER
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#endif

#include <algorithm>
#include <memory>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

/// The drawing of one document.
struct Job {
    QString name;
    std::vector<drawing::SheetGraphics> sheets;
};

#ifdef SPARK3D_HAS_PRINTER
kernel::Result<bool> PrintSheets(const std::vector<drawing::SheetGraphics>& sheets, QPrinter& printer) {
    using Out = kernel::Result<bool>;
    const auto turn = [&printer](const drawing::SheetGraphics& sheet) {
        printer.setPageOrientation(sheet.width > sheet.height ? QPageLayout::Landscape : QPageLayout::Portrait);
    };
    printer.setFullPage(true); // The sheets have margins of their own.
    turn(sheets.front());
    QPainter painter;
    if (!painter.begin(&printer)) {
        return Out::Failure("The printer did not accept the drawing");
    }
    for (std::size_t i = 0; i < sheets.size(); ++i) {
        if (i > 0) {
            turn(sheets[i]);
            if (!printer.newPage()) {
                return Out::Failure("The printer stopped after " + std::to_string(i) + " sheets");
            }
        }
        const auto layout = printer.pageLayout();
        QTransform dots;
        dots.scale(printer.resolution() / 25.4, printer.resolution() / 25.4);
        painter.setTransform(OnPaper(sheets[i], layout.fullRect(QPageLayout::Millimeter), layout.paintRect(QPageLayout::Millimeter)) * dots);
        PaintSheet(painter, sheets[i], {});
    }
    return painter.end() ? Out::Success(true) : Out::Failure("The printer did not finish the drawing");
}
#endif

/// Names of files that differ, also where capital letters do not count.
std::vector<QString> FileNames(const std::vector<Job>& jobs) {
    std::vector<QString> names;
    for (const auto& job : jobs) {
        QString base = job.name;
        base.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")), QStringLiteral("_"));
        QString name = base;
        for (int number = 2; std::any_of(names.begin(), names.end(), [&](const QString& other) { return other.compare(name, Qt::CaseInsensitive) == 0; }); ++number) {
            name = QStringLiteral("%1 (%2)").arg(base).arg(number);
        }
        names.push_back(name);
    }
    return names;
}

} // namespace

std::vector<drawing::SheetGraphics> DesktopWorkspace::ComposeSheets() {
    std::vector<drawing::SheetGraphics> sheets;
    const auto& drawing = drawing_.Get();
    std::shared_ptr<const drawing::Model> model;
    drawing::DocumentInfo info;
    for (std::size_t i = 0; i < drawing.sheets.size(); ++i) {
        const auto& sheet = drawing.sheets[i];
        if (!sheet.isPrinted) {
            continue;
        }
        if (sheet.views.empty() && sheet.tables.empty() && sheet.notes.empty() && sheet.sketches.empty() && sheet.pictures.empty()) {
            continue;
        }
        if (!model) {
            model = DrawingModel();
            info = DrawingInfo();
            model->Continue();
        }
        auto graphics = drawing::Compose(drawing, i, *model, info);
        while (graphics.pending) { // Large models need a while, and the paper cannot be painted again later.
            QThread::msleep(20);
            graphics = drawing::Compose(drawing, i, *model, info);
        }
        sheets.push_back(std::move(graphics));
    }
    return sheets;
}

/// Prints several drawings
class DrawingPrinting {
public:
    explicit DrawingPrinting(DesktopWorkspace& workspace) : workspace_(workspace) {}

    void Run();

private:
    enum Target { EachPdf,
                  OnePdf,
                  Printer };

    void Add(const QString& name, const QString& file, int document);
    void OnFiles();
    void CollectJobs();
    void Report(const QString& done);
    bool WriteEach();
    bool WriteOne();
#ifdef SPARK3D_HAS_PRINTER
    void Print();
#endif

    DesktopWorkspace& workspace_;
    ParameterDialog panel_{DesktopWorkspace::tr("Print Drawings"), &workspace_};
    QListWidget* list_ = nullptr;
    std::vector<std::pair<QString, std::shared_ptr<DesktopWorkspace::OpenDocument>>> open_;
    QComboBox* target_ = nullptr;
    std::vector<Job> jobs_;
    QStringList problems_;
    std::vector<drawing::SheetGraphics> all_;
    std::size_t count_ = 0;
};

void DrawingPrinting::Run() {
    list_ = panel_.AddList(QStringLiteral("documents"), DesktopWorkspace::tr("Drawings of:"), true);
    // An open document can have changes that its file does not have yet.
    open_ = workspace_.OpenDocuments();
    for (std::size_t i = 0; i < open_.size(); ++i) {
        Add(open_[i].first, QString(), static_cast<int>(i));
    }
    auto* files = panel_.AddButton(QStringLiteral("addFiles"), DesktopWorkspace::tr("Add Files..."));
    QObject::connect(files, &QPushButton::clicked, &panel_, [this] { OnFiles(); });
    QStringList targets{DesktopWorkspace::tr("A PDF file for each document"), DesktopWorkspace::tr("One PDF file with all")};
#ifdef SPARK3D_HAS_PRINTER
    targets << DesktopWorkspace::tr("A printer");
#endif
    target_ = panel_.AddChoice(QStringLiteral("target"), DesktopWorkspace::tr("Print to:"), targets);
    panel_.SetCheck([list = list_]() {
        for (int row = 0; row < list->count(); ++row) {
            if (list->item(row)->checkState() == Qt::Checked) {
                return QString();
            }
        }
        return DesktopWorkspace::tr("Choose at least one document.");
    });
    if (!panel_.Run()) {
        return;
    }

    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    CollectJobs();
    QGuiApplication::restoreOverrideCursor();
    if (jobs_.empty()) {
        Report({});
        return;
    }
    for (const auto& job : jobs_) {
        count_ += job.sheets.size();
        if (target_->currentIndex() != EachPdf) {
            all_.insert(all_.end(), job.sheets.begin(), job.sheets.end());
        }
    }

    if (!WriteEach()) {
        return;
    }
    if (!WriteOne()) {
        return;
    }
#ifdef SPARK3D_HAS_PRINTER
    Print();
#endif
}

void DrawingPrinting::Add(const QString& name, const QString& file, int document) {
    const QSignalBlocker quiet(list_);
    auto* item = new QListWidgetItem(name, list_);
    item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
    item->setCheckState(Qt::Checked);
    item->setData(Qt::UserRole, file);
    item->setData(Qt::UserRole + 1, document);
    item->setToolTip(QDir::toNativeSeparators(file));
}

void DrawingPrinting::OnFiles() {
    for (const auto& file : files::OpenFileNames(&workspace_, DesktopWorkspace::tr("Drawings to Print"), QString(),
                                                 DesktopWorkspace::tr("Spark Designer Documents and Drawings (%1)")
                                                     .arg(ModelPatterns() + QLatin1Char(' ') + DrawingPatterns()))) {
        bool isThere = false;
        for (int row = 0; row < list_->count(); ++row) {
            isThere = isThere || list_->item(row)->data(Qt::UserRole).toString() == file;
        }
        if (!isThere) {
            Add(QFileInfo(file).completeBaseName(), file, -1);
        }
    }
    emit panel_.ValueChanged();
}

void DrawingPrinting::CollectJobs() {
    for (int row = 0; row < list_->count(); ++row) {
        const auto* item = list_->item(row);
        if (item->checkState() != Qt::Checked) {
            continue;
        }
        Job job{item->text(), {}};
        const auto compose = [&]() { job.sheets = workspace_.ComposeSheets(); };
        const int document = item->data(Qt::UserRole + 1).toInt();
        QString error;
        if (document >= 0) {
            workspace_.WithDocument(*open_[static_cast<std::size_t>(document)].second, compose);
        } else {
            error = workspace_.WithDocumentIn(item->data(Qt::UserRole).toString(), compose);
        }
        const bool isIncomplete = std::any_of(job.sheets.begin(), job.sheets.end(), [](const auto& sheet) { return !sheet.lost.empty() || !sheet.errors.empty(); });
        if (!error.isEmpty()) {
            problems_ << DesktopWorkspace::tr("%1 was left out: %2").arg(job.name, error);
        } else if (job.sheets.empty()) {
            problems_ << DesktopWorkspace::tr("%1 was left out, because it has no drawing to print.").arg(job.name);
        } else {
            if (isIncomplete) {
                problems_ << DesktopWorkspace::tr("%1 is incomplete: a view is missing, or a dimension has lost its edge.").arg(job.name);
            }
            jobs_.push_back(std::move(job));
        }
    }
}

void DrawingPrinting::Report(const QString& done) {
    if (problems_.isEmpty()) {
        emit workspace_.StatusMessage(done);
    } else {
        workspace_.Refuse((done.isEmpty() ? QString() : done + QLatin1Char(' ')) + problems_.join(QLatin1Char(' ')));
    }
}

bool DrawingPrinting::WriteEach() {
    if (target_->currentIndex() == EachPdf) {
        const QString folder = files::ExistingDirectory(&workspace_, DesktopWorkspace::tr("Folder for the PDF Files"));
        if (folder.isEmpty()) {
            return false;
        }
        const auto names = FileNames(jobs_);
        QStringList taken;
        for (const auto& name : names) {
            if (QFileInfo::exists(QDir(folder).filePath(name + QStringLiteral(".pdf")))) {
                taken << name + QStringLiteral(".pdf");
            }
        }
        if (!taken.isEmpty() &&
            QMessageBox::question(&workspace_, DesktopWorkspace::tr("Print Drawings"),
                                  DesktopWorkspace::tr("These files are already in the folder: %1. Replace them?")
                                      .arg(taken.join(QStringLiteral(", ")))) != QMessageBox::Yes) {
            return false;
        }
        std::size_t written = 0;
        for (std::size_t i = 0; i < jobs_.size(); ++i) {
            const auto done = WriteSheetsPdf(jobs_[i].sheets, QDir(folder).filePath(names[i] + QStringLiteral(".pdf")), jobs_[i].name);
            if (done) {
                ++written;
            } else {
                problems_ << DesktopWorkspace::tr("%1: %2").arg(jobs_[i].name, QString::fromStdString(done.error));
            }
        }
        Report(DesktopWorkspace::tr("Wrote %1 PDF files with %2 sheets.").arg(written).arg(count_));
        return false;
    }
    return true;
}

bool DrawingPrinting::WriteOne() {
    if (target_->currentIndex() == OnePdf) {
        const QString file = files::SaveFileName(&workspace_, DesktopWorkspace::tr("Print Drawings"),
                                                 DesktopWorkspace::tr("Drawings") + QStringLiteral(".pdf"),
                                                 DesktopWorkspace::tr("PDF Files (*.pdf)"));
        if (file.isEmpty()) {
            return false;
        }
        const auto written = WritePickedFile(file, [&](const std::filesystem::path& path) {
            return WriteSheetsPdf(all_, QString::fromStdU16String(path.u16string()), QFileInfo(NameWithEnding(file)).completeBaseName());
        });
        if (!written) {
            problems_.prepend(QString::fromStdString(written.error));
        }
        Report(written ? DesktopWorkspace::tr("Wrote %1 sheets of %2 documents.").arg(count_).arg(jobs_.size()) : QString());
        return false;
    }
    return true;
}

#ifdef SPARK3D_HAS_PRINTER
void DrawingPrinting::Print() {
    QPrinter printer(QPrinter::HighResolution);
    printer.setDocName(jobs_.size() == 1 ? jobs_.front().name : DesktopWorkspace::tr("Drawings"));
    printer.setCreator(QStringLiteral("Spark Designer"));
    QPrintDialog dialog(&printer, &workspace_);
    dialog.setOptions(QAbstractPrintDialog::PrintToFile | QAbstractPrintDialog::PrintShowPageSize);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto printed = PrintSheets(all_, printer);
    QGuiApplication::restoreOverrideCursor();
    if (!printed) {
        problems_.prepend(QString::fromStdString(printed.error) + QLatin1Char('.'));
    }
    Report(printed ? DesktopWorkspace::tr("Sent %1 sheets to the printer.").arg(count_) : QString());
}
#endif

void DesktopWorkspace::OnPrintDrawings() {
    ribbon_->setCurrentIndex(drawingTabIndex_);
    DrawingPrinting(*this).Run();
}

} // namespace spark3d::ui::desktop
