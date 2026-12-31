// Tools that take the clicks in the 3D view to place parts and to move them out of the way.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "app_options.hpp"
#include "assemble_tool.hpp"
#ifdef SPARK3D_HAS_MOTION
#include "free_mode_controller.hpp"
#include "motion_controller.hpp"
#endif
#include "move_tool.hpp"
#include "parameter_dialog.hpp"
#include "place_tool.hpp"
#include "relation_marks.hpp"
#include "section_tool.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/viewport/viewport_widget.hpp"

#include <algorithm>
#include <utility>

#include <QTimer>

namespace spark3d::ui::desktop {

namespace param = document::param;
using document::FeatureNode;
using document::FeatureType;

namespace {

double ValueOf(const FeatureNode& f, const char* name) {
    const auto found = f.parameters.find(name);
    return found == f.parameters.end() ? 0.0 : found->second;
}

} // namespace

void DesktopWorkspace::BuildPartTools() {
    placeTool_ = new PlaceTool(this);
    connect(placeTool_, &PlaceTool::Message, this, &DesktopWorkspace::StatusMessage);
    moveTool_ = new MoveTool(
        {[this](const std::string& body) {
             const auto box = session_.GetBodyBoundingBox(body);
             return box ? std::optional(box.value) : std::nullopt;
         },
         [this](const std::string& body) {
             const auto features = session_.ListFeatures();
             const auto placed = document::ComponentOfBody(features, body);
             return placed.component && !placed.pattern;
         },
         [this](const MoveTool::Motions& motions, bool done) { ShowLoose(motions, done); }, [this]() { return loose_; }},
        this);
    connect(moveTool_, &MoveTool::Message, this, &DesktopWorkspace::StatusMessage);
    connect(moveTool_, &MoveTool::Message, this, &DesktopWorkspace::UpdateBodyDrags); // It has started or ended.
    BuildAssembleTool();
    relationMarks_ = new RelationMarks(
        [this](const kernel::Vec3& point) -> std::optional<QPointF> {
            const bool isInView = viewport_ && viewport_->parentWidget() == viewportHost_ && !drawingShown_ && !renderShown_ && !pdmShown_ && !inSketch_;
            const auto pixel = isInView ? viewport_->PixelOf(point) : std::nullopt;
            return pixel ? std::optional(QPointF(viewport_->mapTo(viewportHost_, pixel->toPoint()))) : std::nullopt;
        },
        viewportHost_);
    connect(relationMarks_, &RelationMarks::Clicked, this, [this](const QString& id) {
        if (const auto f = session_.GetFeature(id.toStdString())) {
            SelectParts({f->toolBodyId, f->targetBodyId});
            emit StatusMessage(RelationText(*f));
        }
    });
    connect(relationMarks_, &RelationMarks::Activated, this, [this](const QString& id) {
        QTimer::singleShot(0, this, [this, id]() { EditFeature(id); }); // The sign goes away with the change.
    });
    connect(relationMarks_, &RelationMarks::MenuWanted, this, [this](const QString& id, const QPoint& at) {
        QTimer::singleShot(0, this, [this, id, at]() { ShowRelationMenu(id, at); });
    });
}

bool DesktopWorkspace::IsToolRunning() const {
    return sectionTool_->IsRunning() || placeTool_->IsRunning() || moveTool_->IsRunning() || assembleTool_->IsRunning();
}

void DesktopWorkspace::FinishTools() {
    sectionTool_->Finish();
    placeTool_->Finish();
    moveTool_->Finish();
    assembleTool_->Finish();
#ifdef SPARK3D_HAS_MOTION
    if (auto* motion = MotionController::Of(*this)) {
        motion->Rest();
        FreeModeController::Of(*this)->PutBack();
    }
#endif
}

void DesktopWorkspace::HangOnPointer(const FeatureNode& component) {
    const auto& part = *component.component;
    placeTool_->Start(part.shape, part.bounds, QString::fromStdString(part.name), [this, component](const kernel::Plane3& place, bool grounded) {
        FeatureNode f = component;
        const bool first = IsFirstPart() != 0.0;
        const bool toOrigin = grounded || (first && Options().groundFirst);
        f.plane = toOrigin ? kernel::Plane3{} : place;
        f.parameters[param::kGrounded] = toOrigin ? 1.0 : 0.0;
        if (!Commit(f, tr("Placed %1.").arg(QString::fromStdString(component.component->name)))) {
            return false;
        }
        ConnectIMates(session_.ListFeatures().back().outputBodyId);
        return true;
    });
    QStringList versions;
    for (const auto& version : part.configurations) {
        versions << QString::fromStdString(version);
    }
    placeTool_->OfferVersions(versions, QString::fromStdString(part.shownConfiguration), [this, component](const QString& version) {
        FeatureNode f = component;
        f.componentConfiguration = version.toStdString();
        if (const auto other = LoadPart(f.componentFile, f.componentConfiguration)) {
            f.component = other;
            HangOnPointer(f);
        }
    });
}

bool DesktopWorkspace::IsHeld(const std::string& bodyId) const {
    const auto features = session_.ListFeatures();
    return std::any_of(features.begin(), features.end(), [&](const FeatureNode& f) {
        if (f.type != FeatureType::Constraint || !document::IsActive(f) || !f.error.empty() ||
            ValueOf(f, param::kKind) == static_cast<double>(document::ConstraintKind::ContactSet)) {
            return false;
        }
        return f.targetBodyId == bodyId || f.toolBodyId == bodyId ||
               std::find(f.toolBodyIds.begin(), f.toolBodyIds.end(), bodyId) != f.toolBodyIds.end();
    });
}

void DesktopWorkspace::OnFreeMove() {
    if (!HasComponents() || !viewport_) {
        Refuse(tr("Place a part first."));
        return;
    }
    LeaveExplodedView();
    moveTool_->Start(MoveTool::Mode::Move, SelectedBodies());
    UpdateBodyDrags();
}

void DesktopWorkspace::OnFreeRotate() {
    if (!HasComponents() || !viewport_) {
        Refuse(tr("Place a part first."));
        return;
    }
    LeaveExplodedView();
    moveTool_->Start(MoveTool::Mode::Rotate, SelectedBodies());
    UpdateBodyDrags();
}

void DesktopWorkspace::OnGridSnap() {
    const auto selected = SelectedComponent();
    if (!selected) {
        Refuse(tr("Select a placed part first."));
        return;
    }
    EditFeature(QString::fromStdString(selected->id), true);
}

void DesktopWorkspace::ShowLoose(const std::map<std::string, kernel::Plane3>& motions, bool done) {
    loose_ = motions;
    if (!done) {
        ShowExploded();
        return;
    }
    // A part that nothing holds has simply moved. A grounded one takes those that hang on it along.
    std::vector<document::ComponentPlace> places;
    auto left = motions;
    for (const auto& f : session_.ListFeatures()) {
        const auto motion = f.type == FeatureType::Component ? motions.find(f.outputBodyId) : motions.end();
        if (motion == motions.end() || (IsHeld(f.outputBodyId) && ValueOf(f, param::kGrounded) == 0.0)) {
            continue;
        }
        const auto turned = [&](const kernel::Vec3& v) {
            const auto& o = motion->second.origin;
            const auto at = document::PointIn(motion->second, v);
            return kernel::Vec3{at.x - o.x, at.y - o.y, at.z - o.z};
        };
        places.push_back({f.id, f.outputBodyId, {document::PointIn(motion->second, f.plane.origin), turned(f.plane.normal), turned(f.plane.xDir)}});
        left.erase(f.outputBodyId);
    }
    if (!places.empty()) {
        Report(session_.SetComponentPlaces(places), tr("Moved the part."));
    } else if (!left.empty()) {
        emit StatusMessage(tr("The part goes back with the next change, or with Update Parts."));
    }
    loose_ = std::move(left);
    ShowExploded();
}

} // namespace spark3d::ui::desktop
