// Constraints and joints between the parts of an assembly, and dragging them.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "assemble_tool.hpp"
#include "constraint_names.hpp"
#include "feature_form.hpp"
#include "move_tool.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/feature_params.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QToolButton>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::ConstraintKind;
using document::FeatureNode;
using document::FeatureType;

bool DesktopWorkspace::HasComponents() const {
    const auto features = session_.ListFeatures();
    return std::any_of(features.begin(), features.end(),
                       [](const auto& f) { return f.type == FeatureType::Component && document::IsActive(f); });
}

void DesktopWorkspace::HoldParts(ConstraintKind kind, bool asBuilt) {
    if (session_.ListBodies().size() < 2) {
        Refuse(tr("Place at least 2 parts first."));
        return;
    }
    auto f = NewFeature(FeatureType::Constraint, "");
    f.parameters[param::kKind] = static_cast<double>(kind);
    if (asBuilt) {
        f.parameters[param::kAsBuilt] = 1.0;
    }
    {
        ParameterDialog panel(asBuilt                                ? tr("As-built Joint")
                              : kind == ConstraintKind::RigidGroup ? tr("Rigid Group")
                              : kind == ConstraintKind::ContactSet ? tr("Contact Set")
                              : assembly::IsMotion(kind)           ? tr("Link Motion")
                              : assembly::IsJoint(kind)            ? tr("Place Joint")
                                                                   : tr("Place Constraint"),
                              this);
        FeatureForm form(*this, panel, f);
        if (!form.Build() || !form.Run()) {
            return;
        }
        f = form.Read();
    }
    const auto name = [&](const auto& kinds) {
        const auto found = std::find_if(kinds.begin(), kinds.end(), [&](const auto& k) { return k.kind == KindOf(f); });
        return found == kinds.end() ? "Constraint" : found->name;
    };
    f.name = kind == ConstraintKind::RigidGroup   ? "Rigid Group"
             : kind == ConstraintKind::ContactSet ? "Contact Set"
             : assembly::IsMotion(kind)           ? name(kMotions)
             : assembly::IsJoint(kind)            ? name(kJoints)
                                                  : name(kConstraints);
    if (Commit(f, tr("Added %1 to the history.").arg(QString::fromStdString(f.name)))) {
        HintToGround();
    }
}

void DesktopWorkspace::HintToGround() {
    int constraints = 0;
    const auto features = session_.ListFeatures();
    for (const auto& body : session_.ListBodies()) {
        if (!document::ComponentOfBody(features, body.id).component) {
            return; // A body that was modeled here stands still.
        }
    }
    for (const auto& f : features) {
        if (!document::IsActive(f)) {
            continue;
        }
        if (const auto grounded = f.parameters.find(param::kGrounded);
            f.type == FeatureType::Component && grounded != f.parameters.end() && grounded->second != 0.0) {
            return;
        }
        constraints += f.type == FeatureType::Constraint && !document::HoldsOnSeat(f, f.targetBodyId) ? 1 : 0;
    }
    if (constraints == 1) { // Once is enough.
        emit StatusMessage(tr("No part is grounded yet. Right-click a part in the browser and choose Grounded to hold it in place."));
    }
}

void DesktopWorkspace::ShowPosition(FeatureNode& joint) const {
    const auto state = session_.GetAssemblyState();
    const auto now = state.joints.find(joint.id);
    const auto driven = joint.parameters.find(param::kDriven);
    if (now == state.joints.end() || (driven != joint.parameters.end() && driven->second != 0.0)) {
        return;
    }
    if (assembly::CanSlide(KindOf(joint))) {
        joint.parameters[param::kOffset] = now->second.slide;
    }
    if (assembly::CanTurn(KindOf(joint))) {
        joint.parameters[param::kAngleDeg] = now->second.turnDeg;
    }
}

void DesktopWorkspace::StartBodyDrag(const std::string& bodyId, const kernel::Vec3& grabbed) {
    drag_.reset();
    dragged_.clear();
    explodedDrag_.reset();
    formDragBody_.clear();
    if (moveTool_->IsRunning()) {
        moveTool_->Grab(bodyId, grabbed);
        return;
    }
    if (formDrag_) {
        formDragBody_ = bodyId;
        formDrag_(bodyId, grabbed, true);
        return;
    }
    if (inSketch_ || drawingShown_ || ParameterDialog::Current()) {
        return;
    }
    if (exploded_.on) {
        const auto moved = exploded_.moved.find(bodyId);
        explodedDrag_ = {bodyId, grabbed, moved == exploded_.moved.end() ? kernel::Vec3{} : moved->second};
        return;
    }
    if (!HasComponents()) {
        return;
    }
    kernel::Vec3 at = grabbed;
    if (const auto loose = loose_.find(bodyId); loose != loose_.end()) {
        at = document::PointIn(document::MotionBetween(loose->second, {}), grabbed); // Where it belongs
    }
    if (!loose_.empty()) {
        loose_.clear(); // As in Autodesk Inventor, the relationships hold again.
        ShowExploded();
    }
    const auto drag = session_.DragComponent(bodyId, at);
    if (drag) {
        drag_ = drag.value;
        stoppedAt_.clear();
        if (const auto inside = drag_->OverlappedBefore(); !inside.empty()) {
            emit StatusMessage(tr("%1 and %2 were in each other already, so they do not stop each other.")
                                   .arg(NameOfPart(inside.front().first), NameOfPart(inside.front().second)));
        }
    } else {
        emit StatusMessage(QString::fromStdString(drag.error) + QLatin1Char('.'));
    }
}

void DesktopWorkspace::DragBodyTo(const kernel::Vec3& target) {
    if (moveTool_->IsRunning()) {
        moveTool_->DragTo(target);
        return;
    }
    if (formDrag_ && !formDragBody_.empty()) {
        formDrag_(formDragBody_, target, false);
        return;
    }
    if (explodedDrag_) {
        DragExploded(target);
        return;
    }
    if (!drag_ || !viewport_) {
        return;
    }
    dragged_ = drag_->To(target);
    ShowPlaces(dragged_);
    const auto stopped = drag_->StoppedBy();
    const QString message = stopped ? tr("%1 touches %2.").arg(NameOfPart(stopped->first), NameOfPart(stopped->second)) : QString();
    if (message != stoppedAt_ && !message.isEmpty()) {
        emit StatusMessage(message);
    }
    stoppedAt_ = message;
}

void DesktopWorkspace::FinishBodyDrag() {
    if (moveTool_->IsRunning()) {
        moveTool_->Drop();
        return;
    }
    if (std::exchange(explodedDrag_, std::nullopt)) {
        if (presentation_) {
            StoreShownView(tr("Moved the part in this view."));
            return;
        }
        UpdateDocumentTitle();
        return;
    }
    if (!std::exchange(drag_, nullptr)) {
        return;
    }
    const auto places = std::exchange(dragged_, {});
    if (!places.empty() && !Report(session_.SetComponentPlaces(places), tr("Moved the part.")) && viewport_) {
        viewport_->SetBodyShifts({});
    }
}

void FeatureForm::Limits(const char* limited, const char* min, const char* max, const QString& label, Unit unit,
                         const std::function<bool()>& applies) {
    auto* on = Check(limited, limited, label);
    const bool angle = unit == Unit::Angle;
    auto* from = Number(min, min, Tr("From:"), unit, angle ? -90.0 : 0.0, -kReach, kReach);
    auto* to = Number(max, max, Tr("To:"), unit, angle ? 90.0 : 10.0, -kReach, kReach);
    OnChange([=, this]() {
        panel_.SetShown(on, applies());
        panel_.SetShown(from, applies() && on->isChecked());
        panel_.SetShown(to, applies() && on->isChecked());
    });
}

PickField* FeatureForm::Side(const char* name, const QString& label, const QString& request, const std::string& bodyId,
                             const std::string& itemId, PickField::Points points) {
    const bool more = points != PickField::Points::None;
    auto* field = Pick(name, label, request, more ? std::vector{Kind::Face, Kind::Edge, Kind::Datum} : std::vector{Kind::Face, Kind::Edge});
    field->points = points;
    if (more && !itemId.empty() && (bodyId.empty() || itemId.starts_with(document::PartDatumId(bodyId, {})))) {
        panel_.SetItems(field, {workspace_.DatumItem(itemId)});
    } else if (!itemId.empty()) {
        Fill(field, itemId.find("/face/") == std::string::npos ? Kind::Edge : Kind::Face, bodyId, {itemId});
    }
    return field;
}

PickField* FeatureForm::PickMiddlePlane() {
    auto* middle = Pick("middle", Tr("Middle plane:"), Tr("Select a flat face, or a plane in the browser"), {Kind::Face, Kind::Datum});
    if (!start_.targetFaceIds.empty()) {
        const std::string& id = start_.targetFaceIds.front();
        const std::string body = document::BodyOfItem(id);
        if (body.empty() || id.starts_with(document::PartDatumId(body, {}))) {
            panel_.SetItems(middle, {workspace_.DatumItem(id)});
        } else {
            Fill(middle, Kind::Face, body, {id});
        }
    }
    OnRead([middle](FeatureNode& f) {
        f.targetFaceIds.clear();
        if (middle->shown && !middle->items.empty()) {
            f.targetFaceIds.push_back(middle->FirstId());
        }
    });
    return middle;
}

void FeatureForm::Motion() {
    auto* type = panel_.AddChoice(QStringLiteral("type"), Tr("Type:"), {});
    for (const auto& k : kMotions) {
        type->addItem(Tr(k.label), static_cast<int>(k.kind));
    }
    type->setCurrentIndex(type->findData(static_cast<int>(KindOf(start_))));
    const auto kind = [type]() { return static_cast<ConstraintKind>(type->currentData().toInt()); };

    panel_.SetSection(ParameterDialog::Section::Input);
    auto* firstJoint = panel_.AddChoice(QStringLiteral("firstJoint"), Tr("Joint that turns:"), {});
    auto* secondJoint = panel_.AddChoice(QStringLiteral("secondJoint"), Tr("2nd joint:"), {});
    // Each list has only the joints that can move as this type needs it.
    const auto list = [this](QComboBox* choice, std::size_t which, auto fits) {
        const QString chosen = choice->count() > 0                         ? choice->currentData().toString()
                               : which < start_.referenceFeatureIds.size() ? QString::fromStdString(start_.referenceFeatureIds[which])
                                                                           : QString();
        choice->clear();
        for (const auto& f : workspace_.session_.ListFeatures()) {
            if (f.type == FeatureType::Constraint && document::IsActive(f) && fits(KindOf(f))) {
                choice->addItem(QString::fromStdString(f.name), QString::fromStdString(f.id));
            }
        }
        const int found = choice->findData(chosen);
        choice->setCurrentIndex(found >= 0 ? found : std::min(static_cast<int>(which), choice->count() - 1));
    };
    const auto fillJoints = [=]() {
        const auto k = kind();
        list(firstJoint, 0, [k](ConstraintKind j) { return assembly::CanTurn(j) && (k != ConstraintKind::Screw || assembly::CanSlide(j)); });
        list(secondJoint, k == ConstraintKind::Gear ? 1 : 0,
             [k](ConstraintKind j) { return k == ConstraintKind::Gear ? assembly::CanTurn(j) : assembly::CanSlide(j); });
    };
    if (start_.referenceFeatureIds.size() > 1) {
        // The list for a rack begins with its first entry, so the joint of the feature is chosen here.
        fillJoints();
        secondJoint->setCurrentIndex(secondJoint->findData(QString::fromStdString(start_.referenceFeatureIds[1])));
    } else {
        fillJoints();
    }
    connect(type, &QComboBox::currentIndexChanged, this, fillJoints);

    auto* outline = Side("outline", Tr("Cam or slot:"), Tr("Select a side face or a wall"),
                         start_.toolBodyId, start_.toolFaceId);
    auto* follower = Side("follower", Tr("Follower or pin:"), Tr("Select the round or flat face that follows"),
                          start_.targetBodyId, start_.targetFaceId);
    panel_.SetSection(ParameterDialog::Section::Behavior);

    auto* firstCount = Count(param::kFirstCount, "firstCount", Tr("Teeth, 1st gear:"), 20);
    auto* secondCount = Count(param::kSecondCount, "secondCount", Tr("Teeth, 2nd gear:"), 40);
    for (auto* count : {firstCount, secondCount}) {
        count->setToolTip(Tr("For a belt, use the diameters of the wheels as whole numbers"));
    }
    auto* pitch = Positive(param::kPitch, "pitch", Tr("Distance per turn:"), 10.0);
    auto* flipped = Check(param::kFlipped, "flipped", Tr("The other way round"));
    OnRead([=](FeatureNode& f) {
        const auto k = kind();
        f.parameters[param::kKind] = static_cast<double>(k);
        f.parameters.erase(param::kAngleDeg); // The joints stay as they stand to each other now.
        f.referenceFeatureIds.clear();
        f.toolBodyId.clear();
        f.toolFaceId.clear();
        f.targetBodyId.clear();
        f.targetFaceId.clear();
        if (assembly::IsLink(k)) {
            f.referenceFeatureIds.push_back(firstJoint->currentData().toString().toStdString());
            if (k != ConstraintKind::Screw) {
                f.referenceFeatureIds.push_back(secondJoint->currentData().toString().toStdString());
            }
        } else {
            f.toolBodyId = outline->BodyId();
            f.toolFaceId = outline->FirstId();
            f.targetBodyId = follower->BodyId();
            f.targetFaceId = follower->FirstId();
        }
    });
    OnChange([=, this]() {
        const auto k = kind();
        const bool link = assembly::IsLink(k);
        panel_.SetShown(firstJoint, link);
        panel_.SetShown(secondJoint, link && k != ConstraintKind::Screw);
        panel_.SetShown(outline->button, !link);
        panel_.SetShown(follower->button, !link);
        panel_.SetShown(firstCount, k == ConstraintKind::Gear);
        panel_.SetShown(secondCount, k == ConstraintKind::Gear);
        panel_.SetShown(pitch, k == ConstraintKind::Rack || k == ConstraintKind::Screw);
        panel_.SetShown(flipped, link);
        flipped->setText(k == ConstraintKind::Gear    ? Tr("Both turn the same way")
                         : k == ConstraintKind::Screw ? Tr("Left-handed thread")
                                                      : Tr("The other way round"));
    });
}

void FeatureForm::Hold() {
    const bool joint = assembly::IsJoint(KindOf(start_));
    auto* type = panel_.AddChoice(QStringLiteral("type"), Tr("Type:"), {});
    const auto list = [&](const auto& kinds) {
        for (const auto& k : kinds) {
            type->addItem(Tr(k.label), static_cast<int>(k.kind));
        }
    };
    joint ? list(kJoints) : list(kConstraints);
    type->setCurrentIndex(type->findData(static_cast<int>(KindOf(start_))));
    OnRead([type](FeatureNode& f) { f.parameters[param::kKind] = type->currentData().toDouble(); });

    const bool asBuilt = Value(param::kAsBuilt, 0.0) != 0.0;
    const auto points = joint ? PickField::Points::Always : PickField::Points::Near;
    const auto first = PlaceOnPart("first", asBuilt ? Tr("Joint at:") : Tr("On the 1st part:"),
                                   Tr("Select a face or an edge of one part"), start_.toolBodyId, start_.toolFaceId, points);
    Place second;
    if (asBuilt) {
        second.pick = Pick("second", Tr("2nd part:"), Tr("Select the other part"), {Kind::Body});
        if (!start_.targetBodyId.empty()) {
            Fill(second.pick, Kind::Body, {}, {start_.targetBodyId});
        }
    } else {
        second = PlaceOnPart("second", Tr("On the 2nd part:"), Tr("Select a face or an edge of another part"), start_.targetBodyId,
                             start_.targetFaceId, points);
    }
    OnRead([first, second](FeatureNode& f) {
        f.toolBodyId = first.BodyId();
        f.toolFaceId = first.ItemId();
        f.targetBodyId = second.BodyId();
        f.targetFaceId = second.ItemId();
    });

    auto* middle = joint ? nullptr : PickMiddlePlane();

    const auto kind = [type]() { return static_cast<ConstraintKind>(type->currentData().toInt()); };
    auto* driven = Check(param::kDriven, "driven", Tr("Hold it at a position"));
    driven->setToolTip(Tr("Moves the joint to the values below and keeps it there"));
    auto* offset = Length(param::kOffset, "offset", Tr("Distance:"), 0.0);
    auto* angle = Angle(param::kAngleDeg, "angle", Tr("Angle:"), 0.0);
    auto* flipped = Check(param::kFlipped, "flipped", Tr("The other way round"));
    OnChange([=, this]() {
        const auto k = kind();
        const bool free = assembly::CanTurn(k) || assembly::CanSlide(k);
        panel_.SetShown(driven, free);
        if (middle) {
            panel_.SetShown(middle->button, k == ConstraintKind::Symmetry);
        }
        const bool held = driven->isChecked();
        panel_.SetShown(offset, k != ConstraintKind::Angle && k != ConstraintKind::Tangent && k != ConstraintKind::Ball &&
                                    k != ConstraintKind::Symmetry && k != ConstraintKind::Cam &&
                                    (assembly::CanSlide(k) ? held : !asBuilt));
        panel_.SetShown(angle, k == ConstraintKind::Angle ||
                                   (!asBuilt && (k == ConstraintKind::Rigid || k == ConstraintKind::Slider)) ||
                                   (assembly::CanTurn(k) && held));
        panel_.SetShown(flipped, k == ConstraintKind::Insert || k == ConstraintKind::Tangent || k == ConstraintKind::Symmetry ||
                                     (assembly::IsJoint(k) && k != ConstraintKind::Ball && !asBuilt));
        flipped->setText(k == ConstraintKind::Tangent ? Tr("On the inside") : Tr("The other way round"));
    });
    if (joint) {
        Limits(param::kTurnLimited, param::kTurnMin, param::kTurnMax, Tr("Limit the turn"), Unit::Angle,
               [=]() { return assembly::CanTurn(kind()) && !driven->isChecked(); });
        Limits(param::kSlideLimited, param::kSlideMin, param::kSlideMax, Tr("Limit the slide"), Unit::Length,
               [=]() { return assembly::CanSlide(kind()) && !driven->isChecked(); });
    }
}

} // namespace spark3d::ui::desktop
