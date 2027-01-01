// Keeps features in a file and puts them onto other parts. See saved_feature.hpp.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "document_address.hpp"
#include "file_dialogs.hpp"
#include "file_path.hpp"
#include "own_files.hpp"
#include "parameter_dialog.hpp"
#include "parameter_units.hpp"
#include "picked_file.hpp"
#include "settings.hpp"
#include "spark3d/document/datums.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/parameter_notes.hpp"
#include "spark3d/document/saved_feature.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QComboBox>
#include <QDir>
#include <QElapsedTimer>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLineEdit>
#include <QListWidget>
#include <QSignalBlocker>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

using document::FeatureType;
using kernel::Vec3;

constexpr const char* kFolderSetting = "savedFeatures/folder";
constexpr int kParameterRow = Qt::UserRole + 1; // The row is a parameter that has a name already

QString FeatureFilter() { return DesktopWorkspace::tr("Spark Designer Features (%1)").arg(ModelPatterns()); }

double Dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 Cross(const Vec3& a, const Vec3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }

/// "Extrusion1Distance", so that it can stand in a formula.
QString SuggestedName(const document::ModelValue& value) {
    QString out;
    bool starts = false;
    for (const QChar c : QString::fromStdString(value.featureName + " " + value.label)) {
        if (!c.isLetterOrNumber() || c.unicode() > 127) {
            starts = true;
            continue;
        }
        out += starts ? c.toUpper() : c;
        starts = false;
    }
    return out.isEmpty() || out.front().isDigit() ? QStringLiteral("Size") + out : out;
}

} // namespace

/// Saves features for other parts
class FeatureSaving {
public:
    FeatureSaving(DesktopWorkspace& workspace, std::set<std::string>& selected,
                  const std::vector<document::FeatureNode>& features, document::SavedFeature& saved,
                  std::vector<document::NamedSize>& sizes)
        : workspace_(workspace), selected_(selected), features_(features), saved_(saved), sizes_(sizes) {}

    void Run();

private:
    bool BuildPanel();
    std::vector<std::string> Ticked();
    void Fill();
    void WriteFile();

    DesktopWorkspace& workspace_;
    std::set<std::string>& selected_;
    const std::vector<document::FeatureNode>& features_;
    document::SavedFeature& saved_;
    std::vector<document::NamedSize>& sizes_;
    std::optional<ParameterDialog> panel_;
    QListWidget* chosen_ = nullptr;
    QListWidget* asked_ = nullptr;
    QLineEdit* name_ = nullptr;
    std::vector<document::ModelValue> values_;
};

void FeatureSaving::Run() {
    {
        if (!BuildPanel()) {
            return;
        }
        QObject::connect(chosen_, &QListWidget::itemChanged, &(*panel_), [this]() { Fill(); });
        Fill();
        panel_->SetCheck([&]() -> QString {
            const auto all = document::FeaturesToSave(workspace_.session_, Ticked());
            if (!all) {
                return QString::fromStdString(all.error);
            }
            saved_ = {name_->text().trimmed().toStdString(), all.value, {}};
            if (saved_.name.empty()) {
                return DesktopWorkspace::tr("Give the saved feature a name.");
            }
            sizes_.clear();
            for (int i = 0; i < asked_->count(); ++i) {
                const auto* item = asked_->item(i);
                if (item->checkState() != Qt::Checked) {
                    continue;
                }
                if (item->data(kParameterRow).toBool()) {
                    saved_.asked.push_back(item->text().toStdString());
                } else {
                    sizes_.push_back({values_.at(static_cast<std::size_t>(item->data(Qt::UserRole).toInt())), item->text().trimmed().toStdString()});
                }
            }
            const auto trial = document::SaveFeature(workspace_.session_, saved_, sizes_);
            return trial ? QString() : QString::fromStdString(trial.error);
        });
        if (!panel_->Run()) {
            return;
        }
        panel_.reset();
    }
    WriteFile();
}

bool FeatureSaving::BuildPanel() {
    panel_.emplace(DesktopWorkspace::tr("Save Feature"), &workspace_);
    chosen_ = panel_->AddList(QStringLiteral("features"), DesktopWorkspace::tr("Features:"), false);
    for (const auto& f : features_) {
        if (f.type == FeatureType::Sketch || !document::IsActive(f)) {
            continue; // Sketches come along when they are needed.
        }
        auto* item = new QListWidgetItem(QString::fromStdString(f.name.empty() ? f.id : f.name), chosen_);
        item->setData(Qt::UserRole, QString::fromStdString(f.id));
        item->setCheckState(selected_.contains(f.id) ? Qt::Checked : Qt::Unchecked);
    }
    if (chosen_->count() == 0) {
        workspace_.Refuse(DesktopWorkspace::tr("This document has no features to save yet."));
        return false;
    }
    asked_ = panel_->AddList(QStringLiteral("sizes"), DesktopWorkspace::tr("Ask for:"), false);
    asked_->setToolTip(DesktopWorkspace::tr("Sizes that can be changed each time. Double-click one to give it another name"));
    name_ = panel_->AddText(QStringLiteral("featureName"), DesktopWorkspace::tr("Name:"), QString());
    values_ = document::ModelValues(workspace_.session_);
    return true;
}

std::vector<std::string> FeatureSaving::Ticked() {
    std::vector<std::string> out;
    for (int i = 0; i < chosen_->count(); ++i) {
        if (chosen_->item(i)->checkState() == Qt::Checked) {
            out.push_back(chosen_->item(i)->data(Qt::UserRole).toString().toStdString());
        }
    }
    return out;
}

void FeatureSaving::Fill() {
    const auto all = document::FeaturesToSave(workspace_.session_, Ticked());
    std::map<QString, std::pair<QString, bool>> before; // What the user did to the rows
    for (int i = 0; i < asked_->count(); ++i) {
        const auto* item = asked_->item(i);
        before[item->toolTip()] = {item->text(), item->checkState() == Qt::Checked};
    }
    const QSignalBlocker quiet(asked_);
    asked_->clear();
    const auto add = [&](const QString& text, const QString& tip, int index, bool isParameter) {
        auto* item = new QListWidgetItem(text, asked_);
        item->setToolTip(tip);
        item->setData(Qt::UserRole, index);
        item->setData(kParameterRow, isParameter);
        item->setCheckState(isParameter ? Qt::Checked : Qt::Unchecked);
        if (!isParameter) {
            item->setFlags(item->flags() | Qt::ItemIsEditable);
        }
        if (const auto old = before.find(tip); old != before.end()) {
            item->setText(old->second.first);
            item->setCheckState(old->second.second ? Qt::Checked : Qt::Unchecked);
        }
    };
    if (all) {
        for (const auto& parameter : document::ParametersOf(workspace_.session_, all.value)) {
            add(QString::fromStdString(parameter), DesktopWorkspace::tr("Parameter %1").arg(QString::fromStdString(parameter)), -1, true);
        }
        for (std::size_t i = 0; i < values_.size(); ++i) {
            const auto& value = values_[i];
            if (value.formula.empty() && std::find(all.value.begin(), all.value.end(), value.featureId) != all.value.end()) {
                add(SuggestedName(value),
                    DesktopWorkspace::tr("%1: %2, now %3")
                        .arg(QString::fromStdString(value.featureName), QString::fromStdString(value.label), QString::number(value.value, 'g', 8)),
                    static_cast<int>(i), false);
            }
        }
    }
    panel_->SetShown(asked_, asked_->count() > 0);
    panel_->SetMessage(all || Ticked().empty() ? QString() : QString::fromStdString(all.error));
}

void FeatureSaving::WriteFile() {
    const auto file = document::SaveFeature(workspace_.session_, saved_, sizes_);
    if (!file) {
        workspace_.Refuse(QString::fromStdString(file.error));
        return;
    }
    QString folder = Settings().value(kFolderSetting).toString();
    if (folder.isEmpty() && !workspace_.documentPath_.isEmpty()) {
        folder = FolderWith(workspace_.documentPath_);
    }
    const QString name = QString::fromStdString(saved_.name);
    const QString path = AskWhereToSave(&workspace_, DesktopWorkspace::tr("Save Feature"),
                                        QDir(folder).filePath(name + EndingOfNew()), package::OwnFile::Part);
    if (path.isEmpty()) {
        return;
    }
    if (!workspace_.documentPath_.isEmpty() && QFileInfo(path) == QFileInfo(workspace_.documentPath_)) {
        workspace_.Refuse(DesktopWorkspace::tr("That is the file of this part. Choose another name for the feature."));
        return;
    }
    if (const auto written = WritePickedFile(path, [&](const auto& place) { return document::SaveDocument(file.value, place); }); !written) {
        workspace_.Refuse(QString::fromStdString(written.error));
        return;
    }
    Settings().setValue(kFolderSetting, QFileInfo(path).absolutePath());
    workspace_.ClearError();
    emit workspace_.StatusMessage(DesktopWorkspace::tr("Saved %1. Insert Feature puts it onto other parts.").arg(name));
}

void DesktopWorkspace::OnSaveFeature() {
    const auto rows = modelBrowser_->selectedItems();
    const auto chosenRows = rows.isEmpty() ? std::vector<std::string>() : ChosenFeatures(rows.front());
    std::set<std::string> selected(chosenRows.begin(), chosenRows.end());
    if (const auto focused = FocusedFeature().toStdString(); !focused.empty()) {
        selected.insert(focused);
    }
    const auto features = session_.ListFeatures();
    document::SavedFeature saved;
    std::vector<document::NamedSize> sizes;
    FeatureSaving(*this, selected, features, saved, sizes).Run();
}

/// Puts a saved feature into the part
class FeatureInserting {
public:
    explicit FeatureInserting(DesktopWorkspace& workspace) : workspace_(workspace) {}

    void Run();

private:
    bool ReadFile();
    void BuildPanel();
    bool OnFace();
    /// The plane that the offsets are measured in.
    kernel::Result<kernel::Plane3> Plane();
    void ReadAnswers();
    void Preview();
    void OnInput();

    DesktopWorkspace& workspace_;
    std::optional<document::OpenedFeature> feature_;
    QString name_;
    document::FeatureTarget target_;
    std::vector<document::ParameterInput> values_;
    std::optional<ParameterDialog> panel_;
    QComboBox* place_ = nullptr;
    PickField* face_ = nullptr;
    PickField* body_ = nullptr;
    ValueBox* u_ = nullptr;
    ValueBox* v_ = nullptr;
    ValueBox* turn_ = nullptr;
    std::optional<ParameterUnits> units_;
    std::map<std::string, std::string> saved_;
    std::vector<std::pair<std::string, QLineEdit*>> fields_;
    QTimer timer_;
    int lastMs_ = 0;
    std::string knownFace_;
};

void FeatureInserting::Run() {
    if (!ReadFile()) {
        return;
    }

    {
        BuildPanel();

        timer_.setSingleShot(true);
        QObject::connect(&timer_, &QTimer::timeout, &(*panel_), [this]() { Preview(); });
        QObject::connect(&(*panel_), &ParameterDialog::ValueChanged, &(*panel_), [this]() { OnInput(); });
        for (const auto& [parameter, field] : fields_) {
            QObject::connect(field, &QLineEdit::textChanged, &(*panel_), [this]() { OnInput(); });
        }
        QObject::connect(&(*panel_), &ParameterDialog::FieldActivated, &workspace_, [this]() { workspace_.ShowPickField(*panel_->ActiveField()); });
        panel_->SetCheck([&]() {
            Preview();
            return panel_->Message();
        });
        const auto before = workspace_.selection_;
        if (before.kind == viewport::SelectionKind::Face) {
            panel_->SetItems(face_, {before});
        }
        if (face_->items.empty() && OnFace()) {
            panel_->Activate(face_);
        }
        OnInput();
        const bool accepted = panel_->Run();
        timer_.stop();
        if (workspace_.viewport_) {
            workspace_.viewport_->ClearPreview();
        }
        workspace_.ResetPicking();
        if (!accepted) {
            return;
        }
        ReadAnswers();
        panel_.reset();
        units_.reset();
    }
    workspace_.Report(document::PlaceSavedFeature(workspace_.session_, (*feature_), target_, values_),
                      DesktopWorkspace::tr("Inserted %1.").arg(name_));
}

bool FeatureInserting::ReadFile() {
    QString folder = Settings().value(kFolderSetting).toString();
    if (folder.isEmpty() && !workspace_.documentPath_.isEmpty()) {
        folder = FolderWith(workspace_.documentPath_);
    }
    const QString path = files::OpenFileName(&workspace_, DesktopWorkspace::tr("Insert Feature"), folder, FeatureFilter());
    if (path.isEmpty()) {
        return false;
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto file = document::LoadDocument(ToPath(path));
    auto opened = file ? document::OpenSavedFeature(file.value) : kernel::Result<document::OpenedFeature>::Failure(file.error);
    QGuiApplication::restoreOverrideCursor();
    if (!opened) {
        workspace_.Refuse(QString::fromStdString(opened.error));
        return false;
    }
    feature_ = std::move(opened.value);
    name_ = QString::fromStdString(feature_->saved.name);
    Settings().setValue(kFolderSetting, QFileInfo(path).absolutePath());
    return true;
}

void FeatureInserting::BuildPanel() {
    panel_.emplace(DesktopWorkspace::tr("Insert %1").arg(name_), &workspace_);
    panel_->SetSection(ParameterDialog::Section::Input);
    place_ = panel_->AddChoice(QStringLiteral("place"), DesktopWorkspace::tr("On:"), {DesktopWorkspace::tr("A flat face")});
    for (const auto& [id, text] : {std::pair{"origin/yz", DesktopWorkspace::tr("YZ Plane")},
                                   {"origin/xz", DesktopWorkspace::tr("XZ Plane")},
                                   {"origin/xy", DesktopWorkspace::tr("XY Plane")}}) {
        place_->addItem(text, QString::fromLatin1(id));
    }
    workspace_.AddReferences(place_, FeatureType::WorkPlane);
    PickField wanted;
    wanted.request = DesktopWorkspace::tr("Click the flat face where the feature goes");
    wanted.kinds = {viewport::SelectionKind::Face};
    face_ = panel_->AddPickField(QStringLiteral("targetFace"), DesktopWorkspace::tr("Face:"), wanted);
    wanted.request = DesktopWorkspace::tr("Select the body that the feature changes");
    wanted.kinds = {viewport::SelectionKind::Body};
    body_ = panel_->AddPickField(QStringLiteral("targetBody"), DesktopWorkspace::tr("Body:"), wanted);
    if (const auto bodies = workspace_.session_.ListBodies(); bodies.size() == 1) {
        panel_->SetItems(body_, {{viewport::SelectionKind::Body, bodies.front().id, {}, -1, bodies.front().id}});
    } else if (bodies.empty()) {
        place_->setCurrentIndex(3);
    }
    panel_->SetSection(ParameterDialog::Section::Behavior);
    u_ = panel_->AddLength(QStringLiteral("offsetU"), DesktopWorkspace::tr("Offset along 1:"), 0.0, -1.0e6, 1.0e6);
    v_ = panel_->AddLength(QStringLiteral("offsetV"), DesktopWorkspace::tr("Offset along 2:"), 0.0, -1.0e6, 1.0e6);
    turn_ = panel_->AddAngle(QStringLiteral("turn"), DesktopWorkspace::tr("Turned by:"), 0.0, -360.0, 360.0);
    const auto notes = document::ReadParameterNotes(*feature_->part);
    units_.emplace(*feature_->part, workspace_.Unit()); // In the unit of this document, not of the saved one
    for (const auto& parameter : feature_->part->ListGlobalParameters()) {
        if (std::find(feature_->saved.asked.begin(), feature_->saved.asked.end(), parameter.name) == feature_->saved.asked.end()) {
            continue;
        }
        const QString label = QString::fromStdString(parameter.name);
        auto* field = panel_->AddText(QStringLiteral("size_") + label, label + QLatin1Char(':'),
                                      units_->Shown(parameter.expression, units_->KindOf(parameter.name)));
        saved_[parameter.name] = parameter.expression;
        if (const auto note = notes.find(parameter.name); note != notes.end()) {
            field->setToolTip(QString::fromStdString(note->second.comment).toHtmlEscaped());
        }
        fields_.emplace_back(parameter.name, field);
    }
}

bool FeatureInserting::OnFace() {
    return place_->currentIndex() == 0;
}

kernel::Result<kernel::Plane3> FeatureInserting::Plane() {
    if (OnFace()) {
        return face_->items.empty() ? kernel::Result<kernel::Plane3>::Failure({})
                                    : workspace_.session_.GetFacePlane(face_->BodyId(), face_->FirstId());
    }
    document::FeatureNode probe;
    probe.type = FeatureType::Sketch;
    document::PlaceOnDatum(probe, workspace_.session_, place_->currentData().toString().toStdString());
    return workspace_.session_.PlaneForSketch(probe);
}

void FeatureInserting::ReadAnswers() {
    target_ = {};
    target_.angleDegrees = turn_->value();
    if (OnFace()) {
        target_.bodyId = face_->BodyId();
        target_.faceId = face_->FirstId();
    } else {
        target_.bodyId = feature_->changesABody ? body_->BodyId() : std::string();
        target_.planeId = place_->currentData().toString().toStdString();
    }
    if (const auto p = Plane()) {
        const Vec3 y = Cross(p.value.normal, p.value.xDir);
        const auto& o = p.value.origin;
        target_.at = {o.x + u_->value() * p.value.xDir.x + v_->value() * y.x, o.y + u_->value() * p.value.xDir.y + v_->value() * y.y,
                      o.z + u_->value() * p.value.xDir.z + v_->value() * y.z};
    }
    values_.clear();
    for (const auto& [parameter, field] : fields_) {
        values_.push_back({parameter, units_->FormulaFor(field->text(), units_->KindOf(parameter), {saved_[parameter]})});
    }
}

void FeatureInserting::Preview() {
    timer_.stop();
    if (!panel_->IsComplete()) {
        panel_->SetMessage({});
        if (workspace_.viewport_) {
            workspace_.viewport_->ClearPreview();
        }
        return;
    }
    ReadAnswers();
    QElapsedTimer clock;
    clock.start();
    const auto shown = document::PreviewSavedFeature(workspace_.session_, (*feature_), target_, values_);
    if (workspace_.viewport_) {
        shown ? workspace_.viewport_->ShowPreview(shown.value) : workspace_.viewport_->ClearPreview();
    }
    lastMs_ = static_cast<int>(clock.elapsed());
    panel_->SetMessage(QString::fromStdString(shown.error));
}

void FeatureInserting::OnInput() {
    panel_->SetShown(face_->button, OnFace());
    panel_->SetShown(body_->button, !OnFace() && feature_->changesABody);
    if (OnFace() && knownFace_ != face_->FirstId()) {
        knownFace_ = face_->FirstId();
        const auto at = workspace_.viewport_ ? workspace_.viewport_->ClickedPoint() : std::nullopt;
        if (const auto p = Plane(); p && at) {
            const Vec3 from{at->x - p.value.origin.x, at->y - p.value.origin.y, at->z - p.value.origin.z};
            const QSignalBlocker quietU(u_);
            const QSignalBlocker quietV(v_);
            u_->setValue(std::round(10.0 * Dot(from, p.value.xDir)) / 10.0); // A click is not more exact than this.
            v_->setValue(std::round(10.0 * Dot(from, Cross(p.value.normal, p.value.xDir))) / 10.0);
        }
    }
    timer_.start(std::max(100, 2 * lastMs_));
}

void DesktopWorkspace::OnInsertFeature() {
    FeatureInserting(*this).Run();
}

} // namespace spark3d::ui::desktop
