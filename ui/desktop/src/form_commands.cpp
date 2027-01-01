// Freeform bodies: the panel that makes one, and the panel that pulls it into shape.
#include "feature_form.hpp"

#include "spark3d/document/form_from_mesh.hpp"
#include "spark3d/document/space_sketch.hpp"
#include "spark3d/freeform/cage_edit.hpp"
#include "spark3d/freeform/cage_sections.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QListWidget>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <utility>

namespace spark3d::ui::desktop {

using document::FeatureNode;
using document::FeatureType;
using freeform::CageAction;

namespace {

enum class StartForm { Box, Cylinder, Sphere, Ring, Sheet, Extrusion, Revolution, Sweep, Loft, Mesh };

/// The plane through the middle of a form that lies across an axis: 0 for X, 1 for Y, 2 for Z.
kernel::Plane3 MiddlePlane(const freeform::Cage& cage, int axis) {
    kernel::Vec3 low = cage.points.front();
    kernel::Vec3 high = low;
    for (const auto& p : cage.points) {
        low = {std::min(low.x, p.x), std::min(low.y, p.y), std::min(low.z, p.z)};
        high = {std::max(high.x, p.x), std::max(high.y, p.y), std::max(high.z, p.z)};
    }
    const kernel::Vec3 middle{(low.x + high.x) / 2.0, (low.y + high.y) / 2.0, (low.z + high.z) / 2.0};
    switch (axis) {
    case 0: return {middle, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}};
    case 1: return {middle, {0.0, 1.0, 0.0}, {0.0, 0.0, 1.0}};
    default: return {middle, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    }
}

} // namespace

void DesktopWorkspace::OnEditForm() {
    const QString selected = FeatureOfSelection();
    std::vector<std::string> forms;
    for (const auto& f : session_.ListFeatures()) {
        if (f.type == FeatureType::Freeform && document::IsActive(f)) {
            forms.push_back(f.id);
        }
    }
    if (forms.empty()) {
        Refuse(tr("Add a form first."));
        return;
    }
    // The form of the selected face, or of the feature that is marked in the browser, or the newest one.
    std::string form = forms.back();
    for (const auto& id : forms) {
        const auto f = session_.GetFeature(id);
        if (id == selected.toStdString() || id == FocusedFeature().toStdString() ||
            (selection_.kind != viewport::SelectionKind::None && f->outputBodyId == selection_.bodyId)) {
            form = id;
            break;
        }
    }
    EditFeature(QString::fromStdString(form));
}

/// The questions of a new freeform body
class FormStarting final : public QObject {
public:
    explicit FormStarting(FeatureForm& form) : QObject(&form.panel_), form_(form) {}

    void Run();

private:
    // Following a mesh takes a while, so the last result is kept.
    struct Followed {
        std::tuple<std::string, int, bool> from;
        kernel::Result<document::FormOfMesh> made;
    };

    void AskShape();
    void AskMesh();
    static int Whole(const ValueBox* box);
    std::tuple<std::string, int, bool> MeshInputs();
    StartForm Form();
    void OnInput();
    /// The form of the sketches, where they lie.
    kernel::Result<freeform::Cage> FromSketch(const FeatureNode& f, StartForm k);
    kernel::Result<freeform::Cage> FromMesh();
    void ReadForm(FeatureNode& f);

    FeatureForm& form_;
    QComboBox* type_ = nullptr;
    QComboBox* sketch_ = nullptr;
    QComboBox* axis_ = nullptr;
    QComboBox* path_ = nullptr;
    PickField* mesh_ = nullptr;
    QListWidget* sections_ = nullptr;
    ValueBox* width_ = nullptr;
    ValueBox* depth_ = nullptr;
    ValueBox* radius_ = nullptr;
    ValueBox* tube_ = nullptr;
    ValueBox* height_ = nullptr;
    ValueBox* length_ = nullptr;
    ValueBox* angle_ = nullptr;
    QCheckBox* sharp_ = nullptr;
    ValueBox* across_ = nullptr;
    ValueBox* along_ = nullptr;
    ValueBox* around_ = nullptr;
    ValueBox* aroundTube_ = nullptr;
    ValueBox* up_ = nullptr;
    ValueBox* outline_ = nullptr;
    ValueBox* rows_ = nullptr;
    QCheckBox* closeEnds_ = nullptr;
    ValueBox* faces_ = nullptr;
    QCheckBox* keepEdges_ = nullptr;
    QCheckBox* hideMesh_ = nullptr;
    QLabel* apart_ = nullptr;
    std::shared_ptr<Followed> followed_;
    std::shared_ptr<QString> problem_;
};

void FormStarting::Run() {
    AskShape();

    AskMesh();

    followed_ = std::make_shared<Followed>();
    form_.OnChange([this] { OnInput(); });

    problem_ = std::make_shared<QString>();
    form_.problemOfInputs_ = [this, problem = problem_]() { return *problem; };
    form_.OnRead([this](FeatureNode& f) { ReadForm(f); });
}

void FormStarting::AskShape() {
    type_ = form_.panel_.AddChoice(
        QStringLiteral("type"), form_.Tr("Start with:"),
        {form_.Tr("Box"), form_.Tr("Cylinder"), form_.Tr("Sphere"), form_.Tr("Ring"), form_.Tr("Flat sheet"),
         form_.Tr("Extrusion"), form_.Tr("Revolution"), form_.Tr("Sweep"), form_.Tr("Loft"), form_.Tr("Mesh")});
    const auto isSketch = [](const std::optional<FeatureNode>& f) {
        return f && (f->type == FeatureForm::FeatureType::Sketch || f->type == FeatureForm::FeatureType::Sketch3D);
    };
    const bool sketchFirst = isSketch(form_.workspace_.session_.GetFeature(form_.workspace_.FocusedFeature().toStdString()));
    sketch_ = form_.SketchChoice("sketch", form_.Tr("Sketch:"), FeatureForm::Shape::Lines, form_.start_.referenceFeatureId, true);
    axis_ = form_.AxisLine(sketch_);
    path_ = form_.SketchChoice("path", form_.Tr("Path:"), FeatureForm::Shape::Open, {}, true);
    mesh_ = form_.Pick("mesh", form_.Tr("Mesh:"), form_.Tr("Select the mesh to follow"), {FeatureForm::Kind::Body});
    const auto isMesh = [this](const std::string& body) {
        const auto shape = form_.workspace_.session_.GetBodyShape(body);
        return shape && kernel::IsMesh(shape.value);
    };
    if (mesh_->items.empty()) {
        const auto bodies = form_.workspace_.session_.ListBodies();
        const auto first = std::find_if(bodies.begin(), bodies.end(), [&](const auto& body) { return isMesh(body.id); });
        if (first != bodies.end()) {
            form_.Fill(mesh_, FeatureForm::Kind::Body, {}, {first->id});
        }
    } else if (isMesh(mesh_->BodyId())) {
        type_->setCurrentIndex(static_cast<int>(StartForm::Mesh));
    }
    form_.panel_.SetSection(ParameterDialog::Section::Input);
    sections_ = form_.panel_.AddList(QStringLiteral("sections"), form_.Tr("Outlines, in order:"), true);
    form_.panel_.SetSection(ParameterDialog::Section::Behavior);
    for (const auto& f : form_.workspace_.session_.ListFeatures()) {
        if (!isSketch(f) || !document::IsActive(f) || (f.sketch && document::ProfileOf(*f.sketch).empty())) {
            continue;
        }
        auto* item = new QListWidgetItem(QString::fromStdString(f.name.empty() ? f.id : f.name));
        item->setData(Qt::UserRole, QString::fromStdString(f.id));
        item->setFlags((item->flags() | Qt::ItemIsUserCheckable) & ~Qt::ItemIsDropEnabled);
        item->setCheckState(f.sketch && document::IsClosedProfile(*f.sketch) && !form_.workspace_.IsSketchUsed(f.id) ? Qt::Checked : Qt::Unchecked);
        sections_->addItem(item);
    }
    if (sketchFirst) {
        type_->setCurrentIndex(static_cast<int>(StartForm::Extrusion));
    }
    const auto size = [this](const char* name, const QString& label, double value) {
        return form_.panel_.AddLength(QString::fromLatin1(name), label, value, 0.01, FeatureForm::kReach);
    };
    width_ = size("width", form_.Tr("Width (X):"), 60.0);
    depth_ = size("depth", form_.Tr("Depth (Y):"), 40.0);
    radius_ = size("radius", form_.Tr("Radius:"), 25.0);
    tube_ = size("tube", form_.Tr("Radius of the tube:"), 8.0);
    height_ = size("height", form_.Tr("Height (Z):"), 30.0);
    length_ = form_.panel_.AddLength(QStringLiteral("length"), form_.Tr("Length:"), 30.0, -FeatureForm::kReach, FeatureForm::kReach);
    angle_ = form_.panel_.AddAngle(QStringLiteral("angle"), form_.Tr("Angle:"), 360.0, 0.1, 360.0);
    sharp_ = form_.panel_.AddCheck(QStringLiteral("sharp"), form_.Tr("Sharp edges at the ends"), true);
    const auto count = [this](const char* name, const QString& label, int value, int least) {
        auto* box = form_.panel_.AddWholeNumber(QString::fromLatin1(name), label, value, least, 24);
        box->setToolTip(form_.Tr("More faces give finer control, fewer keep the surface calm"));
        return box;
    };
    across_ = count("facesX", form_.Tr("Faces along X:"), 3, 1);
    along_ = count("facesY", form_.Tr("Faces along Y:"), 2, 1);
    around_ = count("facesAround", form_.Tr("Faces around:"), 8, 3);
    aroundTube_ = count("facesTube", form_.Tr("Faces around the tube:"), 6, 3);
    up_ = count("facesZ", form_.Tr("Faces along Z:"), 2, 1);
    outline_ = form_.panel_.AddWholeNumber(QStringLiteral("facesOutline"), form_.Tr("Faces along the outline:"), 8, 1, 64);
    outline_->setToolTip(form_.Tr("Every side between two corners gets at least one"));
    rows_ = form_.panel_.AddWholeNumber(QStringLiteral("rows"), form_.Tr("Rows of faces:"), 4, 1, 32);
    rows_->setToolTip(form_.Tr("Along the way of the sketch, or between two outlines of a loft"));
    closeEnds_ = form_.panel_.AddCheck(QStringLiteral("closeEnds"), form_.Tr("Close the ends"), true);
}

void FormStarting::AskMesh() {
    faces_ = form_.panel_.AddWholeNumber(QStringLiteral("facesOfMesh"), form_.Tr("Faces, about:"), 200, 6, 2000);
    faces_->setToolTip(form_.Tr("More faces follow the mesh closer, fewer are easier to shape"));
    keepEdges_ = form_.panel_.AddCheck(QStringLiteral("keepEdges"), form_.Tr("Keep sharp edges"), true);
    hideMesh_ = form_.panel_.AddCheck(QStringLiteral("hideMesh"), form_.Tr("Hide the mesh"), true);
    apart_ = form_.panel_.AddNote(QStringLiteral("apart"));
}

int FormStarting::Whole(const ValueBox* box) {
    return static_cast<int>(box->value());
}

std::tuple<std::string, int, bool> FormStarting::MeshInputs() {
    return std::tuple{mesh_->BodyId(), Whole(faces_), keepEdges_->isChecked()};
}

StartForm FormStarting::Form() {
    return static_cast<StartForm>(type_->currentIndex());
}

void FormStarting::OnInput() {
    const auto k = Form();
    const bool flatSides = k == StartForm::Box || k == StartForm::Sheet;
    const bool tall = k == StartForm::Box || k == StartForm::Cylinder;
    form_.panel_.SetShown(width_, flatSides);
    form_.panel_.SetShown(depth_, flatSides);
    form_.panel_.SetShown(radius_, k == StartForm::Cylinder || k == StartForm::Sphere || k == StartForm::Ring);
    form_.panel_.SetShown(tube_, k == StartForm::Ring);
    form_.panel_.SetShown(height_, tall);
    form_.panel_.SetShown(sharp_, k == StartForm::Cylinder);
    form_.panel_.SetShown(across_, flatSides);
    form_.panel_.SetShown(along_, flatSides);
    form_.panel_.SetShown(around_, k == StartForm::Cylinder || k == StartForm::Ring);
    form_.panel_.SetShown(aroundTube_, k == StartForm::Ring);
    form_.panel_.SetShown(up_, tall);
    const bool one = k == StartForm::Extrusion || k == StartForm::Revolution || k == StartForm::Sweep;
    form_.panel_.SetShown(sketch_, one);
    form_.panel_.SetShown(axis_, k == StartForm::Revolution);
    form_.panel_.SetShown(path_, k == StartForm::Sweep);
    form_.panel_.SetShown(sections_, k == StartForm::Loft);
    form_.panel_.SetShown(length_, k == StartForm::Extrusion);
    form_.panel_.SetShown(angle_, k == StartForm::Revolution);
    for (QWidget* input : std::initializer_list<QWidget*>{mesh_->button, faces_, keepEdges_, hideMesh_, apart_}) {
        form_.panel_.SetShown(input, k == StartForm::Mesh);
    }
    if (MeshInputs() != followed_->from) {
        apart_->clear(); // It is about the last result.
    }
    for (QWidget* input : std::initializer_list<QWidget*>{outline_, rows_, closeEnds_}) {
        form_.panel_.SetShown(input, one || k == StartForm::Loft);
    }
}

kernel::Result<freeform::Cage> FormStarting::FromSketch(const FeatureNode& f, StartForm k) {
    using Out = kernel::Result<freeform::Cage>;
    const freeform::SectionOptions options{Whole(outline_), Whole(rows_), closeEnds_->isChecked()};
    const auto sketchOf = [this](const QVariant& id) { return form_.workspace_.session_.GetFeature(id.toString().toStdString()); };
    const auto linesOf = [&](const QVariant& id) {
        const auto drawn = sketchOf(id);
        return drawn && (drawn->sketch || !drawn->curves.IsNull())
                   ? document::PathOf(*drawn)
                   : kernel::Result<kernel::Shape>::Failure("Draw a sketch with the outline first");
    };
    if (k == StartForm::Loft) {
        std::vector<kernel::Shape> outlines;
        for (int i = 0; i < sections_->count(); ++i) {
            if (sections_->item(i)->checkState() == Qt::Checked) {
                const auto lines = linesOf(sections_->item(i)->data(Qt::UserRole));
                if (!lines) {
                    return Out::Failure(lines.error);
                }
                outlines.push_back(lines.value);
            }
        }
        return freeform::FormFromLoft(outlines, options);
    }
    const auto lines = linesOf(sketch_->currentData());
    if (!lines) {
        return Out::Failure(lines.error);
    }
    const auto drawn = sketchOf(sketch_->currentData());
    if (k == StartForm::Sweep) {
        if (path_->currentData() == sketch_->currentData()) {
            return Out::Failure("Select another sketch as the path");
        }
        const auto way = linesOf(path_->currentData());
        return way ? freeform::FormFromSweep(lines.value, way.value, options) : Out::Failure(way.error);
    }
    if (!drawn->sketch) {
        return Out::Failure("This needs a sketch on a plane");
    }
    if (k == StartForm::Revolution) {
        const auto line = document::SketchAxis(f, *drawn);
        return line ? freeform::FormFromRevolution(lines.value, line.value, angle_->value(), options) : Out::Failure(line.error);
    }
    const auto& n = drawn->plane.normal;
    const double unit = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
    const double far = length_->value() / unit;
    return freeform::FormFromExtrusion(lines.value, {far * n.x, far * n.y, far * n.z}, options);
}

kernel::Result<freeform::Cage> FormStarting::FromMesh() {
    using Out = kernel::Result<freeform::Cage>;
    if (mesh_->items.empty()) {
        return Out::Failure("Select the mesh to follow");
    }
    if (const auto from = MeshInputs(); from != followed_->from) {
        const auto shape = form_.workspace_.session_.GetBodyShape(mesh_->BodyId());
        *followed_ = {from, shape ? document::FormFromMesh(shape.value, Whole(faces_), keepEdges_->isChecked())
                                  : kernel::Result<document::FormOfMesh>::Failure(shape.error)};
    }
    const auto& made = followed_->made;
    apart_->setText(made ? form_.Tr("The form has %1 faces and is at most %2 away from the mesh.")
                               .arg(made.value.cage.faces.size())
                               .arg(viewport::LengthText(made.value.farthest, form_.panel_.Unit()))
                         : QString());
    return made ? Out::Success(made.value.cage) : Out::Failure(made.error);
}

void FormStarting::ReadForm(FeatureNode& f) {
    const auto k = Form();
    form_.hideAfter_ = k == StartForm::Mesh && hideMesh_->isChecked() ? mesh_->BodyId() : std::string();
    const bool sketched = k >= StartForm::Extrusion; // Or on a mesh: it is in its place already.
    const auto cage = [&]() {
        if (k == StartForm::Mesh) {
            return FromMesh();
        }
        if (sketched) {
            return FromSketch(f, k);
        }
        switch (k) {
        case StartForm::Box:
            return freeform::MakeBox(width_->value(), depth_->value(), height_->value(), {Whole(across_), Whole(along_), Whole(up_)});
        case StartForm::Cylinder:
            return freeform::MakeCylinder(radius_->value(), height_->value(), sharp_->isChecked(), {Whole(around_), Whole(up_), 1});
        case StartForm::Sphere: return freeform::MakeSphere(radius_->value());
        case StartForm::Ring:
            return freeform::MakeTorus(radius_->value(), tube_->value(), {Whole(around_), Whole(aroundTube_), 1});
        default: break;
        }
        return freeform::MakePlane(width_->value(), depth_->value(), {Whole(across_), Whole(along_), 1});
    }();
    f.parameters.erase(document::param::kAxisLine); // Is used up.
    *problem_ = cage ? QString() : QString::fromStdString(cage.error);
    if (!cage) {
        f.cage.reset();
        return;
    }
    if (sketched) {
        f.cage = std::make_shared<const freeform::Cage>(cage.value);
        return;
    }
    const double reach = k == StartForm::Box || k == StartForm::Sheet ? width_->value() / 2.0
                         : k == StartForm::Ring                       ? radius_->value() + tube_->value()
                                                                      : radius_->value();
    const auto spot = form_.workspace_.FreeSpot(reach);
    auto placed = cage.value;
    for (auto& p : placed.points) {
        p = {p.x + spot.x, p.y + spot.y, p.z + spot.z};
    }
    f.cage = std::make_shared<const freeform::Cage>(std::move(placed));
}

void FeatureForm::NewForm() {
    (new FormStarting(*this))->Run();
}

/// The questions of a change to a freeform body
class FormEditing final : public QObject {
public:
    explicit FormEditing(FeatureForm& form) : QObject(&form.panel_), form_(form) {}

    void Run();

private:
    void AskItems();
    void AskAction();
    freeform::CageAction Chosen();
    void AskSizes();
    void OnInput();
    void FollowDrags();
    void ReadEdit(FeatureNode& f);

    FeatureForm& form_;
    std::shared_ptr<const freeform::Cage> cage_;
    std::shared_ptr<QString> problem_;
    std::shared_ptr<const std::vector<std::array<int, 2>>> edges_;
    std::shared_ptr<const freeform::CageShape> map_;
    std::string bodyId_;
    PickField* parts_ = nullptr;
    QComboBox* action_ = nullptr;
    ValueBox* outward_ = nullptr;
    ValueBox* x_ = nullptr;
    ValueBox* y_ = nullptr;
    ValueBox* z_ = nullptr;
    ValueBox* turnX_ = nullptr;
    ValueBox* turnY_ = nullptr;
    ValueBox* turnZ_ = nullptr;
    ValueBox* scale_ = nullptr;
    ValueBox* position_ = nullptr;
    QCheckBox* wholeRow_ = nullptr;
    ValueBox* slide_ = nullptr;
    PickField* target_ = nullptr;
    QCheckBox* tangent_ = nullptr;
    QCheckBox* otherFace_ = nullptr;
    ValueBox* segments_ = nullptr;
    ValueBox* arch_ = nullptr;
    QCheckBox* whole_ = nullptr;
    QComboBox* mirror_ = nullptr;
    QCheckBox* otherSide_ = nullptr;
    freeform::CageSelection all_;
};

void FormEditing::Run() {
    cage_ = form_.start_.cage;
    const auto shape = freeform::ShapeOf(*cage_);
    problem_ = std::make_shared<QString>();
    form_.problemOfInputs_ = [this, problem = problem_]() { return *problem; };
    if (!shape) {
        *problem_ = QString::fromStdString(shape.error);
        return;
    }
    edges_ = std::make_shared<const std::vector<freeform::CageEdge>>(freeform::EdgesOf(*cage_));
    map_ = std::make_shared<const freeform::CageShape>(shape.value);
    bodyId_ = form_.start_.outputBodyId;

    AskItems();

    AskAction();

    AskSizes();

    form_.OnChange([this] { OnInput(); });

    // Dragging the form in the 3D view moves what is selected.
    FollowDrags();
    form_.OnRead([this](FeatureNode& f) { ReadEdit(f); });
}

void FormEditing::AskItems() {
    parts_ = form_.Pick("parts", form_.Tr("Faces and edges:"), form_.Tr("Select faces or edges of the form"),
                        {FeatureForm::Kind::Face, FeatureForm::Kind::Edge}, true);
    parts_->mixed = true;
    // What was selected when the command started is still there.
    std::vector<viewport::SelectionInfo> kept;
    for (const auto& item : form_.workspace_.keptSelection_) {
        const auto index = item.kind == FeatureForm::Kind::Face   ? form_.workspace_.session_.ResolveFaceIndex(item.bodyId, item.subId)
                           : item.kind == FeatureForm::Kind::Edge ? form_.workspace_.session_.ResolveEdgeIndex(item.bodyId, item.subId)
                                                                  : std::nullopt;
        if (index && item.bodyId == bodyId_) {
            kept.push_back(item);
            kept.back().occtIndex = *index;
        }
    }
    form_.panel_.SetItems(parts_, std::move(kept));
}

void FormEditing::AskAction() {
    action_ = form_.panel_.AddChoice(QStringLiteral("action"), form_.Tr("Do:"), {});
    const auto add = [this, action = action_](const QString& text, CageAction value) { action->addItem(text, static_cast<int>(value)); };
    add(form_.Tr("Move"), CageAction::Move);
    add(form_.Tr("Extrude"), CageAction::Extrude);
    add(form_.Tr("Add edge loop"), CageAction::InsertLoop);
    add(form_.Tr("Sharpen edges"), CageAction::Crease);
    add(form_.Tr("Smooth edges"), CageAction::Smooth);
    add(form_.Tr("Delete faces"), CageAction::Delete);
    add(form_.Tr("Divide faces"), CageAction::Refine);
    add(form_.Tr("Bridge"), CageAction::Bridge);
    add(form_.Tr("Fill hole"), CageAction::Fill);
    add(form_.Tr("Weld edges"), CageAction::Weld);
    add(form_.Tr("Merge to a point"), CageAction::Collapse);
    add(form_.Tr("Slide edges"), CageAction::Slide);
    add(form_.Tr("Flatten"), CageAction::Flatten);
    add(form_.Tr("Straighten edges"), CageAction::Straighten);
    add(form_.Tr("Pull to a face"), CageAction::PullTo);
    add(form_.Tr("Match an edge"), CageAction::Match);
    add(form_.Tr("Freeze"), CageAction::Freeze);
    add(form_.Tr("Unfreeze"), CageAction::Unfreeze);
    add(form_.Tr("Symmetry"), CageAction::Symmetry);
}

freeform::CageAction FormEditing::Chosen() {
    return static_cast<CageAction>(action_->currentData().toInt());
}

void FormEditing::AskSizes() {
    const auto length = [this](const char* name, const QString& label) {
        return form_.panel_.AddLength(QString::fromLatin1(name), label, 0.0, -FeatureForm::kReach, FeatureForm::kReach);
    };
    outward_ = length("outward", form_.Tr("Outward:"));
    x_ = length("x", form_.Tr("Along X:"));
    y_ = length("y", form_.Tr("Along Y:"));
    z_ = length("z", form_.Tr("Along Z:"));
    const auto angle = [this](const char* name, const QString& label) {
        return form_.panel_.AddAngle(QString::fromLatin1(name), label, 0.0, -360.0, 360.0);
    };
    turnX_ = angle("turnX", form_.Tr("Turn around X:"));
    turnY_ = angle("turnY", form_.Tr("Turn around Y:"));
    turnZ_ = angle("turnZ", form_.Tr("Turn around Z:"));
    scale_ = form_.panel_.AddRatio(QStringLiteral("scale"), form_.Tr("Scale:"), 1.0, 0.01, 100.0);
    position_ = form_.panel_.AddRatio(QStringLiteral("position"), form_.Tr("Where, from 0 to 1:"), 0.5, 0.02, 0.98);
    wholeRow_ = form_.panel_.AddCheck(QStringLiteral("wholeRow"), form_.Tr("Through the whole row of faces"), true);
    wholeRow_->setToolTip(form_.Tr("Without it, only the selected edges are joined within their faces"));
    slide_ = form_.panel_.AddRatio(QStringLiteral("slide"), form_.Tr("How far, from -1 to 1:"), 0.5, -0.95, 0.95);
    slide_->setToolTip(form_.Tr("1 is where the next edge on one side lies, and -1 the one on the other side"));
    target_ = form_.Pick("target", form_.Tr("Of another body:"), form_.Tr("Select a face, or an edge to match"),
                         {FeatureForm::Kind::Face, FeatureForm::Kind::Edge});
    target_->button->setToolTip(form_.Tr("The other body has to be above the form in the browser"));
    tangent_ = form_.panel_.AddCheck(QStringLiteral("tangent"), form_.Tr("Run on smoothly"), true);
    otherFace_ = form_.panel_.AddCheck(QStringLiteral("otherFace"), form_.Tr("From the other face at the edge"), false);
    segments_ = form_.panel_.AddWholeNumber(QStringLiteral("segments"), form_.Tr("Rows of faces:"), 3, 1, 20);
    arch_ = form_.panel_.AddRatio(QStringLiteral("arch"), form_.Tr("Arch:"), 1.0, 0.0, 10.0);
    arch_->setToolTip(form_.Tr("How far the bridge goes straight out before it bends over to the other side"));
    whole_ = form_.panel_.AddCheck(QStringLiteral("whole"), form_.Tr("Go all around each opening"), true);
    mirror_ = form_.panel_.AddChoice(QStringLiteral("mirror"), form_.Tr("Same on the other side:"),
                                     {form_.Tr("No"), form_.Tr("Across X"), form_.Tr("Across Y"), form_.Tr("Across Z")});
    mirror_->setToolTip(form_.Tr("Changes the matching parts on the other side of the middle of the form too"));
    otherSide_ = form_.panel_.AddCheck(QStringLiteral("otherSide"), form_.Tr("Keep the other half"), false);
    otherSide_->setToolTip(form_.Tr("Where the halves differ, one of them is replaced by a copy of the other"));
}

void FormEditing::OnInput() {
    const auto a = Chosen();
    const bool moves = a == CageAction::Move || a == CageAction::Extrude;
    for (QWidget* input : std::initializer_list<QWidget*>{outward_, x_, y_, z_, turnX_, turnY_, turnZ_, scale_}) {
        form_.panel_.SetShown(input, moves);
    }
    form_.panel_.SetShown(position_, a == CageAction::InsertLoop);
    form_.panel_.SetShown(wholeRow_, a == CageAction::InsertLoop);
    form_.panel_.SetShown(slide_, a == CageAction::Slide);
    const bool hadTarget = target_->shown;
    form_.panel_.SetShown(target_->button, a == CageAction::PullTo || a == CageAction::Match);
    form_.panel_.SetShown(tangent_, a == CageAction::Match);
    form_.panel_.SetShown(otherFace_, a == CageAction::Match && tangent_->isChecked());
    form_.panel_.SetShown(otherSide_, a == CageAction::Symmetry && mirror_->currentIndex() > 0);
    parts_->optional = a == CageAction::Refine || a == CageAction::Unfreeze;
    form_.panel_.SetShown(segments_, a == CageAction::Bridge);
    form_.panel_.SetShown(arch_, a == CageAction::Bridge);
    form_.panel_.SetShown(whole_, a == CageAction::Bridge || a == CageAction::Weld || a == CageAction::Match);
    whole_->setText(a == CageAction::Match ? form_.Tr("The whole side up to its corners") : form_.Tr("Go all around each opening"));
    form_.panel_.SetShown(mirror_, a == CageAction::Symmetry || !cage_->symmetry);
    form_.panel_.SetShown(parts_->button, a != CageAction::Symmetry);
    if (target_->shown && !hadTarget && parts_->items.empty()) {
        form_.panel_.Activate(parts_); // The form comes first.
    }
    form_.workspace_.ShowPrompt();
}

void FormEditing::FollowDrags() {
    auto from = std::make_shared<std::pair<kernel::Vec3, kernel::Vec3>>(); // The grabbed point, and the offset then
    form_.workspace_.formDrag_ = [=, this](const std::string& body, const kernel::Vec3& point, bool begins) {
        if (body != bodyId_ || parts_->items.empty() || (Chosen() != CageAction::Move && Chosen() != CageAction::Extrude)) {
            return;
        }
        if (begins) {
            *from = {point, {x_->value(), y_->value(), z_->value()}};
            return;
        }
        const auto& [grabbed, before] = *from;
        form_.dragging_ = true;
        x_->setValue(before.x + point.x - grabbed.x);
        y_->setValue(before.y + point.y - grabbed.y);
        z_->setValue(before.z + point.z - grabbed.z);
        form_.dragging_ = false;
    };
    form_.workspace_.UpdateBodyDrags();

    for (std::size_t i = 0; i < cage_->faces.size(); ++i) {
        all_.faces.push_back(static_cast<int>(i));
    }
}

void FormEditing::ReadEdit(FeatureNode& f) {
    freeform::CageEdit edit;
    edit.action = Chosen();
    for (const auto& item : parts_->items) {
        const auto index = static_cast<std::size_t>(std::max(item.occtIndex, 0));
        if (item.bodyId != bodyId_ || item.occtIndex < 0) {
            continue;
        }
        if (item.kind == FeatureForm::Kind::Face && index < map_->faces.size()) {
            edit.selection.faces.push_back(map_->faces[index]);
        } else if (item.kind == FeatureForm::Kind::Edge && index < map_->edges.size()) {
            if (map_->edges[index] >= 0) {
                edit.selection.edges.push_back((*edges_)[static_cast<std::size_t>(map_->edges[index])]);
            } else { // A line inside of a face stands for that face.
                edit.selection.faces.push_back(map_->edgeFaces[index]);
            }
        }
    }
    std::sort(edit.selection.faces.begin(), edit.selection.faces.end());
    edit.selection.faces.erase(std::unique(edit.selection.faces.begin(), edit.selection.faces.end()), edit.selection.faces.end());
    edit.alongNormal = outward_->value();
    edit.offset = {x_->value(), y_->value(), z_->value()};
    edit.turnDegrees = {turnX_->value(), turnY_->value(), turnZ_->value()};
    edit.scale = scale_->value();
    edit.position = edit.action == CageAction::Slide ? slide_->value() : position_->value();
    edit.wholeRow = wholeRow_->isChecked();
    edit.keepOtherSide = otherSide_->isChecked();
    edit.segments = static_cast<int>(segments_->value());
    edit.arch = arch_->value();
    edit.wholeOpenings = whole_->isChecked();
    if (mirror_->currentIndex() > 0) {
        edit.mirror = MiddlePlane(*cage_, mirror_->currentIndex() - 1);
    }
    problem_->clear();
    if (edit.action == CageAction::Symmetry) {
        edit.selection = {};
    }
    if ((edit.action == CageAction::PullTo || edit.action == CageAction::Match) && !target_->items.empty()) {
        const auto& item = target_->items.back();
        const bool wantsEdge = edit.action == CageAction::Match;
        if (item.bodyId == bodyId_ || item.occtIndex < 0 || (item.kind == FeatureForm::Kind::Edge) != wantsEdge) {
            *problem_ = wantsEdge ? DesktopWorkspace::tr("Select an edge of another body to match")
                                  : DesktopWorkspace::tr("Select a face of another body to pull the form to");
            f.cage = cage_;
            return;
        }
        const auto body = form_.workspace_.session_.GetBodyShape(item.bodyId);
        if (body) {
            const auto part = wantsEdge ? kernel::KernelAdapter::GetEdgeSubShape(body.value, item.occtIndex)
                                        : kernel::KernelAdapter::GetFaceSubShape(body.value, item.occtIndex);
            edit.target = part ? part.value : kernel::Shape{};
            if (wantsEdge && tangent_->isChecked()) {
                edit.targetFace = freeform::FaceBeside(body.value, item.occtIndex, FrameOf(*cage_, all_).middle, otherFace_->isChecked());
            }
        }
    }
    if (edit.selection.IsEmpty() && !parts_->optional && edit.action != CageAction::Symmetry) {
        *problem_ = parts_->items.empty() ? QString() : DesktopWorkspace::tr("Select faces of the form, or edges between them");
        f.cage = cage_;
        return;
    }
    auto changed = freeform::Edit(*cage_, edit);
    if (!changed) {
        *problem_ = QString::fromStdString(changed.error);
        return;
    }
    f.cage = std::make_shared<const freeform::Cage>(std::move(changed.value));
}

void FeatureForm::EditForm() {
    (new FormEditing(*this))->Run();
}

} // namespace spark3d::ui::desktop
