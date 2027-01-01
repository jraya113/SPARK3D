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

void DesktopWorkspace::OnPrintDrawings() {
    ribbon_->setCurrentIndex(drawingTabIndex_);
    enum Target { EachPdf,
                  OnePdf,
                  Printer };
    ParameterDialog panel(tr("Print Drawings"), this);
    auto* list = panel.AddList(QStringLiteral("documents"), tr("Drawings of:"), true);
    // An open document can have changes that its file does not have yet.
    const auto open = OpenDocuments();
    const auto add = [list](const QString& name, const QString& file, int document) {
        const QSignalBlocker quiet(list);
        auto* item = new QListWidgetItem(name, list);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
        item->setCheckState(Qt::Checked);
        item->setData(Qt::UserRole, file);
        item->setData(Qt::UserRole + 1, document);
        item->setToolTip(QDir::toNativeSeparators(file));
    };
    for (std::size_t i = 0; i < open.size(); ++i) {
        add(open[i].first, QString(), static_cast<int>(i));
    }
    auto* files = panel.AddButton(QStringLiteral("addFiles"), tr("Add Files..."));
    connect(files, &QPushButton::clicked, &panel, [&]() {
        for (const auto& file : files::OpenFileNames(this, tr("Drawings to Print"), QString(), tr("Spark Designer Documents and Drawings (%1)").arg(ModelPatterns() + QLatin1Char(' ') + DrawingPatterns()))) {
            bool isThere = false;
            for (int row = 0; row < list->count(); ++row) {
                isThere = isThere || list->item(row)->data(Qt::UserRole).toString() == file;
            }
            if (!isThere) {
                add(QFileInfo(file).completeBaseName(), file, -1);
            }
        }
        emit panel.ValueChanged();
    });
    QStringList targets{tr("A PDF file for each document"), tr("One PDF file with all")};
#ifdef SPARK3D_HAS_PRINTER
    targets << tr("A printer");
#endif
    auto* target = panel.AddChoice(QStringLiteral("target"), tr("Print to:"), targets);
    panel.SetCheck([list]() {
        for (int row = 0; row < list->count(); ++row) {
            if (list->item(row)->checkState() == Qt::Checked) {
                return QString();
            }
        }
        return tr("Choose at least one document.");
    });
    if (!panel.Run()) {
        return;
    }

    std::vector<Job> jobs;
    QStringList problems;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    for (int row = 0; row < list->count(); ++row) {
        const auto* item = list->item(row);
        if (item->checkState() != Qt::Checked) {
            continue;
        }
        Job job{item->text(), {}};
        const auto compose = [&]() { job.sheets = ComposeSheets(); };
        const int document = item->data(Qt::UserRole + 1).toInt();
        QString error;
        if (document >= 0) {
            WithDocument(*open[static_cast<std::size_t>(document)].second, compose);
        } else {
            error = WithDocumentIn(item->data(Qt::UserRole).toString(), compose);
        }
        const bool isIncomplete = std::any_of(job.sheets.begin(), job.sheets.end(), [](const auto& sheet) { return !sheet.lost.empty() || !sheet.errors.empty(); });
        if (!error.isEmpty()) {
            problems << tr("%1 was left out: %2").arg(job.name, error);
        } else if (job.sheets.empty()) {
            problems << tr("%1 was left out, because it has no drawing to print.").arg(job.name);
        } else {
            if (isIncomplete) {
                problems << tr("%1 is incomplete: a view is missing, or a dimension has lost its edge.").arg(job.name);
            }
            jobs.push_back(std::move(job));
        }
    }
    QGuiApplication::restoreOverrideCursor();
    const auto report = [&](const QString& done) {
        if (problems.isEmpty()) {
            emit StatusMessage(done);
        } else {
            Refuse((done.isEmpty() ? QString() : done + QLatin1Char(' ')) + problems.join(QLatin1Char(' ')));
        }
    };
    if (jobs.empty()) {
        report({});
        return;
    }
    std::vector<drawing::SheetGraphics> all;
    std::size_t count = 0;
    for (const auto& job : jobs) {
        count += job.sheets.size();
        if (target->currentIndex() != EachPdf) {
            all.insert(all.end(), job.sheets.begin(), job.sheets.end());
        }
    }

    if (target->currentIndex() == EachPdf) {
        const QString folder = files::ExistingDirectory(this, tr("Folder for the PDF Files"));
        if (folder.isEmpty()) {
            return;
        }
        const auto names = FileNames(jobs);
        QStringList taken;
        for (const auto& name : names) {
            if (QFileInfo::exists(QDir(folder).filePath(name + QStringLiteral(".pdf")))) {
                taken << name + QStringLiteral(".pdf");
            }
        }
        if (!taken.isEmpty() && QMessageBox::question(this, tr("Print Drawings"),
                                                      tr("These files are already in the folder: %1. Replace them?").arg(taken.join(QStringLiteral(", ")))) != QMessageBox::Yes) {
            return;
        }
        std::size_t written = 0;
        for (std::size_t i = 0; i < jobs.size(); ++i) {
            const auto done = WriteSheetsPdf(jobs[i].sheets, QDir(folder).filePath(names[i] + QStringLiteral(".pdf")), jobs[i].name);
            if (done) {
                ++written;
            } else {
                problems << tr("%1: %2").arg(jobs[i].name, QString::fromStdString(done.error));
            }
        }
        report(tr("Wrote %1 PDF files with %2 sheets.").arg(written).arg(count));
        return;
    }
    if (target->currentIndex() == OnePdf) {
        const QString file = files::SaveFileName(this, tr("Print Drawings"), tr("Drawings") + QStringLiteral(".pdf"), tr("PDF Files (*.pdf)"));
        if (file.isEmpty()) {
            return;
        }
        const auto written = WritePickedFile(file, [&](const std::filesystem::path& path) {
            return WriteSheetsPdf(all, QString::fromStdU16String(path.u16string()), QFileInfo(NameWithEnding(file)).completeBaseName());
        });
        if (!written) {
            problems.prepend(QString::fromStdString(written.error));
        }
        report(written ? tr("Wrote %1 sheets of %2 documents.").arg(count).arg(jobs.size()) : QString());
        return;
    }
#ifdef SPARK3D_HAS_PRINTER
    QPrinter printer(QPrinter::HighResolution);
    printer.setDocName(jobs.size() == 1 ? jobs.front().name : tr("Drawings"));
    printer.setCreator(QStringLiteral("Spark Designer"));
    QPrintDialog dialog(&printer, this);
    dialog.setOptions(QAbstractPrintDialog::PrintToFile | QAbstractPrintDialog::PrintShowPageSize);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto printed = PrintSheets(all, printer);
    QGuiApplication::restoreOverrideCursor();
    if (!printed) {
        problems.prepend(QString::fromStdString(printed.error) + QLatin1Char('.'));
    }
    report(printed ? tr("Sent %1 sheets to the printer.").arg(count) : QString());
#endif
}

} // namespace spark3d::ui::desktop
