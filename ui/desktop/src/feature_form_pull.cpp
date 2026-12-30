// Press Pull: a face is pulled, and the size that it comes from changes. See press_pull.hpp.
#include "feature_form.hpp"
#include "spark3d/document/face_edits.hpp"
#include "spark3d/document/press_pull.hpp"
#include "spark3d/document/sketch_sizes.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <QComboBox>
#include <QGuiApplication>
#include <QLabel>
#include <QTimer>
#include <QToolButton>

#include <algorithm>
#include <cmath>

namespace spark3d::ui::desktop {

using document::FeatureNode;
using document::FeatureType;
namespace param = document::param;

/// What Press Pull knows about the face in its panel.
struct FeatureForm::Pull {
    std::string key; // The faces that `target` was looked up for
    std::optional<document::PullTarget> target;
    std::optional<kernel::SurfacePlace> place; // Where the arrow starts
    bool changesTarget = false;                // Otherwise a new step moves the faces
    double distance = 0.0;                     // Exact, also when the field rounds it
    double shownDistance = 0.0;
    double shownValue = 0.0;
};

namespace {

/// The middle of a face, or some other place on it when it has a hole there.
std::optional<kernel::SurfacePlace> MiddleOfFace(const document::ICommandSession& session, const std::string& body, const std::string& face) {
    const auto shape = session.GetBodyShape(body);
    const auto index = session.ResolveFaceIndex(body, face);
    for (const int rows : {1, 3, 9}) {
        if (const auto places = shape && index ? kernel::KernelAdapter::SampleFace(shape.value, *index, rows) : std::vector<kernel::SurfacePlace>{};
            !places.empty()) {
            return places.front();
        }
    }
    return std::nullopt;
}

/// The value that a pull changes, for a sentence.
QString NameOfValue(const document::ICommandSession& session, const document::PullTarget& target) {
    const auto tr = [](const char* text) { return DesktopWorkspace::tr(text); };
    const auto feature = session.GetFeature(target.featureId);
    const std::string& p = target.parameter;
    if (p.starts_with(document::kDimensionPrefix) && feature && feature->sketch) {
        const auto id = p.substr(std::string_view(document::kDimensionPrefix).size());
        for (const auto& c : feature->sketch->constraints) {
            if (std::to_string(c.id) == id) {
                return tr("dimension %1").arg(QString::fromStdString(document::SizeName(c)));
            }
        }
    }
    const std::pair<const char*, QString> names[] = {
        {param::kRadius, tr("radius")},          {param::kDiameter, tr("diameter")},
        {param::kDepth, tr("depth")},            {param::kHeadDiameter, tr("diameter for the head")},
        {param::kHeadDepth, tr("depth for the head")}, {param::kHeight, tr("height")},
        {param::kWidth, tr("width")},            {param::kDx, tr("size along X")},
        {param::kDy, tr("size along Y")},        {param::kDz, tr("size along Z")},
        {param::kDistance2, tr("second distance")}};
    const auto found = std::ranges::find_if(names, [&](const auto& name) { return p == name.first; });
    return found == std::end(names) ? tr("distance") : found->second;
}

} // namespace

void FeatureForm::PressPullInputs() {
    auto* faces = TargetFaces(Tr("Faces:"), Tr("Select a face to pull, or an edge to round"));
    faces->kinds.push_back(Kind::Edge);
    if (panel_.ActiveField() == faces) {
        panel_.Activate(faces); // It takes edges now.
    }
    auto* distance = Length(param::kOffset, "offset", Tr("Distance (negative goes in):"), 0.0);
    auto* value = panel_.AddLength(QStringLiteral("newValue"), Tr("New value:"), 0.0, -kReach, kReach);
    auto* way = panel_.AddChoice(QStringLiteral("pullWay"), Tr("Change:"), {Tr("Size it comes from"), Tr("Only the face")});
    auto* note = panel_.AddNote(QStringLiteral("facts"));
    OnRead([](FeatureNode& f) { f.parameters[param::kKind] = static_cast<double>(document::FaceEdit::Offset); });

    const auto lookUp = [=, this]() {
        const auto ids = faces->Ids(Kind::Face);
        std::string key = faces->BodyId();
        for (const auto& id : ids) {
            key += "|" + id;
        }
        if (key == pull_->key) {
            return;
        }
        *pull_ = {};
        pull_->key = std::move(key);
        if (!ids.empty()) {
            QGuiApplication::setOverrideCursor(Qt::WaitCursor);
            pull_->place = MiddleOfFace(workspace_.session_, faces->BodyId(), faces->FirstId());
            if (ids.size() == 1) {
                pull_->target = document::FindPullTarget(workspace_.session_, faces->BodyId(), ids.front());
            }
            QGuiApplication::restoreOverrideCursor();
        }
        distance->setValue(0.0);
        value->setValue(pull_->target ? pull_->target->value : 0.0);
        pull_->shownDistance = distance->value();
        pull_->shownValue = value->value();
    };
    OnChange([=, this]() {
        if (!faces->items.empty() && faces->items.back().kind == Kind::Edge) {
            before_.items = {faces->items.back()}; // Fillet starts with this edge.
            auto* workspace = &workspace_;
            QTimer::singleShot(0, workspace, [workspace]() { workspace->ExecuteRegistryCommand(QStringLiteral("model.fillet")); });
            return;
        }
        lookUp();
        auto& pull = *pull_;
        pull.changesTarget = pull.target && way->currentIndex() == 0;
        if (distance->value() != pull.shownDistance) {
            pull.distance = distance->value();
            value->setValue(pull.target ? pull.target->ValueAfter(pull.distance) : 0.0);
        } else if (value->value() != pull.shownValue && pull.target) {
            pull.distance = pull.target->PullTo(value->value());
            distance->setValue(pull.distance);
        }
        pull.shownDistance = distance->value();
        pull.shownValue = value->value();
        panel_.SetShown(value, pull.changesTarget);
        panel_.SetShown(way, pull.target.has_value());
        note->clear();
        if (pull.changesTarget) {
            const auto feature = workspace_.session_.GetFeature(pull.target->featureId);
            const auto text = [value](double mm) { return value->textFromValue(mm) + value->suffix(); };
            note->setText(Tr("Changes the %1 of %2 from %3 to %4.")
                              .arg(NameOfValue(workspace_.session_, *pull.target), QString::fromStdString(feature ? feature->name : std::string()),
                                   text(pull.target->value), text(pull.target->ValueAfter(pull.distance))));
        } else if (!faces->items.empty()) {
            note->setText(Tr("Moves the face in a new step."));
        }
    });
    problemOfInputs_ = [this]() { return std::abs(pull_->distance) < 1.0e-6 ? Tr("Pull the arrow, or type a distance.") : QString(); };
    previewWith_ = [this](const FeatureNode& f) {
        return pull_->changesTarget ? document::PreviewPull(workspace_.session_, *pull_->target, pull_->distance)
                                    : workspace_.session_.PreviewFeature(f);
    };
    AddArrow("offset", distance, [this, distance]() -> std::optional<viewport::Handle> {
        if (!pull_->place) {
            return std::nullopt;
        }
        viewport::Handle arrow;
        arrow.origin = pull_->place->at;
        arrow.direction = pull_->place->normal;
        arrow.value = distance->value();
        return arrow;
    });
}

void FeatureForm::RunPressPull(DesktopWorkspace& workspace) {
    if (!workspace.RequireBodies()) {
        return;
    }
    if (workspace.selection_.kind == Kind::Edge) {
        workspace.CreateFeature(FeatureType::Fillet, "Fillet");
        return;
    }
    FeatureNode made;
    Pull pulled;
    {
        ParameterDialog panel(DesktopWorkspace::tr("Press Pull"), &workspace);
        FeatureForm form(workspace, panel, workspace.NewFeature(FeatureType::EditFaces, "Direct"));
        form.pull_ = std::make_shared<Pull>();
        if (!form.Build() || !form.Run()) {
            emit workspace.StatusMessage(DesktopWorkspace::tr("Ready"));
            return;
        }
        made = form.Read();
        pulled = *form.pull_;
    }
    if (!pulled.changesTarget) {
        workspace.Commit(made, DesktopWorkspace::tr("Moved the face."));
        return;
    }
    const auto feature = workspace.session_.GetFeature(pulled.target->featureId);
    const QString done = DesktopWorkspace::tr("Changed the %1 of %2.")
                             .arg(NameOfValue(workspace.session_, *pulled.target), QString::fromStdString(feature ? feature->name : std::string()));
    workspace.Report(document::PullFace(workspace.session_, *pulled.target, pulled.distance), done);
}

} // namespace spark3d::ui::desktop
