#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/kernel/surface_heal.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/section_cut.hpp"

#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QGuiApplication>
#include <QLabel>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QToolButton>

#include <algorithm>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildInspectTab() {
    std::vector<QWidget*> compare;
#ifdef SPARK3D_HAS_FIND_SIMILAR
    compare.push_back(MakeLargeButton(this, {QStringLiteral("findSimilarButton"), tr("Find\nSimilar"), QStringLiteral("find-similar"),
                                             [this]() { OnFindSimilar(); }, tr("Looks in a vault or a folder for parts of the same form")}));
#endif
    std::vector<RibbonGroup> groups{
            {tr("Measure"),
              {MakeLargeButton(this, CommandItem("measureButton", tr("Measure"), "tools.measure",
                                                 tr("Sizes of a body, face or edge, or the distance and angle between two"))),
               MakeLargeButton(this, {QStringLiteral("massPropertiesButton"), tr("Mass\nProperties"), QStringLiteral("mass-properties"),
                                      [this]() { OnMassProperties(); }, tr("Mass, center of mass and moments of inertia")})}},
             {tr("Analysis"),
              {MakeLargeButton(this, {QStringLiteral("validateButton"), tr("Check\nModel"), QStringLiteral("validate"),
                                      [this]() { OnValidate(); }, tr("Looks for faults in the geometry")}),
               MakeLargeButton(this, {QStringLiteral("draftAnalysisButton"), tr("Draft\nAnalysis"), QStringLiteral("draft-analysis"),
                                      [this]() { OnCheckDraft(); }, tr("Shows which walls come out of a mold, and undercuts")}),
               MakeLargeButton(this, {QStringLiteral("wallThicknessButton"), tr("Wall\nThickness"), QStringLiteral("wall-thickness"),
                                      [this]() { OnCheckThickness(); }, tr("Shows where walls are too thin or too thick")}),
               MakeLargeButton(this, {QStringLiteral("zebraButton"), tr("Zebra\nStripes"), QStringLiteral("zebra-stripes"),
                                      [this]() { OnShowStripes(); }, tr("Shows whether faces go over into each other smoothly")}),
               MakeLargeButton(this, {QStringLiteral("smoothnessButton"), tr("Edge\nSmoothness"), QStringLiteral("edge-smoothness"),
                                      [this]() { OnCheckSmoothness(); }, tr("Finds gaps and sharp edges between faces")}),
               MakeLargeButton(this, {QStringLiteral("curvatureButton"), tr("Curvature"), QStringLiteral("curvature"),
                                      [this]() { OnShowCurvature(); }, tr("Colors a body by how strongly it bends")}),
               MakeLargeButton(this, {QStringLiteral("combButton"), tr("Curvature\nComb"), QStringLiteral("curvature-comb"),
                                      [this]() { OnShowCombs(); }, tr("Shows along edges and sketches how strongly they bend")}),
               MakeLargeButton(this, {QStringLiteral("reflectionButton"), tr("Reflection"), QStringLiteral("reflection-check"),
                                      [this]() { OnShowReflection(); }, tr("Lets a body mirror lamps or a landscape, which shows faults in its shape")})}},
             {tr("Review"),
              {MakeSmallButtons(this, {{QStringLiteral("modelRulesButton"), tr("Model Rules"), QStringLiteral("model-rules"),
                                        [this]() { OnCheckRules(); }, tr("Checks the model against your own rules or those of your company")},
                                       {QStringLiteral("compareVersionsButton"), tr("Compare Versions"), QStringLiteral("compare-versions"),
                                        [this]() { OnCompareVersions(); }, tr("Shows what is different from another version of this model")},
                                       {QStringLiteral("costButton"), tr("Cost Estimate"), QStringLiteral("cost-estimate"),
                                        [this]() { OnEstimateCost(); }, tr("Works out roughly what a part costs to make")}})}},
             {tr("3D Printing"),
              {MakeSmallButtons(this, {{QStringLiteral("overhangButton"), tr("Overhang Analysis"), QStringLiteral("overhang"),
                                        [this]() { OnCheckOverhang(); }, tr("Shows which places need support in a 3D printer, and how the part stands best")},
                                       {QStringLiteral("sendToPrinterButton"), tr("Send to 3D Printing"), QStringLiteral("send-to-printer"),
                                        [this]() { OnSendToPrinter(); }, tr("Opens the part in the program of your 3D printer")}})}}};
    if (!compare.empty()) {
        groups.push_back({tr("Compare"), compare});
    }
    ribbon_->addTab(MakeRibbonTab(ribbon_, groups), tr("Inspect"));
}

void DesktopWorkspace::OnMeasure() {
    if (!RequireBodies()) {
        return;
    }
    using viewport::SelectionKind;
    using Quantity = viewport::Measurement::Quantity;
    ParameterDialog panel(tr("Measure"), this);
    PickField wanted;
    wanted.request = tr("Select one or two items");
    wanted.kinds = {SelectionKind::Face, SelectionKind::Edge, SelectionKind::Vertex, SelectionKind::Body};
    wanted.many = wanted.manyBodies = wanted.mixed = wanted.optional = true;
    auto* field = panel.AddPickField(QStringLiteral("items"), tr("Items:"), wanted);
    panel.SetSection(ParameterDialog::Section::Output);
    auto* note = panel.AddNote(QStringLiteral("measurement"));
    auto* addButton = panel.AddButton(QStringLiteral("addToTotal"), tr("Add to Total"));
    auto* clearButton = panel.AddButton(QStringLiteral("clearTotal"), tr("Clear Total"));
    auto* copyButton = panel.AddButton(QStringLiteral("copyMeasurement"), tr("Copy"));
    auto* totalNote = panel.AddNote(QStringLiteral("total"));

    viewport::Measurement::Row main; // What the total takes
    Quantity counted = Quantity::None;
    double total = 0.0;
    int count = 0;
    const auto showTotal = [&]() {
        totalNote->setText(count == 0 ? QString()
                                      : tr("Total of %1: %2").arg(count).arg(viewport::QuantityText(counted, total, document::UnitOf(session_))));
        clearButton->setEnabled(count > 0);
        addButton->setEnabled(main.quantity != Quantity::None && (count == 0 || main.quantity == counted));
        addButton->setToolTip(count > 0 && main.quantity != Quantity::None && main.quantity != counted
                                  ? tr("The total has values of another kind. Clear it first.")
                                  : tr("Adds the first value to a running total"));
    };
    const auto show = [&, this]() {
        if (field->items.size() > 2 && viewport_) {
            // The oldest makes room for the newest.
            viewport_->SetSelectedItems({field->items.end() - 2, field->items.end()});
            return; // Comes back here with two
        }
        QStringList lines;
        main = {};
        const auto add = [&](const std::vector<viewport::SelectionInfo>& items) {
            const auto measured = viewport::Measure(session_, items);
            for (const auto& row : measured.rows) {
                lines << tr("%1: %2").arg(row.label, row.value);
                if (main.quantity == Quantity::None) {
                    main = row;
                }
            }
            if (!measured.error.isEmpty()) {
                lines << measured.error;
            }
        };
        if (field->items.empty()) {
            for (const auto& body : session_.ListBodies()) {
                lines << NameOfPart(body.id);
                add({{SelectionKind::Body, body.id, {}, -1, body.id}});
            }
            main = {};
        } else {
            add(field->items);
        }
        note->setText(lines.join(QLatin1Char('\n')));
        showTotal();
    };
    connect(addButton, &QPushButton::clicked, note, [&, this]() {
        counted = main.quantity;
        total += main.number;
        ++count;
        SelectItems({}); // Ready for the next one
        showTotal();
    });
    connect(clearButton, &QPushButton::clicked, note, [&]() {
        counted = Quantity::None;
        total = 0.0;
        count = 0;
        showTotal();
    });
    connect(copyButton, &QPushButton::clicked, note, [this, note, totalNote]() {
        QGuiApplication::clipboard()->setText(totalNote->text().isEmpty() ? note->text() : note->text() + QLatin1Char('\n') + totalNote->text());
        emit StatusMessage(tr("Copied."));
    });
    connect(&panel, &ParameterDialog::ValueChanged, note, show);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
    if (field->Takes(selection_.kind)) {
        panel.SetItems(field, selectedItems_.size() == 2 ? selectedItems_ : std::vector{selection_});
    }
    panel.Activate(field);
    show();
    static_cast<void>(panel.Run());
    ResetPicking();
}

void DesktopWorkspace::MeasureInto(ParameterDialog& panel, ValueBox& box) {
    using viewport::SelectionKind;
    using viewport::ValueKind;
    if (&panel != ParameterDialog::Current()) {
        return;
    }
    const auto kind = !box.IsLength()                                                       ? ValueKind::Angle
                      : box.objectName().contains(QLatin1String("radius"), Qt::CaseInsensitive) ? ValueKind::Radius
                                                                                            : ValueKind::Length;
    PickField wanted;
    wanted.request = kind == ValueKind::Angle ? tr("Measure: click an arc, or two items with an angle between them. Esc goes back.")
                                              : tr("Measure: click an edge, or two items with a distance between them. Esc goes back.");
    wanted.kinds = {SelectionKind::Face, SelectionKind::Edge, SelectionKind::Vertex};
    wanted.many = wanted.manyBodies = wanted.mixed = wanted.optional = true;
    panel.Borrow(wanted, [this, &panel, &box, kind](const std::vector<viewport::SelectionInfo>& items) {
        if (const auto value = viewport::ValueOf(session_, items, kind)) {
            box.setValue(*value);
        } else if (items.size() > 1) {
            emit StatusMessage(tr("These two have no such value."));
        }
        if (items.size() > 1) {
            panel.GiveBack();
        }
    });
    disconnect(&panel, &ParameterDialog::PickingEnded, this, nullptr);
    connect(&panel, &ParameterDialog::PickingEnded, this, [this]() {
        showingPicks_ = true;
        SelectItems({});
        showingPicks_ = false;
        ResetPicking();
        ShowPrompt();
    });
    ShowPickField(*panel.ActiveField());
    if (viewport_) {
        viewport_->setFocus(); // For Esc
    }
}

void DesktopWorkspace::OnValidate() {
    if (!OnTablet() && !session_.ListBodies().empty()) {
        ShowFaults();
        return;
    }
    std::string error;
    if (!session_.ValidateAll(&error)) {
        Refuse(QString::fromStdString(error));
        return;
    }
    for (const auto& body : session_.ListBodies()) {
        const auto shape = session_.GetBodyShape(body.id);
        const auto faults = kernel::FindFaults({shape.value}, 0.0);
        if (std::ranges::count(faults.value, kernel::FaultKind::LineTouch, &kernel::Fault::kind) > 0) {
            Refuse(tr("Parts of %1 touch only along a line. Such a part cannot be made. Let them overlap, or move them apart.").arg(NameOfPart(body.id)));
            return;
        }
        if (std::ranges::count(faults.value, kernel::FaultKind::EmptyWall, &kernel::Fault::kind) > 0) {
            Refuse(tr("%1 has a wall without thickness: a round face just reaches another face. Move it, or change its size.").arg(NameOfPart(body.id)));
            return;
        }
    }
    emit StatusMessage(tr("No faults found in the model."));
}

} // namespace spark3d::ui::desktop
