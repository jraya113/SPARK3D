// Parts that are made and changed with their assembly around them.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "document_address.hpp"
#include "feature_form.hpp"
#include "file_contents.hpp"
#include "file_path.hpp"
#include "material_catalog.hpp"
#include "parameter_dialog.hpp"
#include "part_files.hpp"
#include "spark3d/document/body_to_part.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/configuration_table.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "typed_text.hpp"

#include <QAction>
#include <QFileInfo>
#include <QLineEdit>
#include <QRegularExpression>
#include <QToolBar>
#include <QToolButton>

#include <algorithm>
#include <memory>
#include <utility>

namespace spark3d::ui::desktop {

using document::FeatureNode;
using document::FeatureType;

namespace {

kernel::Vec3 Turned(const kernel::Plane3& motion, const std::array<double, 3>& v) {
    const auto& x = motion.xDir;
    const auto& z = motion.normal;
    const kernel::Vec3 y{z.y * x.z - z.z * x.y, z.z * x.x - z.x * x.z, z.x * x.y - z.y * x.x};
    return {v[0] * x.x + v[1] * y.x + v[2] * z.x, v[0] * x.y + v[1] * y.y + v[2] * z.y, v[0] * x.z + v[1] * y.z + v[2] * z.z};
}

/// The same view of the model after it moved.
viewport::CameraState Moved(viewport::CameraState camera, const kernel::Plane3& motion) {
    const auto place = [&](std::array<double, 3>& point) {
        const auto at = Turned(motion, point);
        point = {at.x + motion.origin.x, at.y + motion.origin.y, at.z + motion.origin.z};
    };
    place(camera.position);
    place(camera.focalPoint);
    const auto up = Turned(motion, camera.viewUp);
    camera.viewUp = {up.x, up.y, up.z};
    return camera;
}

} // namespace

QString ProblemOfName(const QString& name, const QString& document) {
    static const QRegularExpression kNotInFileNames(QStringLiteral("[<>:\"/\\\\|?*\\x00-\\x1f]"));
    if (name.isEmpty()) {
        return DesktopWorkspace::tr("Type a name for the new part.");
    }
    if (name.contains(kNotInFileNames) || name.endsWith(QLatin1Char('.'))) {
        return DesktopWorkspace::tr("A part cannot be named %1.").arg(name);
    }
    if (QFileInfo(NewPlaceIn(document, package::Kind::Part, name)).completeBaseName() != name) {
        return DesktopWorkspace::tr("%1 already has a part %2.").arg(QFileInfo(CorePath(FileWith(document))).fileName(), name);
    }
    return {};
}

bool DesktopWorkspace::HasPlaceForParts() {
    if (documentPath_.isEmpty()) {
        Refuse(tr("Save the assembly first. Its new parts go into the same file."));
        return false;
    }
    return FileContents(*this).MayChange(documentPath_);
}

double DesktopWorkspace::IsFirstPart() const {
    const auto features = session_.ListFeatures();
    return std::none_of(features.begin(), features.end(), [](const auto& f) { return f.type == FeatureType::Component; }) ? 1.0 : 0.0;
}

void FeatureForm::NewPart() {
    panel_.SetSection(ParameterDialog::Section::Input);
    const QString document = workspace_.documentPath_;
    QString free;
    for (int number = 1; free.isEmpty(); ++number) {
        const QString name = Tr("Part%1").arg(number);
        if (ProblemOfName(name, document).isEmpty()) {
            free = name;
        }
    }
    auto* name = panel_.AddText(QStringLiteral("partName"), Tr("Name:"), free);
    name->setToolTip(Tr("The part is saved with this name in the file of the assembly"));
    const auto* typed = new TypedText(*name); // The input owns it.
    QObject::connect(typed, &TypedText::Changed, &panel_, &ParameterDialog::ValueChanged);
    PlaneInputs(Tr("XY plane of the part on:"), 2);
    auto problem = std::make_shared<QString>();
    OnRead([this, typed, problem](FeatureNode& f) {
        f.name = typed->Text().trimmed().toStdString();
        auto sketch = f; // It finds its plane as a sketch does, which names the face as its target.
        sketch.targetBodyId = f.toolBodyId;
        sketch.targetFaceId = f.toolFaceId;
        const auto plane = workspace_.session_.PlaneForSketch(sketch);
        *problem = plane ? QString() : QString::fromStdString(plane.error);
        if (plane) {
            f.plane = plane.value;
        }
        // A placed part does not stay on the face or the plane that it started on.
        f.parameters.erase(document::param::kPlane);
        f.referenceFeatureId.clear();
        f.toolBodyId.clear();
        f.toolFaceId.clear();
    });
    problemOfInputs_ = [typed, document, problem]() { return problem->isEmpty() ? ProblemOfName(typed->Text().trimmed(), document) : *problem; };
}

void DesktopWorkspace::OnCreateComponent() {
    if (!HasPlaceForParts()) {
        return;
    }
    auto empty = std::make_shared<document::ComponentPart>();
    empty->isEmpty = true;
    auto f = NewFeature(FeatureType::Component, "");
    f.component = empty;
    f.parameters[document::param::kGrounded] = IsFirstPart();
    {
        ParameterDialog panel(tr("Create Part in Place"), this);
        FeatureForm form(*this, panel, f);
        if (!form.Build() || !form.Run()) {
            return;
        }
        f = form.Read();
    }
    const QString file = NewPlaceIn(documentPath_, package::Kind::Part, QString::fromStdString(f.name));
    document::DocumentState state;
    document::SetUnit(state, Unit());
    if (const auto saved = WritePickedFile(file, [&](const auto& path) { return document::SaveDocument(state, path); }); !saved) {
        Refuse(QString::fromStdString(saved.error));
        return;
    }
    f.componentFile = document::ComponentFileName(ToPath(file));
    f.component = components_.Load(f);
    f.name += ":";
    if (!Commit(f, {})) {
        static_cast<void>(FileContents(*this).Remove(file)); // Nothing else has seen it yet.
        return;
    }
    EditInPlace(session_.ListFeatures().back());
}

void DesktopWorkspace::OnEditInPlace() {
    const auto selected = SelectedComponent();
    if (!selected) {
        Refuse(tr("Select a placed part first."));
        return;
    }
    EditInPlace(*selected);
}

void DesktopWorkspace::EditInPlace(const FeatureNode& component) {
    if (generators::IsLibraryKey(component.componentFile)) {
        Refuse(tr("A standard part has no file to open. Double-click it in the browser to change its size."));
        return;
    }
    if (documentPath_.isEmpty()) {
        Refuse(tr("Save the assembly first, so that you can return to it."));
        return;
    }
    const auto motion = document::MotionBetween(component.plane, kernel::Plane3{});
    auto around = std::make_shared<Surroundings>();
    around->assembly = documentName_;
    const auto add = [&](const kernel::Shape& shape) {
        if (const auto moved = kernel::PlaceOnFrame(shape, motion)) {
            around->shapes.push_back(moved.value);
        }
    };
    for (const auto& body : session_.ListBodies()) {
        if (body.id == component.outputBodyId || hiddenBodies_.contains(body.id)) {
            continue;
        }
        if (const auto shape = session_.GetBodyShape(body.id)) {
            add(shape.value);
        }
    }
    if (surroundings_) { // This assembly is a part of another one.
        std::for_each(surroundings_->shapes.begin(), surroundings_->shapes.end(), add);
    }
    const auto camera = viewport_ ? std::optional(Moved(viewport_->CaptureCameraState(), motion)) : std::nullopt;
    const QStringList back = returnTo_ + QStringList{documentPath_};
    const QString file = QString::fromStdString(component.componentFile);
    around->opened = !DocumentAt(file);
    if (!OpenInTab(file)) {
        return;
    }
    returnTo_ = back;
    if (const auto now = session_.Configurations().active; !component.componentConfiguration.empty() && now != component.componentConfiguration) {
        if (session_.ActivateConfiguration(component.componentConfiguration).ok) {
            around->version = component.componentConfiguration;
            around->versionBefore = now;
        }
    }
    surroundings_ = around;
    emit DocumentMutated();
    if (viewport_ && camera) {
        viewport_->RestoreCameraState(*camera);
    }
    emit StatusMessage(tr("Editing %1 in %2. Choose Return when you are done. It saves the part.").arg(documentName_, around->assembly));
}

bool DesktopWorkspace::FinishInPlace() {
    if (!surroundings_) {
        return true;
    }
    if (!OnFinishSketch()) {
        return false;
    }
    const auto& versions = *surroundings_;
    if (!versions.version.empty() && session_.Configurations().active == versions.version) {
        // The file shows the version again that it showed before.
        static_cast<void>(session_.ActivateConfiguration(versions.versionBefore));
        FollowConfiguration();
    }
    if (IsModified() && !OnSave()) {
        return false;
    }
    const bool closes = surroundings_->opened && documents_.size() > 1;
    surroundings_.reset();
    if (closes) {
        OnCloseDocument();
    }
    return true;
}

void DesktopWorkspace::ShowSurroundings() {
    const auto wanted = hidesSurroundings_ ? nullptr : surroundings_;
    if (viewport_ && wanted != shownSurroundings_) {
        viewport_->SetSurroundings(wanted ? wanted->shapes : std::vector<kernel::Shape>());
        shownSurroundings_ = wanted;
    }
    returnButton_->setText(surroundings_ ? tr("Return to %1").arg(surroundings_->assembly) : QString());
    returnAction_->setVisible(surroundings_ != nullptr);
}

void DesktopWorkspace::BuildReturnButton() {
    returnButton_ = new QToolButton(documentTabs_);
    returnButton_->setObjectName(QStringLiteral("returnToButton"));
    returnButton_->setFocusPolicy(Qt::NoFocus);
    returnButton_->setToolTip(tr("Saves the part and goes back to the assembly"));
    returnAction_ = documentTabs_->addWidget(returnButton_);
    returnAction_->setVisible(false);
    // The click is not over yet, and going back can remove tabs.
    connect(returnButton_, &QToolButton::clicked, this,
            [this]() { ExecuteRegistryCommand(QStringLiteral("asm.return")); }, Qt::QueuedConnection);
}

void DesktopWorkspace::OnToggleSurroundings() {
    if (!surroundings_) {
        Refuse(tr("This works while you edit a part in its assembly. Select a part there and choose Edit in Place."));
        return;
    }
    hidesSurroundings_ = !hidesSurroundings_;
    ShowSurroundings();
    emit StatusMessage(hidesSurroundings_ ? tr("Only the part is shown.") : tr("The assembly is shown around the part."));
}

void DesktopWorkspace::OnMakePart() {
    const auto bodies = SelectedBodies();
    if (bodies.size() != 1) {
        Refuse(tr("Select the body that becomes a part."));
        return;
    }
    if (!HasPlaceForParts()) {
        return;
    }
    const std::string body = bodies.front();
    auto made = document::PartFromBody(session_, body);
    if (!made) {
        Refuse(QString::fromStdString(made.error));
        return;
    }
    const auto summaries = session_.ListBodies();
    const auto summary = std::find_if(summaries.begin(), summaries.end(), [&](const auto& b) { return b.id == body; });
    const QString suggestion = QString::fromStdString(package::FitName(summary->name.empty() ? body : summary->name));
    QString file;
    {
        ParameterDialog panel(tr("Make Part"), this);
        auto* name = panel.AddText(QStringLiteral("partName"), tr("Name:"),
                                   QFileInfo(NewPlaceIn(documentPath_, package::Kind::Part, suggestion)).completeBaseName());
        name->setToolTip(tr("The part is saved with this name in the file of the assembly"));
        panel.SetCheck([&]() { return ProblemOfName(name->text().trimmed(), documentPath_); });
        if (!panel.Run()) {
            return;
        }
        file = NewPlaceIn(documentPath_, package::Kind::Part, name->text().trimmed());
    }
    const auto material = MaterialOfBody(body);
    auto& properties = made.value.part.properties;
    properties[kMaterialKey] = material.name;
    properties[kMaterialDataKey] = materials::WriteCsv(std::vector<materials::Material>{material});
    if (material.name == activeMaterial_.name) {
        properties[document::kAppearanceColumn] = activeAppearanceId_.toStdString();
    }
    if (const auto saved = WritePickedFile(file, [&](const auto& path) { return document::SaveDocument(made.value.part, path); }); !saved) {
        Refuse(QString::fromStdString(saved.error));
        return;
    }
    auto f = NewFeature(FeatureType::Component, "");
    f.componentFile = document::ComponentFileName(ToPath(file));
    f.component = components_.Load(f);
    f.name = f.component->name + ":1";
    f.parameters[document::param::kGrounded] = IsFirstPart();
    const bool moved = !made.value.movedFeatureIds.empty();
    const QString done = moved ? tr("Made %1 from the body, with its features.").arg(QString::fromStdString(f.component->name))
                               : tr("Made %1 from the body. Other features need its steps, so they stay here, and the part has a finished solid.")
                                     .arg(QString::fromStdString(f.component->name));
    Select({});
    if (!Report(session_.PutComponentForBody(body, made.value.movedFeatureIds, f), done)) {
        static_cast<void>(FileContents(*this).Remove(file));
    }
}

} // namespace spark3d::ui::desktop
