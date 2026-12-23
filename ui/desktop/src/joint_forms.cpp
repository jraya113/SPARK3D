// Joints where the parts are, rigid groups, contact sets, joint origins, and copies with all of them.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "feature_form.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/component_copy.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/kernel/shape_placement.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QToolButton>

#include <algorithm>
#include <map>
#include <utility>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::ConstraintKind;
using document::FeatureNode;
using document::FeatureType;

namespace {

/// `frame` of a part, in the model.
kernel::Plane3 InModel(const kernel::Plane3& place, const kernel::Plane3& frame) {
    const auto& x = place.xDir;
    const auto& z = place.normal;
    const kernel::Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
    const auto turned = [&](const kernel::Vec3& v) {
        return kernel::Vec3{v.x * x.x + v.y * y.x + v.z * z.x, v.x * x.y + v.y * y.y + v.z * z.y, v.x * x.z + v.y * y.z + v.z * z.z};
    };
    const auto at = turned(frame.origin);
    return {{at.x + place.origin.x, at.y + place.origin.y, at.z + place.origin.z}, turned(frame.normal), turned(frame.xDir)};
}

} // namespace

QString DesktopWorkspace::NameOfPart(const std::string& bodyId) const {
    if (bodyId.empty()) {
        return tr("the assembly"); // One of its planes, axes or points
    }
    const auto features = session_.ListFeatures();
    if (const auto placed = document::ComponentOfBody(features, bodyId); placed.component) {
        const QString name = QString::fromStdString(placed.component->name);
        return placed.pattern ? tr("%1, copy %2 in %3")
                                    .arg(name, QString::fromStdString(bodyId.substr(bodyId.find_last_not_of("0123456789") + 1)),
                                         QString::fromStdString(placed.pattern->name))
                              : name;
    }
    const auto notes = document::ReadBrowserNotes(session_);
    const auto own = notes.bodyNames.find(bodyId);
    return own != notes.bodyNames.end() ? QString::fromStdString(own->second) : UsualNameOf(bodyId);
}

QString DesktopWorkspace::UsualNameOf(const std::string& bodyId) const {
    if (device_) { // The parts of a circuit board are known by what KiCad calls them, such as "R1 (10k)".
        const auto bodies = session_.ListBodies();
        const auto body = std::ranges::find(bodies, bodyId, &document::BodySummary::id);
        if (body != bodies.end()) {
            const auto reference = body->name.substr(0, body->name.find(" ("));
            if (reference == "Board" || std::ranges::find(device_->components, reference, &electronics::Component::reference) != device_->components.end()) {
                return QString::fromStdString(body->name);
            }
        }
    }
    return QString::fromStdString(document::BodyName({}, bodyId));
}

void DesktopWorkspace::ShowJointOrigins() {
    if (!viewport_) {
        return;
    }
    std::vector<kernel::Plane3> frames;
    for (const auto& f : session_.ListFeatures()) {
        if (!document::IsActive(f)) {
            continue;
        }
        if (f.type == FeatureType::JointOrigin && !hiddenBodies_.contains(f.targetBodyId)) {
            frames.push_back(f.plane);
        }
        if (f.type == FeatureType::Component && f.component && !hiddenBodies_.contains(f.outputBodyId)) {
            for (const auto& origin : f.component->jointOrigins) {
                frames.push_back(InModel(f.plane, origin.frame));
            }
        }
    }
    if (!frames.empty() || showsJointOrigins_) {
        viewport_->SetFrames(frames);
    }
    showsJointOrigins_ = !frames.empty();
}

void DesktopWorkspace::OnAsBuiltJoint() {
    HasComponents() ? HoldParts(ConstraintKind::Rotational, true) : Refuse(tr("Place at least 2 parts first."));
}

void DesktopWorkspace::OnRigidGroup() {
    HasComponents() ? HoldParts(ConstraintKind::RigidGroup) : Refuse(tr("Place at least 2 parts first."));
}

void DesktopWorkspace::OnContactSet() {
    HasComponents() ? HoldParts(ConstraintKind::ContactSet) : Refuse(tr("Place at least 2 parts first."));
}

void DesktopWorkspace::OnJointOrigin() {
    if (session_.ListBodies().empty()) {
        Refuse(tr("Model or place a part first."));
        return;
    }
    auto f = NewFeature(FeatureType::JointOrigin, "Joint Origin");
    {
        ParameterDialog panel(tr("Joint Origin"), this);
        FeatureForm form(*this, panel, f);
        if (!form.Build() || !form.Run()) {
            return;
        }
        f = form.Read();
    }
    Commit(f, tr("Added a joint origin. Joints offer it in place of a face."));
}

void DesktopWorkspace::OnCopyWithJoints() {
    const auto features = session_.ListFeatures();
    std::vector<std::string> bodies;
    const auto add = [&](const FeatureNode* component) {
        if (component && std::find(bodies.begin(), bodies.end(), component->outputBodyId) == bodies.end()) {
            bodies.push_back(component->outputBodyId);
        }
    };
    for (const auto& id : SelectedBodies()) {
        add(document::ComponentOfBody(features, id).component);
    }
    if (bodies.empty()) {
        if (const auto selected = SelectedComponent()) {
            add(&*selected);
        }
    }
    if (bodies.empty()) {
        Refuse(tr("Select the parts to copy first. Hold Ctrl to select more than one."));
        return;
    }
    kernel::Vec3 offset;
    std::map<std::string, document::ConstraintSide> outside;
    {
        double width = 0.0;
        for (const auto& id : bodies) {
            const auto box = session_.GetBodyBoundingBox(id);
            width = std::max(width, box ? box.value.SizeX() : 0.0);
        }
        ParameterDialog panel(bodies.size() == 1 ? tr("Copy %1").arg(NameOfPart(bodies.front())) : tr("Copy %1 Parts").arg(bodies.size()), this);
        std::vector<std::pair<std::string, PickField*>> picks;
        for (const auto& held : document::OutsideConstraints(features, bodies)) {
            PickField field;
            field.request = tr("Select a new place, or leave it out");
            field.kinds = {viewport::SelectionKind::Face, viewport::SelectionKind::Edge};
            field.optional = true;
            picks.emplace_back(held.featureId, panel.AddPickField(QString::fromStdString(held.featureId),
                                                                  tr("%1 on:").arg(QString::fromStdString(held.name)), std::move(field)));
        }
        const auto* x = panel.AddLength(QStringLiteral("x"), tr("Move by X:"), 1.2 * width, -1.0e5, 1.0e5);
        const auto* y = panel.AddLength(QStringLiteral("y"), tr("Move by Y:"), 0.0, -1.0e5, 1.0e5);
        const auto* z = panel.AddLength(QStringLiteral("z"), tr("Move by Z:"), 0.0, -1.0e5, 1.0e5);
        const auto before = selectedItems_;
        connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
        const bool accepted = panel.Run();
        ResetPicking();
        PickField again;
        again.items = before;
        again.many = true;
        ShowPickField(again);
        ResetPicking();
        if (!accepted) {
            return;
        }
        offset = {x->value(), y->value(), z->value()};
        for (const auto& [id, field] : picks) {
            if (!field->items.empty()) {
                outside[id] = {field->BodyId(), field->FirstId()};
            }
        }
    }
    const auto copies = document::CopyWithConstraints(session_.ExportState(), bodies, offset, outside);
    const auto held = std::count_if(copies.begin(), copies.end(), [](const auto& f) { return f.type == FeatureType::Constraint; });
    Report(session_.AddFeatures(copies), tr("Copied %1 with %2.").arg(tr("%n part(s)", nullptr, static_cast<int>(bodies.size())),
                                                                         tr("%n joint(s) and constraint(s)", nullptr, static_cast<int>(held))));
}

std::string FeatureForm::Place::BodyId() const {
    const std::string id = origin && origin->currentIndex() > 0 ? origin->currentData().toString().toStdString() : std::string();
    return id.empty() ? pick->BodyId() : id.substr(0, id.find('/'));
}

std::string FeatureForm::Place::ItemId() const {
    return origin && origin->currentIndex() > 0 ? origin->currentData().toString().toStdString() : pick->FirstId();
}

FeatureForm::Place FeatureForm::PlaceOnPart(const char* name, const QString& label, const QString& request, const std::string& bodyId,
                                            const std::string& itemId, PickField::Points points) {
    std::vector<std::pair<QString, std::string>> origins;
    for (const auto& f : workspace_.session_.ListFeatures()) {
        if (!document::IsActive(f)) {
            continue;
        }
        if (f.type == FeatureType::JointOrigin) {
            origins.emplace_back(Tr("%1 on %2").arg(QString::fromStdString(f.name), workspace_.NameOfPart(f.targetBodyId)),
                                 document::JointOriginId(f.targetBodyId, f.id));
        }
        if (f.type == FeatureType::Component && f.component) {
            for (const auto& origin : f.component->jointOrigins) {
                origins.emplace_back(Tr("%1 on %2").arg(QString::fromStdString(origin.name), QString::fromStdString(f.name)),
                                     document::JointOriginId(f.outputBodyId, origin.id, true));
            }
        }
    }
    Place place;
    const bool onOrigin = std::any_of(origins.begin(), origins.end(), [&](const auto& origin) { return origin.second == itemId; });
    if (!origins.empty()) {
        place.origin = panel_.AddChoice(QString::fromLatin1(name) + QStringLiteral("Origin"), label, {Tr("A face or an edge")});
        for (const auto& [text, id] : origins) {
            place.origin->addItem(text, QString::fromStdString(id));
        }
        if (onOrigin) {
            place.origin->setCurrentIndex(place.origin->findData(QString::fromStdString(itemId)));
        }
    }
    place.pick = Side(name, origins.empty() ? label : Tr("Face or edge:"), request, bodyId, onOrigin ? std::string() : itemId, points);
    if (place.origin) {
        OnChange([this, place]() { panel_.SetShown(place.pick->button, place.origin->currentIndex() == 0); });
    }
    return place;
}

void FeatureForm::PartSet() {
    const auto start = IsNew() ? workspace_.SelectedBodies() : start_.toolBodyIds; // The new field clears the selection.
    auto* parts = panel_.AddPickField(QStringLiteral("parts"), Tr("Parts:"),
                                      {nullptr, Tr("Select two or more parts"), {Kind::Body}, true, true, false, true, {}});
    Fill(parts, Kind::Body, {}, start);
    OnRead([parts](FeatureNode& f) { f.toolBodyIds = parts->Ids(Kind::Body); });
}

void FeatureForm::JointOrigin() {
    auto* at = Side("place", Tr("On:"), Tr("Select a face or an edge"), start_.targetBodyId, start_.targetFaceId);
    auto* second = Pick("second", Tr("Halfway to:"), Tr("Select a second face, or leave it out"), {Kind::Face, Kind::Edge}, false, true);
    if (!start_.toolFaceId.empty()) {
        Fill(second, start_.toolFaceId.find("/edge/") == std::string::npos ? Kind::Face : Kind::Edge, start_.toolBodyId, {start_.toolFaceId});
    }
    OnRead([at, second](FeatureNode& f) {
        f.targetBodyId = at->BodyId();
        f.targetFaceId = at->FirstId();
        f.toolBodyId = second->BodyId();
        f.toolFaceId = second->FirstId();
    });
    problemOfInputs_ = [this, at, second]() {
        return second->items.empty() || second->BodyId() == at->BodyId() ? QString() : Tr("Both faces have to be on the same part.");
    };
    Length(param::kDx, "x", Tr("Along X:"), 0.0);
    Length(param::kDy, "y", Tr("Along Y:"), 0.0);
    Length(param::kDz, "z", Tr("Along Z:"), 0.0);
    Angle(param::kAngleDeg, "angle", Tr("Turn around Z:"), 0.0);
    Check(param::kFlipped, "flipped", Tr("The other way round"));
}

} // namespace spark3d::ui::desktop
