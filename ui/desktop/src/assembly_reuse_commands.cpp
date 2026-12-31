// iMates and parts whose size follows the assembly. See imates.hpp and adaptive_parts.hpp.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "constraint_names.hpp"
#include "disk_changes.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/adaptive_parts.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/imates.hpp"
#include "spark3d/viewport/measurement.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QToolButton>

#include <algorithm>
#include <set>
#include <utility>

namespace spark3d::ui::desktop {

using document::ConstraintKind;
using document::FeatureType;
using viewport::SelectionKind;

namespace {

constexpr double kFar = 1.0e6;
constexpr int kMostRounds = 5; // One part that changes can move the places that another one is measured from.

bool IsEdgeItem(const std::string& itemId) { return itemId.find("/edge/") != std::string::npos; }

} // namespace

viewport::SelectionInfo DesktopWorkspace::ItemOnBody(const std::string& itemId) const {
    const std::string body = document::BodyOfItem(itemId);
    const auto index = IsEdgeItem(itemId) ? session_.ResolveEdgeIndex(body, itemId) : session_.ResolveFaceIndex(body, itemId);
    if (!index) {
        return {};
    }
    return {IsEdgeItem(itemId) ? SelectionKind::Edge : SelectionKind::Face, body, itemId, *index, itemId};
}

void DesktopWorkspace::OnIMate() {
    if (session_.ListBodies().empty()) {
        Refuse(tr("An iMate sits on a face or an edge. Make the part first."));
        return;
    }
    auto all = document::ReadIMates(session_);
    std::vector<document::IMate> next;
    QString said;
    {
        ParameterDialog panel(tr("iMate"), this);
        panel.SetSection(ParameterDialog::Section::Input);
        auto* which = panel.AddChoice(QStringLiteral("which"), tr("iMate:"), {tr("New iMate")});
        for (const auto& mate : all) {
            which->addItem(QString::fromStdString(mate.name));
        }
        panel.SetShown(which, !all.empty());
        PickField wanted;
        wanted.request = tr("Click the face or edge that belongs against another part");
        wanted.kinds = {SelectionKind::Face, SelectionKind::Edge};
        auto* place = panel.AddPickField(QStringLiteral("place"), tr("Face or edge:"), wanted);
        panel.SetSection(ParameterDialog::Section::Behavior);
        auto* name = panel.AddText(QStringLiteral("mateName"), tr("Name:"), QString());
        name->setToolTip(tr("Parts connect where their iMates have the same name and type"));
        auto* type = panel.AddChoice(QStringLiteral("type"), tr("Type:"), {});
        const auto list = [type](const auto& kinds) {
            for (const auto& k : kinds) {
                if (document::CanBeIMate(k.kind)) {
                    type->addItem(QCoreApplication::translate("DesktopWorkspace", k.label), static_cast<int>(k.kind));
                }
            }
        };
        list(kConstraints);
        list(kJoints);
        auto* offset = panel.AddLength(QStringLiteral("offset"), tr("Distance:"), 0.0, -kFar, kFar);
        auto* angle = panel.AddAngle(QStringLiteral("angle"), tr("Angle:"), 0.0, -360.0, 360.0);
        auto* flipped = panel.AddCheck(QStringLiteral("flipped"), tr("The other way round"), false);
        auto* removed = panel.AddCheck(QStringLiteral("removed"), tr("Delete this iMate"), false);

        const auto freeName = [&all]() {
            for (int i = 1;; ++i) {
                const auto wantedName = "iMate" + std::to_string(i);
                if (std::none_of(all.begin(), all.end(), [&](const auto& mate) { return mate.name == wantedName; })) {
                    return QString::fromStdString(wantedName);
                }
            }
        };
        const auto kind = [type]() { return static_cast<ConstraintKind>(type->currentData().toInt()); };
        std::string suggestedFor;
        const auto changed = [&]() {
            const bool isNew = which->currentIndex() == 0;
            if (isNew && place->FirstId() != suggestedFor) {
                suggestedFor = place->FirstId();
                const auto held = document::FindHeldItem(session_, place->BodyId(), suggestedFor, false);
                const bool isRim = held && held.value.form == assembly::Datum::Form::Circle;
                const QSignalBlocker quiet(type);
                type->setCurrentIndex(type->findData(static_cast<int>(isRim ? ConstraintKind::Insert : ConstraintKind::Mate)));
            }
            const auto k = kind();
            panel.SetShown(offset, k == ConstraintKind::Mate || k == ConstraintKind::Flush || k == ConstraintKind::Insert || k == ConstraintKind::Rigid ||
                                       k == ConstraintKind::Rotational || k == ConstraintKind::Planar);
            panel.SetShown(angle, k == ConstraintKind::Angle || k == ConstraintKind::Rigid || k == ConstraintKind::Slider);
            panel.SetShown(flipped, k == ConstraintKind::Insert || k == ConstraintKind::Tangent || (assembly::IsJoint(k) && k != ConstraintKind::Ball));
            panel.SetShown(removed, !isNew);
        };
        connect(which, &QComboBox::currentIndexChanged, &panel, [&](int index) {
            const auto mate = index > 0 ? all.at(static_cast<std::size_t>(index) - 1) : document::IMate{freeName().toStdString()};
            name->setText(QString::fromStdString(mate.name));
            type->setCurrentIndex(std::max(0, type->findData(static_cast<int>(mate.kind))));
            offset->setValue(mate.offset);
            angle->setValue(mate.angleDeg);
            flipped->setChecked(mate.flipped);
            removed->setChecked(false);
            const auto item = mate.itemId.empty() ? viewport::SelectionInfo{} : ItemOnBody(mate.itemId);
            panel.SetItems(place, item.kind == SelectionKind::None ? std::vector<viewport::SelectionInfo>{} : std::vector{item});
            changed();
        });
        connect(&panel, &ParameterDialog::ValueChanged, &panel, changed);
        connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
        const auto read = [&]() {
            next = all;
            const auto at = static_cast<std::size_t>(std::max(0, which->currentIndex() - 1));
            const bool isNew = which->currentIndex() == 0;
            if (!isNew && removed->isChecked()) {
                next.erase(next.begin() + static_cast<std::ptrdiff_t>(at));
                said = tr("Deleted the iMate %1.").arg(which->currentText());
                return;
            }
            document::IMate mate{name->text().trimmed().toStdString(), kind(), place->FirstId()};
            mate.offset = offset->isVisibleTo(&panel) ? offset->value() : 0.0;
            mate.angleDeg = angle->isVisibleTo(&panel) ? angle->value() : 0.0;
            mate.flipped = flipped->isVisibleTo(&panel) && flipped->isChecked();
            said = tr("The iMate %1 connects this part wherever another part has one with this name.").arg(QString::fromStdString(mate.name));
            isNew ? next.push_back(std::move(mate)) : void(next.at(at) = std::move(mate));
        };
        panel.SetCheck([&]() {
            read();
            // Nothing is written when it fails.
            const auto done = document::WriteIMates(session_, next);
            return done.ok ? QString() : QString::fromStdString(done.error);
        });
        name->setText(freeName());
        const auto before = selection_;
        if (place->Takes(before.kind)) {
            panel.SetItems(place, {before});
        } else {
            panel.Activate(place);
        }
        changed();
        const bool accepted = panel.Run();
        ResetPicking();
        if (!accepted) {
            return;
        }
    }
    Report(document::CommandResult::Success("IMates"), said);
}

void DesktopWorkspace::ConnectIMates(const std::string& bodyId) {
    const auto done = document::ConnectIMates(session_, bodyId);
    if (done.empty()) {
        if (bodyId.empty()) {
            ClearError();
            emit StatusMessage(tr("No two parts have free iMates with the same name and type."));
        }
        return;
    }
    QStringList names;
    for (const auto& name : done) {
        names << QString::fromStdString(name);
    }
    Report(document::CommandResult::Success("IMates"), tr("Connected by iMates: %1.").arg(names.join(QStringLiteral(", "))));
}

void DesktopWorkspace::OnConnectIMates() {
    if (!HasComponents()) {
        Refuse(tr("Place a part first."));
        return;
    }
    ConnectIMates({});
}

void DesktopWorkspace::OnAdaptSize() {
    struct Part {
        std::string id;
        std::string bodyId;
        QString name;
    };
    std::vector<Part> parts;
    for (const auto& f : session_.ListFeatures()) {
        if (f.type == FeatureType::Component && document::IsActive(f) && f.component && !f.component->parameters.empty()) {
            parts.push_back({f.id, f.outputBodyId, QString::fromStdString(f.name)});
        }
    }
    if (parts.empty()) {
        Refuse(HasComponents() ? tr("No part here has parameters. Give the size a name in the part first, under Parameters.") : tr("Place a part first."));
        return;
    }
    const auto all = document::ReadAdaptiveSizes(session_);
    const auto chosen = SelectedComponent();
    std::vector<document::AdaptiveSize> next;
    std::string agreed; // The panel says that this file changes.
    {
        ParameterDialog panel(tr("Adapt Size"), this);
        panel.SetSection(ParameterDialog::Section::Input);
        auto* which = panel.AddChoice(QStringLiteral("which"), tr("Size:"), {tr("New size")});
        for (const auto& size : all) {
            const auto found = std::find_if(parts.begin(), parts.end(), [&](const auto& part) { return part.id == size.componentId; });
            which->addItem((found == parts.end() ? tr("(gone)") : found->name) + QStringLiteral(" · ") + QString::fromStdString(size.parameter));
        }
        panel.SetShown(which, !all.empty());
        auto* part = panel.AddChoice(QStringLiteral("part"), tr("Part that changes:"), {});
        for (const auto& each : parts) {
            part->addItem(each.name, QString::fromStdString(each.id));
        }
        if (chosen) {
            part->setCurrentIndex(std::max(0, part->findData(QString::fromStdString(chosen->id))));
        }
        auto* parameter = panel.AddChoice(QStringLiteral("parameter"), tr("Its parameter:"), {});
        auto* measure = panel.AddChoice(QStringLiteral("measure"), tr("Follows:"), {tr("A distance"), tr("A diameter")});
        PickField wanted;
        wanted.request = tr("Click a face or an edge of another part");
        wanted.kinds = {SelectionKind::Face, SelectionKind::Edge};
        auto* first = panel.AddPickField(QStringLiteral("first"), tr("From:"), wanted);
        wanted.request = tr("Click the face or edge to measure to");
        auto* second = panel.AddPickField(QStringLiteral("second"), tr("To:"), wanted);
        panel.SetSection(ParameterDialog::Section::Behavior);
        auto* added = panel.AddLength(QStringLiteral("added"), tr("Add to it:"), 0.0, -kFar, kFar);
        added->setToolTip(tr("Such as a play. Below 0 makes the part smaller"));
        auto* removed = panel.AddCheck(QStringLiteral("removed"), tr("Stop following"), false);
        auto* note = panel.AddNote(QStringLiteral("facts"));

        const auto listParameters = [&]() {
            const auto f = session_.GetFeature(part->currentData().toString().toStdString());
            const auto before = parameter->currentText();
            const QSignalBlocker quiet(parameter);
            parameter->clear();
            if (f && f->component) {
                for (const auto& [parameterName, value] : f->component->parameters) {
                    parameter->addItem(QString::fromStdString(parameterName));
                }
            }
            parameter->setCurrentIndex(std::max(0, parameter->findText(before)));
        };
        const auto isDistance = [measure]() { return measure->currentIndex() == static_cast<int>(document::AdaptiveMeasure::Distance); };
        const auto read = [&]() {
            return document::AdaptiveSize{part->currentData().toString().toStdString(), parameter->currentText().toStdString(),
                                          static_cast<document::AdaptiveMeasure>(measure->currentIndex()), first->FirstId(),
                                          isDistance() ? second->FirstId() : std::string(), added->value()};
        };
        const auto changed = [&]() {
            panel.SetShown(second->button, isDistance());
            panel.SetLabel(first->button, isDistance() ? tr("From:") : tr("Round face:"));
            panel.SetShown(removed, which->currentIndex() > 0);
            const auto size = read();
            const auto f = session_.GetFeature(size.componentId);
            const auto now = f && f->component ? f->component->parameters.find(size.parameter) : std::map<std::string, double>::const_iterator{};
            if (!panel.IsComplete() || !f || !f->component || now == f->component->parameters.end()) {
                panel.SetShown(note, false);
                return;
            }
            const auto will = document::MeasureFor(session_, size);
            note->setText(will ? tr("%1 is %2 now and becomes %3. This changes the file of the part.")
                                     .arg(QString::fromStdString(size.parameter), viewport::LengthText(now->second, panel.Unit()),
                                          viewport::LengthText(will.value, panel.Unit()))
                               : QString::fromStdString(will.error));
            panel.SetShown(note, true);
        };
        connect(part, &QComboBox::currentIndexChanged, &panel, [&]() {
            listParameters();
            changed();
        });
        connect(which, &QComboBox::currentIndexChanged, &panel, [&](int index) {
            const auto size = index > 0 ? all.at(static_cast<std::size_t>(index) - 1) : document::AdaptiveSize{};
            if (index > 0) {
                part->setCurrentIndex(part->findData(QString::fromStdString(size.componentId)));
                parameter->setCurrentIndex(parameter->findText(QString::fromStdString(size.parameter)));
            }
            measure->setCurrentIndex(static_cast<int>(size.measure));
            added->setValue(size.added);
            removed->setChecked(false);
            for (const auto& [field, id] : {std::pair{first, size.firstItem}, {second, size.secondItem}}) {
                const auto item = id.empty() ? viewport::SelectionInfo{} : ItemOnBody(id);
                panel.SetItems(field, item.kind == SelectionKind::None ? std::vector<viewport::SelectionInfo>{} : std::vector{item});
            }
            changed();
        });
        connect(&panel, &ParameterDialog::ValueChanged, &panel, changed);
        connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
        panel.SetCheck([&]() {
            next = all;
            const auto at = static_cast<std::size_t>(std::max(0, which->currentIndex() - 1));
            if (which->currentIndex() == 0) {
                next.push_back(read());
            } else if (removed->isChecked()) {
                next.erase(next.begin() + static_cast<std::ptrdiff_t>(at));
            } else {
                next.at(at) = read();
            }
            const auto done = document::WriteAdaptiveSizes(session_, next);
            return done.ok ? QString() : QString::fromStdString(done.error);
        });
        listParameters();
        panel.Activate(first);
        changed();
        const bool accepted = panel.Run();
        ResetPicking();
        if (!accepted) {
            return;
        }
        if (const auto f = session_.GetFeature(read().componentId); f && !removed->isChecked()) {
            agreed = f->componentFile;
        }
    }
    const auto adapted = AdaptParts(agreed);
    if (!adapted.problem.isEmpty()) {
        emit DocumentMutated();
        Refuse(adapted.problem);
        return;
    }
    Report(document::CommandResult::Success("Adaptive"),
           adapted.declined && adapted.files.isEmpty() ? tr("The files of the parts stay as they are.")
           : adapted.files.isEmpty()                   ? tr("The part fits. Update Parts checks it again.")
                                                       : tr("Changed %1 to fit.").arg(adapted.files.join(QStringLiteral(", "))));
}

bool DesktopWorkspace::MayAdapt(const std::vector<std::string>& files) {
    constexpr std::size_t kMostNames = 12;
    QStringList names;
    for (const auto& file : files) {
        names << QDir::toNativeSeparators(QString::fromStdString(file));
    }
    QMessageBox box(QMessageBox::Question, tr("Change Part Files"),
                    files.size() == 1 ? tr("This part no longer fits, so its file has to change:") : tr("These %1 parts no longer fit, so their files have to change:").arg(files.size()),
                    QMessageBox::Yes | QMessageBox::No, this);
    box.setObjectName(QStringLiteral("adaptQuestion"));
    box.setTextFormat(Qt::PlainText);
    QString list = names.mid(0, kMostNames).join(QLatin1Char('\n'));
    if (files.size() > kMostNames) {
        list += QLatin1Char('\n') + tr("and %1 more, see the details").arg(files.size() - kMostNames);
        box.setDetailedText(names.join(QLatin1Char('\n')));
    }
    box.setInformativeText(list + QStringLiteral("\n\n") + tr("Other assemblies with the same parts change too. Undo does not bring the old sizes back. Go ahead?"));
    box.setDefaultButton(QMessageBox::No);
    return box.exec() == QMessageBox::Yes;
}

DesktopWorkspace::Adapted DesktopWorkspace::AdaptParts(const std::string& agreed) {
    Adapted out;
    std::set<std::string> allowed{agreed};
    for (int round = 0; round < kMostRounds; ++round) {
        const auto changes = document::ChangesToAdapt(session_);
        if (changes.empty()) {
            return out;
        }
        std::vector<std::string> asked;
        for (const auto& change : changes) {
            const QString file = QString::fromStdString(change.file);
            if (DocumentAt(file)) {
                out.problem = tr("%1 has to change to fit, but it is open. Save and close it, then click Update Parts.").arg(QFileInfo(file).completeBaseName());
                return out;
            }
            if (!allowed.contains(change.file)) {
                asked.push_back(change.file);
            }
        }
        // One part can move another, so a later round can come to files that were not asked for yet.
        if (!asked.empty() && !MayAdapt(asked)) {
            out.declined = true;
            return out;
        }
        allowed.insert(asked.begin(), asked.end());
        QGuiApplication::setOverrideCursor(Qt::WaitCursor);
        for (const auto& change : changes) {
            const QString name = QFileInfo(QString::fromStdString(change.file)).completeBaseName();
            const OwnWrite own(QString::fromStdString(change.file));
            if (const auto done = document::AdaptFile(change, components_); !done) {
                out.problem = tr("%1 could not change to fit: %2").arg(name, QString::fromStdString(done.error));
                break;
            }
            if (!out.files.contains(name)) {
                out.files << name;
            }
        }
        // Also what was changed before a problem
        const auto loaded = session_.ReloadComponents(components_);
        QGuiApplication::restoreOverrideCursor();
        if (!loaded.ok && out.problem.isEmpty()) {
            out.problem = QString::fromStdString(loaded.error);
        }
        if (!out.problem.isEmpty()) {
            return out;
        }
    }
    if (!document::ChangesToAdapt(session_).empty()) {
        out.problem = tr("The sizes that follow each other do not come to rest. Look at them under Adapt Size.");
    }
    return out;
}

} // namespace spark3d::ui::desktop
