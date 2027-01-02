#include "annotation_commands.hpp"

#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "spark3d/mbd/component_annotations.hpp"
#include "spark3d/mbd/sketch_sizes.hpp"

#include "annotation_editing.hpp"
#include "annotation_model.hpp"
#include "parameter_dialog.hpp"
#include "ribbon_builder.hpp"
#include "sign_form.hpp"
#include "workspace_commands.hpp"
#include "spark3d/mbd/annotations.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTabWidget>
#include <QToolButton>

#include <algorithm>
#include <array>
#include <cmath>
#include <utility>

namespace spark3d::ui::desktop {

using mbd::Annotation;
using mbd::AnnotationSet;
using viewport::SelectionInfo;
using viewport::SelectionKind;

mbd::Sight SightOf(const viewport::CameraState& camera) {
    const auto minus = [](const std::array<double, 3>& a, const std::array<double, 3>& b) {
        return kernel::Vec3{a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    };
    const auto unit = [](const kernel::Vec3& v) {
        const double length = std::hypot(v.x, v.y, v.z);
        return length > 0.0 ? kernel::Vec3{v.x / length, v.y / length, v.z / length} : kernel::Vec3{0.0, 0.0, 1.0};
    };
    return {unit(minus(camera.position, camera.focalPoint)), unit({camera.viewUp[0], camera.viewUp[1], camera.viewUp[2]})};
}

AnnotationModel& AnnotationCommands::Annotations() {
    if (!annotations_ || annotations_->contentId != workspace_.session_.ContentId()) {
        annotations_ = std::make_shared<AnnotationModel>(workspace_.session_);
    }
    return *annotations_;
}

std::vector<drawing::ModelAnnotation> AnnotationCommands::ShownAnnotations() {
    const auto& model = Annotations();
    auto shown = mbd::Shown(model.InView(model.set), model.part);
    if (model.set.partsShown) {
        const auto onParts = mbd::ShownOnParts(workspace_.session_, model.part);
        shown.insert(shown.end(), onParts.begin(), onParts.end());
    }
    return shown;
}

std::vector<AnnotationCommands::AnnotationRow> AnnotationCommands::AnnotationRows() {
    std::vector<AnnotationRow> rows;
    const auto& model = Annotations();
    for (const auto& item : model.set.items) {
        AnnotationRow row;
        row.id = item.id;
        row.text = QString::fromStdString(mbd::Describe(item, model.part, model.set.standard)).simplified();
        row.hidden = item.hidden;
        row.otherView = !mbd::IsInView(item, model.representations.ActiveView());
        row.lost = std::any_of(item.on.begin(), item.on.end(), [&](const auto& on) { return !model.part.Find(on); });
        if (const auto* sign = std::get_if<drawing::Sign>(&item.content)) {
            row.kind = SignTitle(*sign);
            row.icon = std::holds_alternative<drawing::Datum>(*sign)                ? QStringLiteral("model-datum")
                       : std::holds_alternative<drawing::SurfaceTexture>(*sign)     ? QStringLiteral("model-surface")
                       : std::holds_alternative<drawing::GeometricTolerance>(*sign) ? QStringLiteral("model-tolerance")
                                                                                    : QStringLiteral("model-weld");
        } else {
            const bool isNote = std::holds_alternative<mbd::Note>(item.content);
            row.kind = isNote ? tr("Note") : tr("Size");
            row.icon = isNote ? QStringLiteral("model-note") : QStringLiteral("model-size");
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

bool AnnotationCommands::StoreAnnotations(const AnnotationSet& set, const QString& success) {
    return workspace_.Report(mbd::StoreInActiveView(workspace_.session_, set), success);
}

/// The annotations, and the sizes of sketches that show theirs.
void AnnotationCommands::ShowOnModel(std::vector<drawing::ModelAnnotation> annotations, int selected) {
    const auto sizes = mbd::SketchSizes(workspace_.session_);
    annotations.insert(annotations.end(), sizes.begin(), sizes.end());
    workspace_.viewport_->ShowAnnotations(annotations, selected);
}

/// Shows what the document holds again, after a preview.
void AnnotationCommands::RefreshAnnotations() {
    if (workspace_.viewport_) {
        const auto& model = Annotations();
        ShowOnModel(model.set.shown ? ShownAnnotations() : std::vector<drawing::ModelAnnotation>{}, selectedAnnotation_);
    }
}

SelectionInfo AnnotationCommands::ItemOf(const mbd::Reference& reference) const {
    SelectionInfo item;
    const auto find = [&](SelectionKind kind, const auto& all) {
        for (const auto& each : all) {
            if (each.id == reference.item) {
                item = {kind, reference.body, reference.item, each.currentIndex, reference.item};
            }
        }
    };
    if (reference.edge) {
        find(SelectionKind::Edge, workspace_.session_.ListEdges(reference.body));
    } else {
        find(SelectionKind::Face, workspace_.session_.ListFaces(reference.body));
    }
    return item;
}

void AnnotationCommands::SelectAnnotation(int id) {
    const auto* item = Annotations().set.Find(id);
    std::vector<SelectionInfo> items;
    if (item) {
        for (const auto& reference : item->on) {
            if (auto each = ItemOf(reference); each.kind != SelectionKind::None) {
                items.push_back(std::move(each));
            }
        }
    }
    if (workspace_.viewport_) {
        workspace_.pickedByMouse_ = false;
        workspace_.viewport_->SetSelectedItems(items); // Clears the selected annotation
    }
    selectedAnnotation_ = item ? id : 0;
    RefreshAnnotations();
    if (item) {
        emit workspace_.StatusMessage(QString::fromStdString(mbd::Describe(*item, Annotations().part, Annotations().set.standard)).simplified());
    }
}

void AnnotationCommands::DragAnnotation(int id, const kernel::Vec3& by, bool done) {
    if (ParameterDialog::Current()) {
        return;
    }
    auto set = Annotations().set;
    auto* item = set.Find(id);
    if (!item) {
        return;
    }
    item->offset = {item->offset.x + by.x, item->offset.y + by.y, item->offset.z + by.z};
    selectedAnnotation_ = id;
    if (done) {
        StoreAnnotations(set, tr("Moved the annotation."));
    } else if (workspace_.viewport_) {
        ShowOnModel(mbd::Shown(Annotations().InView(set), Annotations().part), id);
    }
}

bool AnnotationCommands::MayAnnotate() {
    if (const auto& error = Annotations().error; !error.empty()) {
        workspace_.Refuse(tr("The annotations of this document cannot be read: %1").arg(QString::fromStdString(error)));
        return false;
    }
    return workspace_.RequireBodies();
}

void AnnotationCommands::EditAnnotation(int id) {
    if (const auto* item = Annotations().set.Find(id)) {
        if (!item->weld.empty()) { // The symbol says what the weld is.
            workspace_.EditFeature(QString::fromStdString(item->weld));
            return;
        }
        EditAnnotation(Annotation(*item));
    }
}

void AnnotationCommands::OnAnnotationActivated(int id) {
    // The view must be done with the mouse before the panel opens.
    QMetaObject::invokeMethod(this, [this, id]() { ParameterDialog::RunCommand(&workspace_, [this, id]() { EditAnnotation(id); }); }, Qt::QueuedConnection);
}

void AnnotationCommands::DeleteAnnotation(int id) {
    auto set = Annotations().set;
    if (const auto* item = set.Find(id); item && !item->weld.empty()) {
        HideAnnotation(id, true); // It belongs to the weld.
        return;
    }
    if (std::erase_if(set.items, [id](const auto& item) { return item.id == id; }) > 0) {
        selectedAnnotation_ = 0;
        StoreAnnotations(set, tr("Deleted the annotation."));
    }
}

void AnnotationCommands::HideAnnotation(int id, bool hide) {
    auto set = Annotations().set;
    if (auto* item = set.Find(id)) {
        item->hidden = hide;
        StoreAnnotations(set, hide ? tr("The annotation is hidden, also on drawings.") : tr("The annotation is shown again."));
    }
}

void AnnotationCommands::EditAnnotation(Annotation item) {
    if (!MayAnnotate()) {
        return;
    }
    const auto model = annotations_; // Stays while the panel is open.
    const auto& part = model->part;
    const bool isNew = item.id == 0;
    auto set = model->set;
    if (set.items.empty()) {
        set.textHeight = mbd::SuggestTextHeight(part.Box());
    }
    if (isNew) {
        item.id = set.nextId++;
        set.items.push_back(item);
    }
    set.shown = true;
    set.Find(item.id)->hidden = false;
    item.hidden = false;
    RunAnnotationPanel(*this, std::move(item), model, set, isNew);
}

void AnnotationCommands::OnAnnotationSettings() {
    if (!MayAnnotate()) {
        return;
    }
    auto set = Annotations().set;
    if (set.items.empty()) {
        set.textHeight = mbd::SuggestTextHeight(Annotations().part.Box());
    }
    ParameterDialog panel(tr("Annotation Settings"), &workspace_);
    auto* standard = panel.AddChoice(QStringLiteral("standard"), tr("Standard:"), {QStringLiteral("ASME Y14.5-2018"), QStringLiteral("ISO")});
    standard->setCurrentIndex(static_cast<int>(set.standard));
    QStringList names;
    for (const auto value : mbd::kGeneralTolerances) {
        names << (value == mbd::GeneralTolerance::None         ? tr("None")
                  : value == mbd::GeneralTolerance::ByDecimals ? tr("By the number of decimals")
                                                              : QString::fromUtf8(mbd::GeneralToleranceText(value)));
    }
    auto* general = panel.AddChoice(QStringLiteral("general"), tr("General tolerance:"), names);
    general->setCurrentIndex(static_cast<int>(std::find(mbd::kGeneralTolerances.begin(), mbd::kGeneralTolerances.end(), set.general) -
                                              mbd::kGeneralTolerances.begin()));
    panel.AddNote(QStringLiteral("generalHelp"))
        ->setText(tr("It applies to every size without a tolerance of its own. ISO 13920 is for welded parts. "
                     "With a tolerance by the number of decimals, 5.25 has the one for X.XX. A 0 means none."));
    std::array<ValueBox*, 4> lengths{};
    const std::array labels{tr("X ±"), tr("X.X ±"), tr("X.XX ±"), tr("X.XXX ±")};
    for (std::size_t i = 0; i < lengths.size(); ++i) {
        lengths[i] = panel.AddLength(QStringLiteral("decimals%1").arg(i), labels[i], set.byDecimals.lengths[i], 0.0, 1000.0);
    }
    auto* angle = panel.AddAngle(QStringLiteral("angleTolerance"), tr("Angles ±"), set.byDecimals.angle, 0.0, 90.0);
    const auto show = [&]() {
        const bool isShown = mbd::kGeneralTolerances[static_cast<std::size_t>(general->currentIndex())] == mbd::GeneralTolerance::ByDecimals;
        for (auto* box : lengths) {
            panel.SetShown(box, isShown);
        }
        panel.SetShown(angle, isShown);
    };
    show();
    auto* height = panel.AddLength(QStringLiteral("textHeight"), tr("Letter height:"), set.textHeight, 0.01, 10000.0);
    auto* notes = panel.AddLines(QStringLiteral("generalNotes"), tr("General notes:"), QString::fromStdString(set.notes));
    notes->setToolTip(tr("About the whole part, such as how to treat edges without a size. STEP files and web pages have them too."));
    auto* partsShown = panel.AddCheck(QStringLiteral("partsShown"), tr("Show what is written on the parts"), set.partsShown);
    partsShown->setToolTip(tr("The annotations that the files of the placed parts have. STEP files and web pages always have them."));
    panel.SetShown(partsShown, set.partsShown || !mbd::ComponentAnnotations(workspace_.session_).empty());
    const auto read = [&]() {
        set.general = mbd::kGeneralTolerances[static_cast<std::size_t>(general->currentIndex())];
        for (std::size_t i = 0; i < lengths.size(); ++i) {
            set.byDecimals.lengths[i] = lengths[i]->value();
        }
        set.byDecimals.angle = angle->value();
        set.standard = static_cast<drawing::DimensionStandard>(standard->currentIndex());
        set.textHeight = height->value();
        set.partsShown = partsShown->isChecked();
        set.notes = notes->toPlainText().trimmed().toStdString();
    };
    connect(&panel, &ParameterDialog::ValueChanged, &panel, [&]() {
        read();
        show();
        if (workspace_.viewport_ && set.shown) {
            ShowOnModel(mbd::Shown(Annotations().InView(set), Annotations().part), selectedAnnotation_);
        }
    });
    if (panel.Run()) {
        read();
        StoreAnnotations(set, tr("Changed the settings of the annotations."));
    }
    RefreshAnnotations();
}

void AnnotationCommands::OnShowAnnotations() {
    if (!MayAnnotate()) {
        return;
    }
    auto set = Annotations().set;
    if (set.items.empty()) {
        emit workspace_.StatusMessage(tr("The model has no annotations yet."));
        return;
    }
    set.shown = !set.shown;
    StoreAnnotations(set, set.shown ? tr("The annotations are shown.") : tr("The annotations are hidden in the 3D view. Drawings still show them."));
}

void AnnotationCommands::BuildAnnotateTab() {
    const auto command = [this](const char* name, const QString& text, const char* icon, const QString& tip, auto run) {
        return RibbonItem{QString::fromLatin1(name), text, QString::fromLatin1(icon),
                          [this, run]() { ParameterDialog::RunCommand(&workspace_, run); }, tip};
    };
    const auto add = [this, command](const char* name, const QString& text, const char* icon, const QString& tip, auto content) {
        return command(name, text, icon, tip, [this, content]() {
            Annotation item;
            item.content = content();
            EditAnnotation(std::move(item));
        });
    };
    using drawing::Sign;
    auto* size = MakeLargeButton(&workspace_, add("modelSizeButton", tr("Size"), "model-size", tr("Writes a size with its tolerance on the model"),
                                                  []() { return mbd::Size{}; }));
    auto* hole = MakeLargeButton(&workspace_, add("holeCalloutButton", tr("Hole\nCallout"), "model-hole",
                                                  tr("Writes the diameter, depth, counterbore, countersink and thread of a hole as one size"), []() {
                                                      mbd::Size whole;
                                                      whole.kind = mbd::SizeKind::Diameter;
                                                      whole.wholeHole = true;
                                                      return whole;
                                                  }));
    auto* note = MakeLargeButton(&workspace_, add("modelNoteButton", tr("Note"), "model-note", tr("Writes a text with an arrow on the model"),
                                                  []() { return mbd::Note{}; }));
    auto* datum = MakeLargeButton(&workspace_, add("modelDatumButton", tr("Datum"), "model-datum", tr("Names a face or a hole that tolerances refer to"),
                                                   [this]() { return Sign(drawing::Datum{mbd::NextDatumLetter(Annotations().set)}); }));
    auto* tolerance = MakeLargeButton(&workspace_, add("modelToleranceButton", tr("Geometric\nTolerance"), "model-tolerance",
                                                       tr("Limits the form, the direction or the place of a face or a hole"),
                                                       []() { return Sign(drawing::GeometricTolerance{}); }));
    auto* surface = MakeLargeButton(&workspace_, add("modelSurfaceButton", tr("Surface\nTexture"), "model-surface", tr("Says how smooth a face has to be"),
                                                     []() { return Sign(drawing::SurfaceTexture{}); }));
    auto* weld = MakeLargeButton(&workspace_, add("modelWeldButton", tr("Weld\nSymbol"), "model-weld", tr("Says how the parts are welded at an edge or a face"),
                                                  []() { return Sign(drawing::Weld{}); }));
    auto* check = MakeLargeButton(&workspace_, command("checkAnnotationsButton", tr("Check"), "annotation-check",
                                                       tr("Looks for annotations that are missing, wrong or in conflict"), [this]() { OnCheckAnnotations(); }));
    auto* stackUp = MakeLargeButton(&workspace_, command("stackUpButton", tr("Tolerance\nStack-up"), "stack-up",
                                                         tr("Works out how far a gap, distance or angle can be off, through all sizes and parts between"), [this]() { OnStackUp(); }));
    auto* byRules = MakeLargeButton(&workspace_, command("annotateByRulesButton", tr("Annotate\nby Rules"), "annotation-rules",
                                                         tr("Writes sizes, tolerances and datums on a part by the rules of your company"), [this]() { OnAnnotateByRules(); }));
    auto* others = MakeSmallButtons(
        &workspace_, {command("suggestTolerancesButton", tr("Suggest"), "tolerance-advice", tr("Suggests datums and geometric tolerances for a part"),
                              [this]() { OnSuggestTolerances(); }),
                      command("annotationSettingsButton", tr("Settings"), "annotation-settings", tr("Sets the general tolerance and the size of the letters"),
                              [this]() { OnAnnotationSettings(); }),
                      command("showAnnotationsButton", tr("Show or Hide"), "annotations-show", tr("Shows or hides all annotations in the 3D view"),
                              [this]() { OnShowAnnotations(); })});
    auto* newView = MakeLargeButton(&workspace_, command("newAnnotationViewButton", tr("New\nView"), "annotation-view",
                                                         tr("Keeps the camera, the section and some of the annotations under a name"),
                                                         [this]() { workspace_.commands_->annotationViews.OnNewView(); }));
    auto* inView = MakeLargeButton(&workspace_, command("annotationsInViewButton", tr("Choose\nfor View"), "annotation-view-edit",
                                                        tr("Chooses which annotations the view that is shown has"),
                                                        [this]() { workspace_.commands_->annotationViews.OnChooseAnnotations(); }));
    auto* control = MakeLargeButton(&workspace_, command("checkControlButton", tr("Open\nFaces"), "annotation-control",
                                                         tr("Colors the faces whose size or place no annotation gives"),
                                                         [this]() { workspace_.commands_->annotationReports.OnCheckControl(); }));
    auto* webPage = MakeLargeButton(&workspace_, command("modelWebPageButton", tr("Web\nPage"), "model-web-page",
                                                         tr("Saves the model with its annotations as one file that every web browser opens"),
                                                         [this]() { workspace_.commands_->annotationReports.OnSaveWebPage(); }));
    auto* inspection = MakeLargeButton(&workspace_, command("inspectionListButton", tr("Inspection\nList"), "inspection-list",
                                                            tr("Numbers what has to be measured, and saves it as a table or a QIF file"),
                                                            [this]() { workspace_.commands_->annotationReports.OnInspectionList(); }));
    workspace_.modelAnnotateTabIndex_ = workspace_.ribbon_->addTab(MakeRibbonTab(workspace_.ribbon_, {{tr("Sizes"), {size, hole, note}, true},
                                                                                                      {tr("Tolerances"), {datum, tolerance, surface}, true},
                                                                                                      {tr("Welding"), {weld}},
                                                                                                      {tr("Analyze"), {check, control, stackUp}, true},
                                                                                                      {tr("Views"), {newView, inView}},
                                                                                                      {tr("Publish"), {webPage, inspection}},
                                                                                                      {tr("Manage"), {byRules, others}}}),
                                                                   tr("Annotate"));
}

} // namespace spark3d::ui::desktop
