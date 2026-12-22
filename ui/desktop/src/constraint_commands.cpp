// Constraints and joints between the parts of an assembly, and dragging them.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "feature_form.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"

#include <QCheckBox>
#include <QComboBox>

#include <algorithm>
#include <utility>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::ConstraintKind;
using document::FeatureNode;
using document::FeatureType;

namespace {

ConstraintKind KindOf(const FeatureNode& f) {
    const auto kind = f.parameters.find(param::kKind);
    return static_cast<ConstraintKind>(kind == f.parameters.end() ? 0 : static_cast<int>(kind->second));
}

struct KindName {
    ConstraintKind kind;
    const char* label; // In the panel
    const char* name;  // Of the new feature
};
constexpr std::array kConstraints{
    KindName{ConstraintKind::Mate, QT_TRANSLATE_NOOP("DesktopWorkspace", "Mate (against each other)"), "Mate"},
    KindName{ConstraintKind::Flush, QT_TRANSLATE_NOOP("DesktopWorkspace", "Flush (level)"), "Flush"},
    KindName{ConstraintKind::Angle, QT_TRANSLATE_NOOP("DesktopWorkspace", "Angle"), "Angle"},
    KindName{ConstraintKind::Tangent, QT_TRANSLATE_NOOP("DesktopWorkspace", "Tangent (a round face touches)"), "Tangent"},
    KindName{ConstraintKind::Insert, QT_TRANSLATE_NOOP("DesktopWorkspace", "Insert (bolt in a hole)"), "Insert"}};
constexpr std::array kJoints{
    KindName{ConstraintKind::Rigid, QT_TRANSLATE_NOOP("DesktopWorkspace", "Rigid (no motion)"), "Rigid Joint"},
    KindName{ConstraintKind::Rotational, QT_TRANSLATE_NOOP("DesktopWorkspace", "Rotational (turns)"), "Rotational Joint"},
    KindName{ConstraintKind::Slider, QT_TRANSLATE_NOOP("DesktopWorkspace", "Slider (slides)"), "Slider Joint"},
    KindName{ConstraintKind::Cylindrical, QT_TRANSLATE_NOOP("DesktopWorkspace", "Cylindrical (turns and slides)"),
             "Cylindrical Joint"},
    KindName{ConstraintKind::Planar, QT_TRANSLATE_NOOP("DesktopWorkspace", "Planar (slides on a face)"), "Planar Joint"},
    KindName{ConstraintKind::Ball, QT_TRANSLATE_NOOP("DesktopWorkspace", "Ball (turns every way)"), "Ball Joint"}};

} // namespace

bool DesktopWorkspace::HasComponents() const {
    const auto features = session_.ListFeatures();
    return std::any_of(features.begin(), features.end(),
                       [](const auto& f) { return f.type == FeatureType::Component && document::IsActive(f); });
}

void DesktopWorkspace::HoldParts(ConstraintKind kind) {
    if (session_.ListBodies().size() < 2) {
        Refuse(tr("Place at least 2 parts first."));
        return;
    }
    auto f = NewFeature(FeatureType::Constraint, "");
    f.parameters[param::kKind] = static_cast<double>(kind);
    {
        ParameterDialog panel(assembly::IsJoint(kind) ? tr("Place Joint") : tr("Place Constraint"), this);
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
    f.name = assembly::IsJoint(kind) ? name(kJoints) : name(kConstraints);
    Commit(f, tr("Added %1 to the history.").arg(QString::fromStdString(f.name)));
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
    const auto drag = session_.DragComponent(bodyId, grabbed);
    if (drag) {
        drag_ = drag.value;
    } else {
        emit StatusMessage(QString::fromStdString(drag.error) + QLatin1Char('.'));
    }
}

void DesktopWorkspace::DragBodyTo(const kernel::Vec3& target) {
    if (explodedDrag_) {
        DragExploded(target);
        return;
    }
    if (!drag_ || !viewport_) {
        return;
    }
    dragged_ = drag_->To(target);
    std::vector<viewport::BodyShift> shifts;
    for (const auto& part : dragged_) {
        if (const auto f = session_.GetFeature(part.featureId)) {
            shifts.push_back({part.bodyId, document::MotionBetween(f->plane, part.place)});
        }
    }
    viewport_->SetBodyShifts(shifts);
}

void DesktopWorkspace::FinishBodyDrag() {
    if (std::exchange(explodedDrag_, std::nullopt)) {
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

    const auto side = [this](const char* name, const QString& label, const QString& request, const std::string& bodyId,
                             const std::string& itemId) {
        auto* field = Pick(name, label, request, {Kind::Face, Kind::Edge});
        if (!itemId.empty()) {
            Fill(field, itemId.find("/edge/") == std::string::npos ? Kind::Face : Kind::Edge, bodyId, {itemId});
        }
        return field;
    };
    auto* first = side("first", Tr("On the 1st part:"), Tr("Select a face or an edge of one part"), start_.toolBodyId,
                       start_.toolFaceId);
    auto* second = side("second", Tr("On the 2nd part:"), Tr("Select a face or an edge of another part"),
                        start_.targetBodyId, start_.targetFaceId);
    OnRead([first, second](FeatureNode& f) {
        f.toolBodyId = first->BodyId();
        f.toolFaceId = first->FirstId();
        f.targetBodyId = second->BodyId();
        f.targetFaceId = second->FirstId();
    });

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
        const bool held = driven->isChecked();
        panel_.SetShown(offset, k != ConstraintKind::Angle && k != ConstraintKind::Tangent && k != ConstraintKind::Ball &&
                                    (!assembly::CanSlide(k) || held));
        panel_.SetShown(angle, k == ConstraintKind::Angle || k == ConstraintKind::Rigid || k == ConstraintKind::Slider ||
                                   (assembly::CanTurn(k) && held));
        panel_.SetShown(flipped, k == ConstraintKind::Insert || k == ConstraintKind::Tangent ||
                                     (assembly::IsJoint(k) && k != ConstraintKind::Ball));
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
