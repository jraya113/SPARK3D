// Flat Pattern. The part unfolds in the 3D view and stays flat while the panel
// is open.
#include "flat_drawing.hpp"
#include "file_dialogs.hpp"
#include "flat_pattern_tab.hpp"
#include "flat_sheet_view.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "view_cube_controller.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/sheetmetal/sheet_check.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QScopeGuard>
#include <QSignalBlocker>
#include <QSlider>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>

namespace spark3d::ui::desktop {

namespace {

QTableWidget* AddBendTable(
    ParameterDialog& panel, const std::vector<sheetmetal::FlatBend>& bends, document::LengthUnit unit) {
    auto* table = new QTableWidget(static_cast<int>(bends.size()), 4, &panel);
    table->setObjectName(QStringLiteral("bendTable"));
    table->setHorizontalHeaderLabels({DesktopWorkspace::tr("Bend"), DesktopWorkspace::tr("Direction"),
                                      DesktopWorkspace::tr("Angle"), DesktopWorkspace::tr("Radius")});
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->verticalHeader()->hide();
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int row = 0; row < table->rowCount(); ++row) {
        const auto& bend = bends[static_cast<std::size_t>(row)];
        const QStringList cells{QString::fromStdString(bend.id),
                                bend.up ? DesktopWorkspace::tr("Up") : DesktopWorkspace::tr("Down"),
                                DesktopWorkspace::tr("%1°").arg(bend.angleDeg, 0, 'f', 1),
                                viewport::LengthText(bend.radiusMm, unit, 2)};
        for (int column = 0; column < cells.size(); ++column) {
            table->setItem(row, column, new QTableWidgetItem(cells[column]));
        }
    }
    constexpr int kMostRows = 8;
    const int rows = std::min(kMostRows, table->rowCount());
    table->setFixedHeight(table->horizontalHeader()->sizeHint().height() +
                          rows * table->verticalHeader()->defaultSectionSize() + 4);
    return table;
}

/// The bends for a spreadsheet, with plain numbers in the unit of the document.
QByteArray BendsAsCsv(const std::vector<sheetmetal::FlatBend>& bends, document::LengthUnit unit) {
    const QString in = QString::fromUtf8(document::SymbolOf(unit));
    const auto length = [unit](double mm) { return QString::number(mm / document::MillimetersIn(unit), 'f', 4); };
    QStringList lines{QStringList{DesktopWorkspace::tr("Bend"), DesktopWorkspace::tr("Direction"), DesktopWorkspace::tr("Angle (°)"),
                                  DesktopWorkspace::tr("Radius (%1)").arg(in), DesktopWorkspace::tr("K-factor"),
                                  DesktopWorkspace::tr("Bend allowance (%1)").arg(in), DesktopWorkspace::tr("Bend deduction (%1)").arg(in)}
                          .join(QLatin1Char(','))};
    for (const auto& bend : bends) {
        QString name = QString::fromStdString(bend.id);
        // A spreadsheet would run a name that looks like a formula.
        if (!name.isEmpty() && QStringLiteral("=+-@\t\r").contains(name.front())) {
            name.prepend(QLatin1Char('\''));
        }
        name = QLatin1Char('"') + name.replace(QLatin1Char('"'), QStringLiteral("\"\"")) + QLatin1Char('"');
        lines << QStringList{name,
                             bend.up ? DesktopWorkspace::tr("Up") : DesktopWorkspace::tr("Down"),
                             QString::number(bend.angleDeg, 'f', 2),
                             length(bend.radiusMm),
                             QString::number(bend.kFactor, 'f', 3),
                             bend.isMark ? QString() : length(bend.bendAllowanceMm),
                             bend.isMark ? QString() : length(bend.bendDeductionMm)}
                     .join(QLatin1Char(','));
    }
    // Excel only reads UTF-8 when the file starts with this mark.
    return "\xEF\xBB\xBF" + lines.join(QStringLiteral("\r\n")).toUtf8() + "\r\n";
}

QString ConcernsText(const sheetmetal::FlatPattern& sheet, document::LengthUnit unit) {
    const auto concerns = sheetmetal::CheckFlatSheet(sheet);
    if (concerns.empty()) {
        return DesktopWorkspace::tr("No tight bends, and no holes too close to a bend.");
    }
    QStringList lines;
    for (const auto& concern : concerns) {
        const QString text = concern.kind == sheetmetal::SheetConcern::Kind::TightBend
                                 ? DesktopWorkspace::tr("%1: the radius of %2 is smaller than the thickness of %3, so the sheet can crack.")
                                 : DesktopWorkspace::tr("%1: a hole is %2 from the middle of the bend and can lose its shape. Keep at least %3.");
        lines << text.arg(QString::fromStdString(sheet.bends[static_cast<std::size_t>(concern.bend)].id),
                          viewport::LengthText(concern.isMm, unit, 2), viewport::LengthText(concern.leastMm, unit, 2));
    }
    constexpr int kMostLines = 6;
    if (const auto more = lines.size() - kMostLines; more > 0) {
        lines = lines.first(kMostLines);
        lines << DesktopWorkspace::tr("And %n more.", nullptr, static_cast<int>(more));
    }
    return lines.join(QLatin1Char('\n'));
}

} // namespace

/// The panel with the flat pattern of a part
class FlatPatternPanel {
public:
    FlatPatternPanel(DesktopWorkspace& workspace, const std::optional<std::string>& body, const sheetmetal::FlatPattern& sheet,
                     kernel::Result<sheetmetal::SheetMotion>& motion, document::LengthUnit unit)
        : workspace_(workspace), body_(body), sheet_(sheet), motion_(motion), unit_(unit) {}

    void Run();

private:
    void AddSlider();
    void OnRow(int current);
    void FoldBack();
    void SaveBends();

    DesktopWorkspace& workspace_;
    const std::optional<std::string>& body_;
    const sheetmetal::FlatPattern& sheet_;
    kernel::Result<sheetmetal::SheetMotion>& motion_;
    document::LengthUnit unit_;
    ParameterDialog panel_{DesktopWorkspace::tr("Flat Pattern"), &workspace_};
    FlatDrawing* drawing_ = nullptr;
    int kSteps_ = 1000;
    QWidget* row_ = nullptr;
    QSlider* slider_ = nullptr;
    QLabel* details_ = nullptr;
    std::unique_ptr<FlatSheetView> flat_;
};

void FlatPatternPanel::Run() {
    panel_.AddNote(QStringLiteral("flatPatternSize"))
        ->setText(DesktopWorkspace::tr("%1 × %2, %3 thick, %4")
                      .arg(viewport::LengthText(sheet_.lengthMm, unit_, 2), viewport::LengthText(sheet_.widthMm, unit_, 2),
                           viewport::LengthText(sheet_.thicknessMm, unit_, 2), viewport::AreaText(sheet_.areaMm2, unit_, 1)));

    drawing_ = new FlatDrawing(sheet_, &panel_);
    panel_.AddWidget(drawing_);

    AddSlider();

    auto* table = AddBendTable(panel_, sheet_.bends, unit_);
    panel_.AddWidget(table);
    details_ = panel_.AddNote(QStringLiteral("bendDetails"));
    QObject::connect(panel_.AddButton(QStringLiteral("saveFlatPattern"), DesktopWorkspace::tr("Export DXF…")), &QPushButton::clicked, &panel_,
                     [this]() { workspace_.SaveFlatPattern(sheet_); });
    panel_.SetShown(row_, workspace_.viewport_ && motion_.ok && !sheet_.bends.empty());
    panel_.SetShown(table, !sheet_.bends.empty());
    details_->setText(sheet_.bends.empty() ? DesktopWorkspace::tr("This part has no bends.")
                                           : DesktopWorkspace::tr("Select a bend to see its values."));
    details_->setMinimumHeight(sheet_.bends.empty() ? 0 : 3 * details_->fontMetrics().lineSpacing()); // For the values
    if (!motion_) {
        panel_.SetMessage(QString::fromStdString(motion_.error));
    } else if (sheet_.lostMarks > 0) {
        panel_.SetMessage(DesktopWorkspace::tr("%n forming line(s) no longer lie on a flat face and are left out.", nullptr, sheet_.lostMarks));
    }

    if (workspace_.viewport_ && motion_) {
        flat_ = std::make_unique<FlatSheetView>(
            *workspace_.viewport_, panel_, *body_, sheet_, std::move(motion_.value),
            [this](const viewport::CameraState& camera) { return workspace_.viewCube_->InProjection(camera); },
            workspace_.viewCube_->Options().animate);
        QObject::connect(flat_.get(), &FlatSheetView::Moved, slider_, [this, slider = slider_](double at) {
            const QSignalBlocker quiet(slider);
            slider->setValue(static_cast<int>(std::lround(at * kSteps_)));
        });
        QObject::connect(slider_, &QSlider::valueChanged, flat_.get(),
                         [this, view = flat_.get()](int value) { view->ShowAt(static_cast<double>(value) / kSteps_); });
        // The panel gets its place when it is shown, and the sheet has to fit
        // beside it.
        QTimer::singleShot(0, flat_.get(), &FlatSheetView::Unfold);
    }
    QObject::connect(table, &QTableWidget::currentCellChanged, &panel_, [this](int current) { OnRow(current); });
    QObject::connect(drawing_, &FlatDrawing::Picked, table, [table](int bend) { table->setCurrentCell(bend, 0); });
    panel_.SetOnlyButton(DesktopWorkspace::tr("Fold Back"), [this]() { FoldBack(); });
    auto* tab = FlatPatternTab::Of(*workspace_.ribbon_);
    const auto closesTab = qScopeGuard([tab]() { tab->Close(); });
    tab->Open({[this]() { SaveBends(); }, [this, unit = unit_]() { panel_.SetMessage(ConcernsText(sheet_, unit)); },
               [this]() { workspace_.SaveFlatPattern(sheet_); }, [this]() { FoldBack(); }},
              !sheet_.bends.empty());
    // Another part is not what lies there flat.
    QObject::connect(&workspace_, &DesktopWorkspace::DocumentMutated, &panel_, &QDialog::reject);
    static_cast<void>(panel_.Run());
}

void FlatPatternPanel::AddSlider() {
    row_ = new QWidget(&panel_);
    auto* rowLayout = new QHBoxLayout(row_);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    slider_ = new QSlider(Qt::Horizontal, row_);
    slider_->setObjectName(QStringLiteral("unfolded"));
    slider_->setRange(0, kSteps_);
    slider_->setPageStep(kSteps_ / 10);
    slider_->setAccessibleName(DesktopWorkspace::tr("How far the part is unfolded"));
    slider_->setToolTip(DesktopWorkspace::tr("Drag to fold and unfold the part"));
    rowLayout->addWidget(new QLabel(DesktopWorkspace::tr("Folded"), row_));
    rowLayout->addWidget(slider_, 1);
    rowLayout->addWidget(new QLabel(DesktopWorkspace::tr("Flat"), row_));
    panel_.AddWidget(row_);
}

void FlatPatternPanel::OnRow(int current) {
    if (current < 0) {
        return;
    }
    const auto& bend = sheet_.bends[static_cast<std::size_t>(current)];
    details_->setText(bend.isMark ? DesktopWorkspace::tr("A line for forming. It does not change the size of the flat sheet.")
                                  : DesktopWorkspace::tr("K-factor: %1\nBend allowance: %2\nBend deduction: %3")
                                        .arg(bend.kFactor, 0, 'f', 2)
                                        .arg(viewport::LengthText(bend.bendAllowanceMm, unit_),
                                             viewport::LengthText(bend.bendDeductionMm, unit_)));
    drawing_->Highlight(current);
    if (flat_) {
        flat_->Highlight(current);
    }
}

void FlatPatternPanel::FoldBack() {
    if (flat_) {
        flat_->Fold([this]() { panel_.accept(); });
    } else {
        panel_.accept();
    }
}

void FlatPatternPanel::SaveBends() {
    const QString file =
        files::SaveFileName(&panel_, DesktopWorkspace::tr("Save Bend Table"),
                            workspace_.documentName_ + QStringLiteral(" bends.csv"), DesktopWorkspace::tr("CSV Files (*.csv)"));
    if (!file.isEmpty()) {
        workspace_.ReportFile(WritePickedText(file, BendsAsCsv(sheet_.bends, unit_)),
                              DesktopWorkspace::tr("Saved the bend table: %1").arg(ShownFile(file)));
    }
}

void DesktopWorkspace::OnShowFlatPattern() {
    const auto body = TargetBody(tr("Select a sheet metal part"));
    if (!body) {
        return;
    }
    const auto pattern = document::FlatPatternOf(session_, *body);
    if (!pattern) {
        Refuse(QString::fromStdString(pattern.error));
        return;
    }
    const auto& sheet = pattern.value;
    auto motion = document::UnfoldingOf(session_, *body);
    ClearError();

    const auto unit = Unit();
    FlatPatternPanel(*this, body, sheet, motion, unit).Run();
}

} // namespace spark3d::ui::desktop
