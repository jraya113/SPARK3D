#include "simulation.hpp"

#include "parameter_dialog.hpp"
#include "simulation_names.hpp"
#include "simulation_panel_parts.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>

#include <algorithm>
#include <functional>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;
using simulation::StudyKind;
using simulation::SupportKind;
using viewport::SelectionKind;

// --- Shared by the panels ---

PickField* Simulation::AddFaces(ParameterDialog& panel, const Study& study, const std::vector<std::string>& ids, bool isNew, bool isOptional) {
    PickField field;
    field.optional = isOptional;
    const auto bodies = simulation::BodiesOf(study);
    const auto takes = [&bodies](const std::string& id) { return std::ranges::find(bodies, id) != bodies.end(); };
    field.request = tr("Select faces of %1").arg(NamesOf(study));
    field.manyBodies = bodies.size() > 1;
    field.kinds = {SelectionKind::Face};
    field.many = true;
    if (isNew) {
        // What was selected before the command
        for (const auto& item : workspace_.selectedItems_) {
            if (item.kind == SelectionKind::Face && takes(item.bodyId)) {
                field.items.push_back(item);
            }
        }
    }
    for (const auto& id : ids) {
        if (const auto index = FaceIndex(study, id)) {
            const auto face = simulation::BodyAndFace(study, id);
            field.items.push_back({SelectionKind::Face, face.bodyId, face.faceId, *index, face.faceId});
        }
    }
    return panel.AddPickField(QStringLiteral("faces"), tr("Faces:"), std::move(field));
}

QString Simulation::FacesProblem(const Study& study, const PickField& faces) const {
    const auto bodies = simulation::BodiesOf(study);
    if (std::ranges::all_of(faces.items, [&bodies](const auto& item) { return std::ranges::find(bodies, item.bodyId) != bodies.end(); })) {
        return {};
    }
    return (bodies.size() == 1 ? tr("The study %1 is about %2. Select faces of that body.") : tr("The study %1 is about %2. Select faces of these bodies."))
        .arg(Text(study.name), NamesOf(study));
}

std::vector<std::string> Simulation::FaceKeys(const Study& study, const PickField& faces) {
    std::vector<std::string> keys;
    for (const auto& item : faces.items) {
        if (item.kind == SelectionKind::Face) {
            keys.push_back(simulation::FaceKey(study, item.bodyId, item.subId));
        }
    }
    return keys;
}

void Simulation::Follow(ParameterDialog& panel, std::function<Study()> current) {
    ClearResult(); // Faces are picked on the model.
    const auto show = [this, current]() {
        const Study study = current();
        ShowSymbols(&study);
    };
    connect(&panel, &ParameterDialog::ValueChanged, this, show);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { workspace_.ShowPickField(*panel.ActiveField()); });
    show();
}

void Simulation::EndPanel() {
    workspace_.Select({});
    workspace_.ResetPicking();
    UpdateView();
}

// --- Supports ---

bool Simulation::SupportPanel(const Study& study, simulation::Support& support, bool isNew) {
    ParameterDialog panel(tr(simulation::TitleOf(support.kind)), &workspace_);
    auto* faces = AddFaces(panel, study, support.faceIds, isNew);
    auto* name = panel.AddText(QStringLiteral("itemName"), tr("Name:"), Text(support.name));
    std::vector<std::function<void(simulation::Support&)>> reads;
    if (support.kind == SupportKind::Pin) {
        auto* radial = panel.AddCheck(QStringLiteral("holdsRadial"), tr("Hold across the axis"), support.holdsRadial);
        auto* axial = panel.AddCheck(QStringLiteral("holdsAxial"), tr("Hold along the axis"), support.holdsAxial);
        auto* turning = panel.AddCheck(QStringLiteral("holdsTurning"), tr("Stop it from turning"), support.holdsTurning);
        reads.push_back([radial, axial, turning](simulation::Support& s) {
            s.holdsRadial = radial->isChecked();
            s.holdsAxial = axial->isChecked();
            s.holdsTurning = turning->isChecked();
        });
    }
    if (support.kind == SupportKind::Displacement) {
        for (std::size_t i = 0; i < 3; ++i) {
            const QString axis = QStringLiteral("XYZ").mid(static_cast<qsizetype>(i), 1);
            const auto& given = support.displacement[i];
            auto* on = panel.AddCheck(QStringLiteral("moves%1").arg(axis), tr("Set the movement along %1").arg(axis), given.has_value());
            auto* distance = panel.AddLength(QStringLiteral("distance%1").arg(axis), tr("%1 distance:").arg(axis), given.value_or(0.0), -1.0e5, 1.0e5);
            panel.SetShown(distance, on->isChecked());
            connect(on, &QCheckBox::toggled, &panel, [&panel, distance](bool checked) { panel.SetShown(distance, checked); });
            reads.push_back([on, distance, i](simulation::Support& s) {
                s.displacement[i] = on->isChecked() ? std::optional(distance->value()) : std::nullopt;
            });
        }
    }
    const auto read = [&]() {
        simulation::Support now = support;
        now.faceIds = FaceKeys(study, *faces);
        if (const auto text = name->text().trimmed(); !text.isEmpty()) {
            now.name = text.toStdString();
        }
        for (const auto& write : reads) {
            write(now);
        }
        return now;
    };
    panel.SetCheck([&]() -> QString {
        const auto now = read();
        if (const QString problem = FacesProblem(study, *faces); !problem.isEmpty()) {
            return problem;
        }
        if (now.kind == SupportKind::Pin) {
            for (const auto& item : faces->items) {
                for (const auto& face : workspace_.session_.ListFaces(item.bodyId)) {
                    if (face.currentIndex == item.occtIndex && face.info.surfaceType != kernel::FaceSurfaceType::Cylinder) {
                        return tr("A pin holds round faces. Select the wall of a hole or of a shaft.");
                    }
                }
            }
            if (!now.holdsRadial && !now.holdsAxial && !now.holdsTurning) {
                return tr("Choose what the pin holds.");
            }
        }
        if (now.kind == SupportKind::Displacement &&
            std::none_of(now.displacement.begin(), now.displacement.end(), [](const auto& d) { return d.has_value(); })) {
            return tr("Set the movement along at least one axis.");
        }
        return {};
    });
    Follow(panel, [&]() {
        Study now = study;
        Put(now.supports, read());
        return now;
    });
    const bool accepted = panel.Run();
    if (accepted) {
        support = read();
    }
    EndPanel();
    return accepted;
}

void Simulation::OnSupport(SupportKind kind) {
    auto study = CurrentStudy();
    if (!study) {
        return;
    }
    simulation::Support support;
    support.id = editor_.Get().nextId;
    support.kind = kind;
    support.name = FreshName(study->supports, simulation::TitleOf(kind));
    if (SupportPanel(*study, support, true)) {
        study->supports.push_back(support);
        Store(std::move(*study), support.id + 1, tr("Added %1.").arg(Text(support.name)));
    }
}

// --- Mesh ---

void Simulation::OnMeshSettings() {
    auto study = CurrentStudy();
    if (!study) {
        return;
    }
    ParameterDialog panel(tr("Mesh Settings"), &workspace_);
    auto* automatic = panel.AddCheck(QStringLiteral("automaticSize"), tr("Choose the element size for me"), study->elementSize <= 0.0);
    auto* size = panel.AddLength(QStringLiteral("elementSize"), tr("Element size:"), study->elementSize > 0.0 ? study->elementSize : 5.0, 0.01, 1.0e5);
    panel.SetShown(size, !automatic->isChecked());
    connect(automatic, &QCheckBox::toggled, &panel, [&](bool on) { panel.SetShown(size, !on); });
    panel.AddNote(QStringLiteral("meshNote"))->setText(tr("Smaller elements give more exact results and take longer."));
    QDoubleSpinBox* holes = nullptr;
    if (study->kind != StudyKind::Flow && study->kind != StudyKind::Cooling) {
        holes = panel.AddLength(QStringLiteral("leftOutHoles"), tr("Leave out holes up to:"), study->leftOutHoles, 0.0, 1.0e5);
        panel.AddNote(QStringLiteral("holesNote"))->setText(tr("Many small holes take long. Leave them out where they don't matter. 0 keeps all."));
    }
    const bool accepted = panel.Run();
    const double chosen = automatic->isChecked() ? 0.0 : size->value();
    EndPanel();
    if (accepted) {
        study->elementSize = chosen;
        if (holes) {
            study->leftOutHoles = holes->value();
        }
        Store(std::move(*study), 0, chosen > 0.0 ? tr("The elements will be about %1 large.").arg(viewport::LengthText(chosen, workspace_.Unit()))
                                                 : tr("SPARK3D chooses the element size."));
    }
}

bool Simulation::LocalSizePanel(const Study& study, simulation::LocalSize& local, bool isNew) {
    ParameterDialog panel(tr("Local Size"), &workspace_);
    auto* faces = AddFaces(panel, study, local.faceIds, isNew);
    auto* size = panel.AddLength(QStringLiteral("elementSize"), tr("Element size:"), local.size, 0.01, 1.0e5);
    panel.SetCheck([&]() { return FacesProblem(study, *faces); });
    Follow(panel, [&]() { return study; });
    const bool accepted = panel.Run();
    if (accepted) {
        local.faceIds = FaceKeys(study, *faces);
        local.size = size->value();
    }
    EndPanel();
    return accepted;
}

void Simulation::OnLocalSize() {
    auto study = CurrentStudy();
    if (!study) {
        return;
    }
    if (study->kind == StudyKind::Flow || study->kind == StudyKind::Cooling) {
        workspace_.Refuse(tr("Flow studies choose small elements at the walls by themselves. Use Mesh Settings to change them all."));
        return;
    }
    simulation::LocalSize local;
    local.id = editor_.Get().nextId;
    if (LocalSizePanel(*study, local, true)) {
        study->localSizes.push_back(local);
        Store(std::move(*study), local.id + 1, tr("These faces get smaller elements."));
    }
}

// --- From the browser ---

void Simulation::EditItem(int studyId, int itemId) {
    const auto* found = Find(studyId);
    if (!found) {
        return;
    }
    if (std::ranges::find(found->contacts, itemId, &simulation::Contact::id) != found->contacts.end()) {
        OnContacts(itemId);
        return;
    }
    Study study = *found;
    bool changed = false;
    if (auto* support = ById(study.supports, itemId)) {
        changed = SupportPanel(*found, *support, false);
    } else if (auto* load = ById(study.loads, itemId)) {
        changed = LoadPanel(*found, *load, false);
    } else if (auto* size = ById(study.localSizes, itemId)) {
        changed = LocalSizePanel(*found, *size, false);
    }
    if (changed) {
        Store(std::move(study), 0, tr("Changed the study."));
    }
}

void Simulation::DeleteItem(int studyId, int itemId) {
    const auto* found = Find(studyId);
    if (!found) {
        return;
    }
    Study study = *found;
    const auto is = [itemId](const auto& item) { return item.id == itemId; };
    std::erase_if(study.supports, is);
    std::erase_if(study.loads, is);
    std::erase_if(study.localSizes, is);
    std::erase_if(study.contacts, is);
    Store(std::move(study), 0, tr("Deleted it from the study. Undo brings it back."));
}

} // namespace spark3d::ui::desktop
