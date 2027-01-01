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
    {
        ParameterDialog panel(tr("Save Feature"), this);
        auto* chosen = panel.AddList(QStringLiteral("features"), tr("Features:"), false);
        for (const auto& f : features) {
            if (f.type == FeatureType::Sketch || !document::IsActive(f)) {
                continue; // Sketches come along when they are needed.
            }
            auto* item = new QListWidgetItem(QString::fromStdString(f.name.empty() ? f.id : f.name), chosen);
            item->setData(Qt::UserRole, QString::fromStdString(f.id));
            item->setCheckState(selected.contains(f.id) ? Qt::Checked : Qt::Unchecked);
        }
        if (chosen->count() == 0) {
            Refuse(tr("This document has no features to save yet."));
            return;
        }
        auto* asked = panel.AddList(QStringLiteral("sizes"), tr("Ask for:"), false);
        asked->setToolTip(tr("Sizes that can be changed each time. Double-click one to give it another name"));
        auto* name = panel.AddText(QStringLiteral("featureName"), tr("Name:"), QString());
        const auto values = document::ModelValues(session_);
        const auto ticked = [chosen]() {
            std::vector<std::string> out;
            for (int i = 0; i < chosen->count(); ++i) {
                if (chosen->item(i)->checkState() == Qt::Checked) {
                    out.push_back(chosen->item(i)->data(Qt::UserRole).toString().toStdString());
                }
            }
            return out;
        };
        const auto fill = [&]() {
            const auto all = document::FeaturesToSave(session_, ticked());
            std::map<QString, std::pair<QString, bool>> before; // What the user did to the rows
            for (int i = 0; i < asked->count(); ++i) {
                const auto* item = asked->item(i);
                before[item->toolTip()] = {item->text(), item->checkState() == Qt::Checked};
            }
            const QSignalBlocker quiet(asked);
            asked->clear();
            const auto add = [&](const QString& text, const QString& tip, int index, bool isParameter) {
                auto* item = new QListWidgetItem(text, asked);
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
                for (const auto& parameter : document::ParametersOf(session_, all.value)) {
                    add(QString::fromStdString(parameter), tr("Parameter %1").arg(QString::fromStdString(parameter)), -1, true);
                }
                for (std::size_t i = 0; i < values.size(); ++i) {
                    const auto& value = values[i];
                    if (value.formula.empty() && std::find(all.value.begin(), all.value.end(), value.featureId) != all.value.end()) {
                        add(SuggestedName(value),
                            tr("%1: %2, now %3")
                                .arg(QString::fromStdString(value.featureName), QString::fromStdString(value.label), QString::number(value.value, 'g', 8)),
                            static_cast<int>(i), false);
                    }
                }
            }
            panel.SetShown(asked, asked->count() > 0);
            panel.SetMessage(all || ticked().empty() ? QString() : QString::fromStdString(all.error));
        };
        connect(chosen, &QListWidget::itemChanged, &panel, fill);
        fill();
        panel.SetCheck([&]() -> QString {
            const auto all = document::FeaturesToSave(session_, ticked());
            if (!all) {
                return QString::fromStdString(all.error);
            }
            saved = {name->text().trimmed().toStdString(), all.value, {}};
            if (saved.name.empty()) {
                return tr("Give the saved feature a name.");
            }
            sizes.clear();
            for (int i = 0; i < asked->count(); ++i) {
                const auto* item = asked->item(i);
                if (item->checkState() != Qt::Checked) {
                    continue;
                }
                if (item->data(kParameterRow).toBool()) {
                    saved.asked.push_back(item->text().toStdString());
                } else {
                    sizes.push_back({values.at(static_cast<std::size_t>(item->data(Qt::UserRole).toInt())), item->text().trimmed().toStdString()});
                }
            }
            const auto trial = document::SaveFeature(session_, saved, sizes);
            return trial ? QString() : QString::fromStdString(trial.error);
        });
        if (!panel.Run()) {
            return;
        }
    }
    const auto file = document::SaveFeature(session_, saved, sizes);
    if (!file) {
        Refuse(QString::fromStdString(file.error));
        return;
    }
    QString folder = Settings().value(kFolderSetting).toString();
    if (folder.isEmpty() && !documentPath_.isEmpty()) {
        folder = FolderWith(documentPath_);
    }
    const QString name = QString::fromStdString(saved.name);
    const QString path = AskWhereToSave(this, tr("Save Feature"), QDir(folder).filePath(name + EndingOfNew()), package::OwnFile::Part);
    if (path.isEmpty()) {
        return;
    }
    if (!documentPath_.isEmpty() && QFileInfo(path) == QFileInfo(documentPath_)) {
        Refuse(tr("That is the file of this part. Choose another name for the feature."));
        return;
    }
    if (const auto written = WritePickedFile(path, [&](const auto& place) { return document::SaveDocument(file.value, place); }); !written) {
        Refuse(QString::fromStdString(written.error));
        return;
    }
    Settings().setValue(kFolderSetting, QFileInfo(path).absolutePath());
    ClearError();
    emit StatusMessage(tr("Saved %1. Insert Feature puts it onto other parts.").arg(name));
}

void DesktopWorkspace::OnInsertFeature() {
    QString folder = Settings().value(kFolderSetting).toString();
    if (folder.isEmpty() && !documentPath_.isEmpty()) {
        folder = FolderWith(documentPath_);
    }
    const QString path = files::OpenFileName(this, tr("Insert Feature"), folder, FeatureFilter());
    if (path.isEmpty()) {
        return;
    }
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto file = document::LoadDocument(ToPath(path));
    const auto opened = file ? document::OpenSavedFeature(file.value) : kernel::Result<document::OpenedFeature>::Failure(file.error);
    QGuiApplication::restoreOverrideCursor();
    if (!opened) {
        Refuse(QString::fromStdString(opened.error));
        return;
    }
    const auto& feature = opened.value;
    const QString name = QString::fromStdString(feature.saved.name);
    Settings().setValue(kFolderSetting, QFileInfo(path).absolutePath());

    document::FeatureTarget target;
    std::vector<document::ParameterInput> values;
    {
        ParameterDialog panel(tr("Insert %1").arg(name), this);
        panel.SetSection(ParameterDialog::Section::Input);
        auto* place = panel.AddChoice(QStringLiteral("place"), tr("On:"), {tr("A flat face")});
        for (const auto& [id, text] : {std::pair{"origin/yz", tr("YZ Plane")}, {"origin/xz", tr("XZ Plane")}, {"origin/xy", tr("XY Plane")}}) {
            place->addItem(text, QString::fromLatin1(id));
        }
        AddReferences(place, FeatureType::WorkPlane);
        PickField wanted;
        wanted.request = tr("Click the flat face where the feature goes");
        wanted.kinds = {viewport::SelectionKind::Face};
        auto* face = panel.AddPickField(QStringLiteral("targetFace"), tr("Face:"), wanted);
        wanted.request = tr("Select the body that the feature changes");
        wanted.kinds = {viewport::SelectionKind::Body};
        auto* body = panel.AddPickField(QStringLiteral("targetBody"), tr("Body:"), wanted);
        if (const auto bodies = session_.ListBodies(); bodies.size() == 1) {
            panel.SetItems(body, {{viewport::SelectionKind::Body, bodies.front().id, {}, -1, bodies.front().id}});
        } else if (bodies.empty()) {
            place->setCurrentIndex(3);
        }
        panel.SetSection(ParameterDialog::Section::Behavior);
        auto* u = panel.AddLength(QStringLiteral("offsetU"), tr("Offset along 1:"), 0.0, -1.0e6, 1.0e6);
        auto* v = panel.AddLength(QStringLiteral("offsetV"), tr("Offset along 2:"), 0.0, -1.0e6, 1.0e6);
        auto* turn = panel.AddAngle(QStringLiteral("turn"), tr("Turned by:"), 0.0, -360.0, 360.0);
        const auto notes = document::ReadParameterNotes(*feature.part);
        const ParameterUnits units(*feature.part, Unit()); // In the unit of this document, not of the saved one
        std::map<std::string, std::string> saved;
        std::vector<std::pair<std::string, QLineEdit*>> fields;
        for (const auto& parameter : feature.part->ListGlobalParameters()) {
            if (std::find(feature.saved.asked.begin(), feature.saved.asked.end(), parameter.name) == feature.saved.asked.end()) {
                continue;
            }
            const QString label = QString::fromStdString(parameter.name);
            auto* field = panel.AddText(QStringLiteral("size_") + label, label + QLatin1Char(':'), units.Shown(parameter.expression, units.KindOf(parameter.name)));
            saved[parameter.name] = parameter.expression;
            if (const auto note = notes.find(parameter.name); note != notes.end()) {
                field->setToolTip(QString::fromStdString(note->second.comment).toHtmlEscaped());
            }
            fields.emplace_back(parameter.name, field);
        }

        const auto onFace = [place]() { return place->currentIndex() == 0; };
        /// The plane that the offsets are measured in.
        const auto plane = [&]() -> kernel::Result<kernel::Plane3> {
            if (onFace()) {
                return face->items.empty() ? kernel::Result<kernel::Plane3>::Failure({}) : session_.GetFacePlane(face->BodyId(), face->FirstId());
            }
            document::FeatureNode probe;
            probe.type = FeatureType::Sketch;
            document::PlaceOnDatum(probe, session_, place->currentData().toString().toStdString());
            return session_.PlaneForSketch(probe);
        };
        const auto read = [&]() {
            target = {};
            target.angleDegrees = turn->value();
            if (onFace()) {
                target.bodyId = face->BodyId();
                target.faceId = face->FirstId();
            } else {
                target.bodyId = feature.changesABody ? body->BodyId() : std::string();
                target.planeId = place->currentData().toString().toStdString();
            }
            if (const auto p = plane()) {
                const Vec3 y = Cross(p.value.normal, p.value.xDir);
                const auto& o = p.value.origin;
                target.at = {o.x + u->value() * p.value.xDir.x + v->value() * y.x, o.y + u->value() * p.value.xDir.y + v->value() * y.y,
                             o.z + u->value() * p.value.xDir.z + v->value() * y.z};
            }
            values.clear();
            for (const auto& [parameter, field] : fields) {
                values.push_back({parameter, units.FormulaFor(field->text(), units.KindOf(parameter), {saved[parameter]})});
            }
        };

        QTimer timer;
        timer.setSingleShot(true);
        int lastMs = 0;
        const auto preview = [&]() {
            timer.stop();
            if (!panel.IsComplete()) {
                panel.SetMessage({});
                if (viewport_) {
                    viewport_->ClearPreview();
                }
                return;
            }
            read();
            QElapsedTimer clock;
            clock.start();
            const auto shown = document::PreviewSavedFeature(session_, feature, target, values);
            if (viewport_) {
                shown ? viewport_->ShowPreview(shown.value) : viewport_->ClearPreview();
            }
            lastMs = static_cast<int>(clock.elapsed());
            panel.SetMessage(QString::fromStdString(shown.error));
        };
        connect(&timer, &QTimer::timeout, &panel, preview);
        std::string knownFace;
        const auto changed = [&]() {
            panel.SetShown(face->button, onFace());
            panel.SetShown(body->button, !onFace() && feature.changesABody);
            if (onFace() && knownFace != face->FirstId()) {
                knownFace = face->FirstId();
                const auto at = viewport_ ? viewport_->ClickedPoint() : std::nullopt;
                if (const auto p = plane(); p && at) {
                    const Vec3 from{at->x - p.value.origin.x, at->y - p.value.origin.y, at->z - p.value.origin.z};
                    const QSignalBlocker quietU(u);
                    const QSignalBlocker quietV(v);
                    u->setValue(std::round(10.0 * Dot(from, p.value.xDir)) / 10.0); // A click is not more exact than this.
                    v->setValue(std::round(10.0 * Dot(from, Cross(p.value.normal, p.value.xDir))) / 10.0);
                }
            }
            timer.start(std::max(100, 2 * lastMs));
        };
        connect(&panel, &ParameterDialog::ValueChanged, &panel, changed);
        for (const auto& [parameter, field] : fields) {
            connect(field, &QLineEdit::textChanged, &panel, changed);
        }
        connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
        panel.SetCheck([&]() {
            preview();
            return panel.Message();
        });
        const auto before = selection_;
        if (before.kind == viewport::SelectionKind::Face) {
            panel.SetItems(face, {before});
        }
        if (face->items.empty() && onFace()) {
            panel.Activate(face);
        }
        changed();
        const bool accepted = panel.Run();
        timer.stop();
        if (viewport_) {
            viewport_->ClearPreview();
        }
        ResetPicking();
        if (!accepted) {
            return;
        }
        read();
    }
    Report(document::PlaceSavedFeature(session_, feature, target, values), tr("Inserted %1.").arg(name));
}

} // namespace spark3d::ui::desktop
