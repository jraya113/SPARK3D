#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "part_number.hpp"
#include "ribbon_builder.hpp"
#include "spark3d/document/feature_params.hpp"

#ifdef SPARK3D_HAS_PRESENTATION
#include "spark3d/presentation/presentation_engine.hpp"
#endif

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QHeaderView>
#include <QMessageBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include <optional>

namespace spark3d::ui::desktop {

void DesktopWorkspace::BuildAssembleTab() {
    const auto large = [this](const RibbonItem& item) -> QWidget* { return MakeLargeButton(this, item); };
    const auto small = [this](const std::vector<RibbonItem>& items) -> QWidget* { return MakeSmallButtons(this, items); };
    ribbon_->addTab(
        MakeRibbonTab(
            ribbon_,
            {{tr("Component"),
              {large(CommandItem("placeButton", tr("Place"), "asm.place", tr("Adds a part that is saved in its own file"))),
               large({QStringLiteral("fastenerButton"), tr("Content\nCenter"), QStringLiteral("fastener"),
                      [this]() { OnPlaceFastener(); }, tr("Adds a standard bolt, screw, nut or washer")}),
               small({CommandItem("openPartButton", tr("Open Part"), "asm.open_part",
                                  tr("Opens the file of the selected part, to change it")),
                      CommandItem("returnToAssemblyButton", tr("Return"), "asm.return",
                                  tr("Goes back to the assembly that the part was opened from")),
                      CommandItem("replaceComponentButton", tr("Replace"), "asm.replace",
                                  tr("Puts another part in the place of the selected one"))})}},
             {tr("Pattern"),
              {small({CommandItem("assemblyPatternButton", tr("Rectangular"), "model.pattern_rect",
                                  tr("Repeats a part in rows and columns")),
                      CommandItem("assemblyCircularButton", tr("Circular"), "model.pattern_circ",
                                  tr("Repeats a part around an axis")),
                      CommandItem("assemblyMirrorButton", tr("Mirror"), "model.mirror",
                                  tr("Adds the opposite hand of a part across a plane"))})}},
             {tr("Relationships"),
              {large({QStringLiteral("constrainButton"), tr("Constrain"), QStringLiteral("constrain"),
                      [this]() { ExecuteRegistryCommand(QStringLiteral("asm.align")); },
                      tr("Holds two parts together at their faces, axes or edges<br>Shortcut: C")}),
               large(CommandItem("jointButton", tr("Joint"), "asm.joint", tr("Connects two parts so that they can still move")))}},
             {tr("Inspect"),
              {large({QStringLiteral("interferenceButton"), tr("Interference"), QStringLiteral("interference"),
                      [this]() { OnAnalyzeInterference(); }, tr("Finds bodies that overlap")})}},
             {tr("Manage"),
              {large(CommandItem("updateComponentsButton", tr("Update\nParts"), "asm.update", tr("Takes over changes that were saved in the part files"))),
               large({QStringLiteral("bomButton"), tr("Bill of\nMaterials"), QStringLiteral("bill-of-materials"),
                      [this]() { OnShowBom(); }, tr("Lists the bodies with their mass")})}}}),
        tr("Assemble"));
}

void DesktopWorkspace::OnPlaceFastener() {
    ParameterDialog dlg(tr("Content Center — Standard Fasteners"), this);
    const auto* standard = dlg.AddChoice(QStringLiteral("standard"), tr("Standard:"), {tr("ISO"), tr("ANSI")});
    const auto* type = dlg.AddChoice(QStringLiteral("type"), tr("Fastener:"),
                                     {tr("Hex Bolt"), tr("Socket Head Cap Screw"), tr("Hex Nut"), tr("Flat Washer")});
    const auto* diameter = dlg.AddLength(QStringLiteral("diameter"), tr("Nominal Dia:"), 8.0, 2.0, 48.0);
    const auto* length = dlg.AddLength(QStringLiteral("length"), tr("Length:"), 25.0, 4.0, 200.0);
    const bool onFace = selection_.kind == viewport::SelectionKind::Face;
    const QDoubleSpinBox* u = nullptr;
    const QDoubleSpinBox* v = nullptr;
    if (onFace) {
        u = dlg.AddLength(QStringLiteral("offsetU"), tr("Offset from face center, 1st direction:"), 0.0, -1000.0, 1000.0);
        v = dlg.AddLength(QStringLiteral("offsetV"), tr("Offset from face center, 2nd direction:"), 0.0, -1000.0, 1000.0);
    }
    if (!dlg.Run()) {
        return;
    }
    auto f = onFace ? OnSelectedFace(document::FeatureType::Fastener, "Fastener")
                    : NewFeature(document::FeatureType::Fastener, "Fastener");
    f.name = type->currentText().toStdString();
    f.origin = FreeSpot(2.0 * diameter->value());
    f.parameters = {{document::param::kStandard, standard->currentIndex()},
                    {document::param::kKind, type->currentIndex()},
                    {document::param::kDiameter, diameter->value()},
                    {document::param::kLength, length->value()}};
    if (onFace) {
        f.parameters[document::param::kOffsetU] = u->value();
        f.parameters[document::param::kOffsetV] = v->value();
    }
    Commit(f, tr("Placed %1, %2 mm.").arg(type->currentText()).arg(diameter->value(), 0, 'f', 1));
}

void DesktopWorkspace::OnConstrain() {
    if (HasComponents()) {
        HoldParts(document::ConstraintKind::Mate);
        return;
    }
    ParameterDialog dlg(tr("Place Constraint"), this);
    const auto* type = dlg.AddChoice(QStringLiteral("type"), tr("Constraint Type:"),
                                     {tr("Mate (face to face)"), tr("Flush (same direction)"), tr("Angle")});
    const auto faces = AddFacePair(dlg, true);
    if (!faces) {
        return;
    }
    const auto* offset = dlg.AddLength(QStringLiteral("offset"), tr("Offset (mate, flush):"), 0.0, -1000.0, 1000.0);
    const auto* angle = dlg.AddAngle(QStringLiteral("angle"), tr("Angle (angle):"), 0.0, 0.0, 180.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::Mate, "Constraint");
    faces->ApplyTo(f);
    f.parameters = {{document::param::kKind, type->currentIndex()},
                    {document::param::kOffset, offset->value()},
                    {document::param::kAngleDeg, angle->value()}};
    Commit(f, tr("Moved %1 to meet the constraint.").arg(QString::fromStdString(f.targetBodyId)));
}

void DesktopWorkspace::OnJoint() {
    if (HasComponents()) {
        HoldParts(document::ConstraintKind::Rotational);
        return;
    }
    ParameterDialog dlg(tr("Place Joint"), this);
    const auto* type = dlg.AddChoice(QStringLiteral("type"), tr("Joint Type:"),
                                     {tr("Rigid (0 DOF)"), tr("Rotational (1 DOF)"), tr("Slider (1 DOF)"), tr("Cylindrical (2 DOF)")});
    const auto faces = AddFacePair(dlg, false);
    if (!faces) {
        return;
    }
    const auto* offset = dlg.AddLength(QStringLiteral("offset"), tr("Slide (slider, cylindrical):"), 0.0, -1000.0, 1000.0);
    const auto* angle = dlg.AddAngle(QStringLiteral("angle"), tr("Turn (rotational, cylindrical):"), 0.0, -360.0, 360.0);
    if (!dlg.Run()) {
        return;
    }
    auto f = NewFeature(document::FeatureType::Joint, "Joint");
    faces->ApplyTo(f);
    f.parameters = {{document::param::kKind, type->currentIndex()},
                    {document::param::kOffset, offset->value()},
                    {document::param::kAngleDeg, angle->value()}};
    Commit(f, tr("Joined %1 to %2.")
                  .arg(QString::fromStdString(f.targetBodyId), QString::fromStdString(f.toolBodyId)));
}

void DesktopWorkspace::FacePair::ApplyTo(document::FeatureNode& f) const {
    const auto a = fixed->currentData().toStringList();
    const auto b = moving->currentData().toStringList();
    f.toolBodyId = a.at(0).toStdString();
    f.toolFaceId = a.at(1).toStdString();
    f.targetBodyId = b.at(0).toStdString();
    f.targetFaceId = b.at(1).toStdString();
}

std::optional<DesktopWorkspace::FacePair> DesktopWorkspace::AddFacePair(ParameterDialog& dialog, bool flatOnly) {
    const auto bodies = session_.ListBodies();
    if (bodies.size() < 2) {
        Refuse(tr("Add at least 2 bodies first."));
        return std::nullopt;
    }
    dialog.SetSection(ParameterDialog::Section::Input);
    FacePair pair{dialog.AddChoice(QStringLiteral("fixedFace"), tr("Face that stays:"), {}),
                  dialog.AddChoice(QStringLiteral("movingFace"), tr("Face that moves:"), {})};
    int firstOfSecondBody = 0;
    for (const auto& body : bodies) {
        const auto bodyId = QString::fromStdString(body.id);
        if (body.id == bodies[1].id) {
            firstOfSecondBody = pair.moving->count();
        }
        for (const auto& face : session_.ListFaces(body.id)) {
            const bool flat = face.info.surfaceType == kernel::FaceSurfaceType::Plane;
            const bool round = face.info.surfaceType == kernel::FaceSurfaceType::Cylinder;
            if (!flat && (flatOnly || !round)) {
                continue;
            }
            const auto faceId = QString::fromStdString(face.id);
            const auto& n = face.info.normal;
            const QString label =
                flat ? tr("%1: flat, facing (%2, %3, %4)")
                           .arg(faceId).arg(n.x, 0, 'f', 1).arg(n.y, 0, 'f', 1).arg(n.z, 0, 'f', 1)
                     : tr("%1: round").arg(faceId);
            pair.fixed->addItem(label, QStringList{bodyId, faceId});
            pair.moving->addItem(label, QStringList{bodyId, faceId});
        }
    }
    dialog.SetSection(ParameterDialog::Section::Behavior);
    pair.moving->setCurrentIndex(firstOfSecondBody);
    if (selection_.kind == viewport::SelectionKind::Face) {
        const int selected = pair.fixed->findData(
            QStringList{QString::fromStdString(selection_.bodyId), QString::fromStdString(selection_.subId)});
        if (selected >= 0) {
            pair.fixed->setCurrentIndex(selected);
            if (selection_.bodyId == bodies[1].id) {
                pair.moving->setCurrentIndex(0);
            }
        }
    }
    return pair;
}

void DesktopWorkspace::OnAnalyzeInterference() {
#ifdef SPARK3D_HAS_PRESENTATION
    const auto bodies = session_.ListBodies();
    if (bodies.size() < 2) {
        QMessageBox::information(this, tr("Analyze Interference"),
            tr("Add at least 2 solid bodies to check for interference."));
        return;
    }
    QString report;
    int collisions = 0;
    for (std::size_t i = 0; i < bodies.size(); ++i) {
        const auto si = session_.GetBodyShape(bodies[i].id);
        if (!si) continue;
        for (std::size_t j = i + 1; j < bodies.size(); ++j) {
            const auto sj = session_.GetBodyShape(bodies[j].id);
            if (!sj) continue;
            const auto res = presentation::PresentationEngine::CheckClearance(
                si.value, sj.value, bodies[i].id, bodies[j].id, 0.0);
            if (res.ok) {
                if (res.value.hasCollision) ++collisions;
                report += QString::fromStdString(res.value.message) + QLatin1Char('\n');
            }
        }
    }
    QMessageBox::information(this, tr("Analyze Interference (%1 collision(s))").arg(collisions),
                             report.isEmpty() ? tr("All bodies clear.") : report);
#else
    emit StatusMessage(tr("Presentation/BRepExtrema module unavailable."));
#endif
}

void DesktopWorkspace::OnShowBom() {
    QDialog dlg(this);
    dlg.setWindowTitle(tr("Bill of Materials — Structured"));
    dlg.resize(580, 280);
    auto* v = new QVBoxLayout(&dlg);
    auto* tbl = new QTableWidget(&dlg);
    const auto bodies = session_.ListBodies();
    tbl->setColumnCount(5);
    tbl->setHorizontalHeaderLabels({tr("Item"), tr("Part Number"), tr("Name"), tr("Volume (mm³)"),
                                      tr("Mass (kg, %1)").arg(activeMaterialName_)});
    tbl->horizontalHeader()->setStretchLastSection(true);
    tbl->setRowCount(static_cast<int>(bodies.size()));
    for (int i = 0; i < static_cast<int>(bodies.size()); ++i) {
        const auto& b = bodies[static_cast<std::size_t>(i)];
        const double massKg = b.volume * 1.0e-9 * activeMaterialDensityKgM3_;
        tbl->setItem(i, 0, new QTableWidgetItem(QString::number(i + 1)));
        tbl->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(PartNumber(b.id))));
        tbl->setItem(i, 2, new QTableWidgetItem(QString::fromStdString(b.name.empty() ? b.id : b.name)));
        tbl->setItem(i, 3, new QTableWidgetItem(QString::number(b.volume, 'f', 1)));
        tbl->setItem(i, 4, new QTableWidgetItem(QString::number(massKg, 'f', 4)));
    }
    v->addWidget(tbl);
    auto* btns = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
    connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    v->addWidget(btns);
    dlg.exec();
}

} // namespace spark3d::ui::desktop
