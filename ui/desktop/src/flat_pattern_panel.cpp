// Flat Pattern. The part unfolds in the 3D view and stays flat while the panel
// is open.
#include "flat_drawing.hpp"
#include "flat_sheet_view.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/sheet_metal_body.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSlider>
#include <QTableWidget>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <memory>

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

} // namespace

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
    ParameterDialog panel(tr("Flat Pattern"), this);
    panel.AddNote(QStringLiteral("flatPatternSize"))
        ->setText(tr("%1 × %2, %3 thick, %4")
                      .arg(viewport::LengthText(sheet.lengthMm, unit, 2), viewport::LengthText(sheet.widthMm, unit, 2),
                           viewport::LengthText(sheet.thicknessMm, unit, 2), viewport::AreaText(sheet.areaMm2, unit, 1)));

    auto* drawing = new FlatDrawing(sheet, &panel);
    panel.AddWidget(drawing);

    constexpr int kSteps = 1000;
    auto* row = new QWidget(&panel);
    auto* rowLayout = new QHBoxLayout(row);
    rowLayout->setContentsMargins(0, 0, 0, 0);
    auto* slider = new QSlider(Qt::Horizontal, row);
    slider->setObjectName(QStringLiteral("unfolded"));
    slider->setRange(0, kSteps);
    slider->setPageStep(kSteps / 10);
    slider->setAccessibleName(tr("How far the part is unfolded"));
    slider->setToolTip(tr("Drag to fold and unfold the part"));
    rowLayout->addWidget(new QLabel(tr("Folded"), row));
    rowLayout->addWidget(slider, 1);
    rowLayout->addWidget(new QLabel(tr("Flat"), row));
    panel.AddWidget(row);

    auto* table = AddBendTable(panel, sheet.bends, unit);
    panel.AddWidget(table);
    auto* details = panel.AddNote(QStringLiteral("bendDetails"));
    connect(panel.AddButton(QStringLiteral("saveFlatPattern"), tr("Export DXF…")), &QPushButton::clicked, &panel,
            [this, &sheet]() { SaveFlatPattern(sheet); });
    panel.SetShown(row, viewport_ && motion.ok && !sheet.bends.empty());
    panel.SetShown(table, !sheet.bends.empty());
    details->setText(sheet.bends.empty() ? tr("This part has no bends.") : tr("Select a bend to see its values."));
    details->setMinimumHeight(sheet.bends.empty() ? 0 : 3 * details->fontMetrics().lineSpacing()); // For the values
    if (!motion) {
        panel.SetMessage(QString::fromStdString(motion.error));
    } else if (sheet.lostMarks > 0) {
        panel.SetMessage(tr("%n forming line(s) no longer lie on a flat face and are left out.", nullptr, sheet.lostMarks));
    }

    std::unique_ptr<FlatSheetView> flat;
    if (viewport_ && motion) {
        flat = std::make_unique<FlatSheetView>(
            *viewport_, panel, *body, sheet, std::move(motion.value),
            [this](const viewport::CameraState& camera) { return InProjection(camera); }, viewOptions_.animate);
        connect(flat.get(), &FlatSheetView::Moved, slider, [slider](double at) {
            const QSignalBlocker quiet(slider);
            slider->setValue(static_cast<int>(std::lround(at * kSteps)));
        });
        connect(slider, &QSlider::valueChanged, flat.get(),
                [view = flat.get()](int value) { view->ShowAt(static_cast<double>(value) / kSteps); });
        // The panel gets its place when it is shown, and the sheet has to fit
        // beside it.
        QTimer::singleShot(0, flat.get(), &FlatSheetView::Unfold);
    }
    connect(table, &QTableWidget::currentCellChanged, &panel, [&](int current) {
        if (current < 0) {
            return;
        }
        const auto& bend = sheet.bends[static_cast<std::size_t>(current)];
        details->setText(bend.isMark ? tr("A line for forming. It does not change the size of the flat sheet.")
                                     : tr("K-factor: %1\nBend allowance: %2\nBend deduction: %3")
                                           .arg(bend.kFactor, 0, 'f', 2)
                                           .arg(viewport::LengthText(bend.bendAllowanceMm, unit),
                                                viewport::LengthText(bend.bendDeductionMm, unit)));
        drawing->Highlight(current);
        if (flat) {
            flat->Highlight(current);
        }
    });
    connect(drawing, &FlatDrawing::Picked, table, [table](int bend) { table->setCurrentCell(bend, 0); });
    panel.SetOnlyButton(tr("Fold Back"), [&panel, &flat]() {
        if (flat) {
            flat->Fold([&panel]() { panel.accept(); });
        } else {
            panel.accept();
        }
    });
    // Another part is not what lies there flat.
    connect(this, &DesktopWorkspace::DocumentMutated, &panel, &QDialog::reject);
    static_cast<void>(panel.Run());
}

} // namespace spark3d::ui::desktop
