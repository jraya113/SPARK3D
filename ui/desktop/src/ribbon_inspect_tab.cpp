#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/section_cut.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QToolButton>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildInspectTab() {
    ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Measure"),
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
               MakeLargeButton(this, {QStringLiteral("curvatureButton"), tr("Curvature"), QStringLiteral("curvature"),
                                      [this]() { OnShowCurvature(); }, tr("Colors a body by how strongly it bends")})}}}),
        tr("Inspect"));
}

void DesktopWorkspace::OnMeasure() {
    if (!RequireBodies()) {
        return;
    }
    using viewport::SelectionKind;
    ParameterDialog panel(tr("Measure"), this);
    PickField wanted;
    wanted.request = tr("Select one or two items");
    wanted.kinds = {SelectionKind::Face, SelectionKind::Edge, SelectionKind::Body};
    wanted.many = wanted.manyBodies = wanted.mixed = wanted.optional = true;
    auto* field = panel.AddPickField(QStringLiteral("items"), tr("Items:"), wanted);
    panel.SetSection(ParameterDialog::Section::Output);
    auto* note = panel.AddNote(QStringLiteral("measurement"));
    const auto show = [this, field, note]() {
        if (field->items.size() > 2 && viewport_) {
            // The oldest makes room for the newest.
            viewport_->SetSelectedItems({field->items.end() - 2, field->items.end()});
            return; // Comes back here with two
        }
        QStringList lines;
        const auto add = [&](const std::vector<viewport::SelectionInfo>& items) {
            const auto measured = viewport::Measure(session_, items);
            for (const auto& [label, value] : measured.rows) {
                lines << tr("%1: %2").arg(label, value);
            }
            if (!measured.error.isEmpty()) {
                lines << measured.error;
            }
        };
        if (field->items.empty()) {
            for (const auto& body : session_.ListBodies()) {
                lines << QString::fromStdString(body.id);
                add({{SelectionKind::Body, body.id, {}, -1, body.id}});
            }
        } else {
            add(field->items);
        }
        note->setText(lines.join(QLatin1Char('\n')));
    };
    connect(&panel, &ParameterDialog::ValueChanged, note, show);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
    if (selection_.kind != SelectionKind::None) {
        panel.SetItems(field, {selection_});
    }
    panel.Activate(field);
    show();
    static_cast<void>(panel.Run());
    ResetPicking();
}

void DesktopWorkspace::OnSectionView() {
    if (!viewport_) {
        return;
    }
    if (viewport_->Section()) {
        viewport_->SetSection(std::nullopt);
        emit StatusMessage(tr("The model is shown whole again."));
        return;
    }
    if (!RequireBodies()) {
        return;
    }
    using viewport::SectionCut;
    using viewport::SelectionKind;
    constexpr double kReach = 100000.0;
    ParameterDialog panel(tr("Section View"), this);
    const auto offered = viewport::CutBelow(session_, selection_);
    PickField wanted;
    wanted.request = tr("Select a flat face");
    wanted.kinds = {SelectionKind::Face};
    auto* face = panel.AddPickField(QStringLiteral("face"), tr("Face:"), wanted);
    auto* plane = panel.AddChoice(QStringLiteral("plane"), tr("Plane:"),
                                  {tr("Side (YZ)"), tr("Front (XZ)"), tr("Top (XY)"), tr("Flat face")});
    auto cut = offered.value_or(viewport::MiddleCut(session_, SectionCut::Base::Front));
    plane->setCurrentIndex(static_cast<int>(cut.base));
    auto* offset = panel.AddLength(QStringLiteral("offset"), tr("Position:"), cut.offset, -kReach, kReach);
    auto* flipped = panel.AddCheck(QStringLiteral("flipped"), tr("Show the other half"), false);
    if (offered) {
        panel.SetItems(face, {selection_});
    }
    const auto show = [&]() {
        const auto base = static_cast<SectionCut::Base>(plane->currentIndex());
        const bool onFace = base == SectionCut::Base::Face;
        panel.SetShown(face->button, onFace);
        const auto below = onFace && !face->items.empty() ? viewport::CutBelow(session_, face->items.back()) : std::nullopt;
        if (onFace && !below) {
            viewport_->SetSection(std::nullopt);
            panel.SetMessage(face->items.empty() ? QString() : tr("This face is not flat."));
            cut.base = base;
            return;
        }
        panel.SetMessage({});
        const bool moved = onFace && (cut.base != base || cut.face.origin.x != below->face.origin.x ||
                                      cut.face.origin.y != below->face.origin.y || cut.face.origin.z != below->face.origin.z);
        if (moved || cut.base != base) {
            cut = onFace ? *below : viewport::MiddleCut(session_, base);
            const QSignalBlocker quiet(offset);
            offset->setValue(cut.offset);
        }
        cut.offset = offset->value();
        cut.flipped = flipped->isChecked();
        viewport_->SetSection(cut.Plane());
    };
    panel.SetCheck([this]() { return viewport_->Section() ? QString() : tr("Select a flat face"); });
    connect(&panel, &ParameterDialog::ValueChanged, plane, show);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
    show();
    if (!panel.Run()) {
        viewport_->SetSection(std::nullopt);
    }
    ResetPicking();
}

void DesktopWorkspace::OnValidate() {
    std::string error;
    if (session_.ValidateAll(&error)) {
        emit StatusMessage(tr("No faults found in the model."));
    } else {
        Refuse(QString::fromStdString(error));
    }
}

} // namespace spark3d::ui::desktop
