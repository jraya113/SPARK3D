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

void FeatureForm::NewForm() {
    auto* type = panel_.AddChoice(QStringLiteral("type"), Tr("Start with:"),
                                  {Tr("Box"), Tr("Cylinder"), Tr("Sphere"), Tr("Ring"), Tr("Flat sheet"), Tr("Extrusion"), Tr("Revolution"), Tr("Sweep"),
                                   Tr("Loft"), Tr("Mesh")});
    const auto isSketch = [](const std::optional<FeatureNode>& f) {
        return f && (f->type == FeatureType::Sketch || f->type == FeatureType::Sketch3D);
    };
    const bool sketchFirst = isSketch(workspace_.session_.GetFeature(workspace_.FocusedFeature().toStdString()));
    auto* sketch = SketchChoice("sketch", Tr("Sketch:"), Shape::Lines, start_.referenceFeatureId, true);
    auto* axis = AxisLine(sketch);
    auto* path = SketchChoice("path", Tr("Path:"), Shape::Open, {}, true);
    auto* mesh = Pick("mesh", Tr("Mesh:"), Tr("Select the mesh to follow"), {Kind::Body});
    const auto isMesh = [this](const std::string& body) {
        const auto shape = workspace_.session_.GetBodyShape(body);
        return shape && kernel::IsMesh(shape.value);
    };
    if (mesh->items.empty()) {
        const auto bodies = workspace_.session_.ListBodies();
        const auto first = std::find_if(bodies.begin(), bodies.end(), [&](const auto& body) { return isMesh(body.id); });
        if (first != bodies.end()) {
            Fill(mesh, Kind::Body, {}, {first->id});
        }
    } else if (isMesh(mesh->BodyId())) {
        type->setCurrentIndex(static_cast<int>(StartForm::Mesh));
    }
    panel_.SetSection(ParameterDialog::Section::Input);
    auto* sections = panel_.AddList(QStringLiteral("sections"), Tr("Outlines, in order:"), true);
    panel_.SetSection(ParameterDialog::Section::Behavior);
    for (const auto& f : workspace_.session_.ListFeatures()) {
        if (!isSketch(f) || !document::IsActive(f) || (f.sketch && document::ProfileOf(*f.sketch).empty())) {
            continue;
        }
        auto* item = new QListWidgetItem(QString::fromStdString(f.name.empty() ? f.id : f.name));
        item->setData(Qt::UserRole, QString::fromStdString(f.id));
        item->setFlags((item->flags() | Qt::ItemIsUserCheckable) & ~Qt::ItemIsDropEnabled);
        item->setCheckState(f.sketch && document::IsClosedProfile(*f.sketch) && !workspace_.IsSketchUsed(f.id) ? Qt::Checked : Qt::Unchecked);
        sections->addItem(item);
    }
    if (sketchFirst) {
        type->setCurrentIndex(static_cast<int>(StartForm::Extrusion));
    }
    const auto size = [this](const char* name, const QString& label, double value) {
        return panel_.AddLength(QString::fromLatin1(name), label, value, 0.01, kReach);
    };
    auto* width = size("width", Tr("Width (X):"), 60.0);
    auto* depth = size("depth", Tr("Depth (Y):"), 40.0);
    auto* radius = size("radius", Tr("Radius:"), 25.0);
    auto* tube = size("tube", Tr("Radius of the tube:"), 8.0);
    auto* height = size("height", Tr("Height (Z):"), 30.0);
    auto* length = panel_.AddLength(QStringLiteral("length"), Tr("Length:"), 30.0, -kReach, kReach);
    auto* angle = panel_.AddAngle(QStringLiteral("angle"), Tr("Angle:"), 360.0, 0.1, 360.0);
    auto* sharp = panel_.AddCheck(QStringLiteral("sharp"), Tr("Sharp edges at the ends"), true);
    const auto count = [this](const char* name, const QString& label, int value, int least) {
        auto* box = panel_.AddWholeNumber(QString::fromLatin1(name), label, value, least, 24);
        box->setToolTip(Tr("More faces give finer control, fewer keep the surface calm"));
        return box;
    };
    auto* across = count("facesX", Tr("Faces along X:"), 3, 1);
    auto* along = count("facesY", Tr("Faces along Y:"), 2, 1);
    auto* around = count("facesAround", Tr("Faces around:"), 8, 3);
    auto* aroundTube = count("facesTube", Tr("Faces around the tube:"), 6, 3);
    auto* up = count("facesZ", Tr("Faces along Z:"), 2, 1);
    auto* outline = panel_.AddWholeNumber(QStringLiteral("facesOutline"), Tr("Faces along the outline:"), 8, 1, 64);
    outline->setToolTip(Tr("Every side between two corners gets at least one"));
    auto* rows = panel_.AddWholeNumber(QStringLiteral("rows"), Tr("Rows of faces:"), 4, 1, 32);
    rows->setToolTip(Tr("Along the way of the sketch, or between two outlines of a loft"));
    auto* closeEnds = panel_.AddCheck(QStringLiteral("closeEnds"), Tr("Close the ends"), true);

    auto* faces = panel_.AddWholeNumber(QStringLiteral("facesOfMesh"), Tr("Faces, about:"), 200, 6, 2000);
    faces->setToolTip(Tr("More faces follow the mesh closer, fewer are easier to shape"));
    auto* keepEdges = panel_.AddCheck(QStringLiteral("keepEdges"), Tr("Keep sharp edges"), true);
    auto* hideMesh = panel_.AddCheck(QStringLiteral("hideMesh"), Tr("Hide the mesh"), true);
    auto* apart = panel_.AddNote(QStringLiteral("apart"));

    // Following a mesh takes a while, so the last result is kept.
    struct Followed {
        std::tuple<std::string, int, bool> from;
        kernel::Result<document::FormOfMesh> made;
    };
    auto followed = std::make_shared<Followed>();
    const auto whole = [](const ValueBox* box) { return static_cast<int>(box->value()); };
    const auto meshInputs = [=]() { return std::tuple{mesh->BodyId(), whole(faces), keepEdges->isChecked()}; };
    const auto form = [type]() { return static_cast<StartForm>(type->currentIndex()); };
    OnChange([=, this]() {
        const auto k = form();
        const bool flatSides = k == StartForm::Box || k == StartForm::Sheet;
        const bool tall = k == StartForm::Box || k == StartForm::Cylinder;
        panel_.SetShown(width, flatSides);
        panel_.SetShown(depth, flatSides);
        panel_.SetShown(radius, k == StartForm::Cylinder || k == StartForm::Sphere || k == StartForm::Ring);
        panel_.SetShown(tube, k == StartForm::Ring);
        panel_.SetShown(height, tall);
        panel_.SetShown(sharp, k == StartForm::Cylinder);
        panel_.SetShown(across, flatSides);
        panel_.SetShown(along, flatSides);
        panel_.SetShown(around, k == StartForm::Cylinder || k == StartForm::Ring);
        panel_.SetShown(aroundTube, k == StartForm::Ring);
        panel_.SetShown(up, tall);
        const bool one = k == StartForm::Extrusion || k == StartForm::Revolution || k == StartForm::Sweep;
        panel_.SetShown(sketch, one);
        panel_.SetShown(axis, k == StartForm::Revolution);
        panel_.SetShown(path, k == StartForm::Sweep);
        panel_.SetShown(sections, k == StartForm::Loft);
        panel_.SetShown(length, k == StartForm::Extrusion);
        panel_.SetShown(angle, k == StartForm::Revolution);
        for (QWidget* input : std::initializer_list<QWidget*>{mesh->button, faces, keepEdges, hideMesh, apart}) {
            panel_.SetShown(input, k == StartForm::Mesh);
        }
        if (meshInputs() != followed->from) {
            apart->clear(); // It is about the last result.
        }
        for (QWidget* input : std::initializer_list<QWidget*>{outline, rows, closeEnds}) {
            panel_.SetShown(input, one || k == StartForm::Loft);
        }
    });

    auto problem = std::make_shared<QString>();
    problemOfInputs_ = [problem]() { return *problem; };
    /// The form of the sketches, where they lie.
    const auto fromSketch = [=, this](const FeatureNode& f, StartForm k) {
        using Out = kernel::Result<freeform::Cage>;
        const freeform::SectionOptions options{whole(outline), whole(rows), closeEnds->isChecked()};
        const auto sketchOf = [this](const QVariant& id) { return workspace_.session_.GetFeature(id.toString().toStdString()); };
        const auto linesOf = [&](const QVariant& id) {
            const auto drawn = sketchOf(id);
            return drawn && (drawn->sketch || !drawn->curves.IsNull())
                       ? document::PathOf(*drawn)
                       : kernel::Result<kernel::Shape>::Failure("Draw a sketch with the outline first");
        };
        if (k == StartForm::Loft) {
            std::vector<kernel::Shape> outlines;
            for (int i = 0; i < sections->count(); ++i) {
                if (sections->item(i)->checkState() == Qt::Checked) {
                    const auto lines = linesOf(sections->item(i)->data(Qt::UserRole));
                    if (!lines) {
                        return Out::Failure(lines.error);
                    }
                    outlines.push_back(lines.value);
                }
            }
            return freeform::FormFromLoft(outlines, options);
        }
        const auto lines = linesOf(sketch->currentData());
        if (!lines) {
            return Out::Failure(lines.error);
        }
        const auto drawn = sketchOf(sketch->currentData());
        if (k == StartForm::Sweep) {
            if (path->currentData() == sketch->currentData()) {
                return Out::Failure("Select another sketch as the path");
            }
            const auto way = linesOf(path->currentData());
            return way ? freeform::FormFromSweep(lines.value, way.value, options) : Out::Failure(way.error);
        }
        if (!drawn->sketch) {
            return Out::Failure("This needs a sketch on a plane");
        }
        if (k == StartForm::Revolution) {
            const auto line = document::SketchAxis(f, *drawn);
            return line ? freeform::FormFromRevolution(lines.value, line.value, angle->value(), options) : Out::Failure(line.error);
        }
        const auto& n = drawn->plane.normal;
        const double unit = std::sqrt(n.x * n.x + n.y * n.y + n.z * n.z);
        const double far = length->value() / unit;
        return freeform::FormFromExtrusion(lines.value, {far * n.x, far * n.y, far * n.z}, options);
    };
    const auto fromMesh = [=, this]() {
        using Out = kernel::Result<freeform::Cage>;
        if (mesh->items.empty()) {
            return Out::Failure("Select the mesh to follow");
        }
        if (const auto from = meshInputs(); from != followed->from) {
            const auto shape = workspace_.session_.GetBodyShape(mesh->BodyId());
            *followed = {from, shape ? document::FormFromMesh(shape.value, whole(faces), keepEdges->isChecked())
                                     : kernel::Result<document::FormOfMesh>::Failure(shape.error)};
        }
        const auto& made = followed->made;
        apart->setText(made ? Tr("The form has %1 faces and is at most %2 away from the mesh.")
                                  .arg(made.value.cage.faces.size())
                                  .arg(viewport::LengthText(made.value.farthest, panel_.Unit()))
                            : QString());
        return made ? Out::Success(made.value.cage) : Out::Failure(made.error);
    };
    OnRead([=, this](FeatureNode& f) {
        const auto k = form();
        hideAfter_ = k == StartForm::Mesh && hideMesh->isChecked() ? mesh->BodyId() : std::string();
        const bool sketched = k >= StartForm::Extrusion; // Or on a mesh: it is in its place already.
        const auto cage = [&]() {
            if (k == StartForm::Mesh) {
                return fromMesh();
            }
            if (sketched) {
                return fromSketch(f, k);
            }
            switch (k) {
            case StartForm::Box:
                return freeform::MakeBox(width->value(), depth->value(), height->value(), {whole(across), whole(along), whole(up)});
            case StartForm::Cylinder:
                return freeform::MakeCylinder(radius->value(), height->value(), sharp->isChecked(), {whole(around), whole(up), 1});
            case StartForm::Sphere: return freeform::MakeSphere(radius->value());
            case StartForm::Ring:
                return freeform::MakeTorus(radius->value(), tube->value(), {whole(around), whole(aroundTube), 1});
            default: break;
            }
            return freeform::MakePlane(width->value(), depth->value(), {whole(across), whole(along), 1});
        }();
        f.parameters.erase(document::param::kAxisLine); // Is used up.
        *problem = cage ? QString() : QString::fromStdString(cage.error);
        if (!cage) {
            f.cage.reset();
            return;
        }
        if (sketched) {
            f.cage = std::make_shared<const freeform::Cage>(cage.value);
            return;
        }
        const double reach = k == StartForm::Box || k == StartForm::Sheet ? width->value() / 2.0
                             : k == StartForm::Ring                       ? radius->value() + tube->value()
                                                                          : radius->value();
        const auto spot = workspace_.FreeSpot(reach);
        auto placed = cage.value;
        for (auto& p : placed.points) {
            p = {p.x + spot.x, p.y + spot.y, p.z + spot.z};
        }
        f.cage = std::make_shared<const freeform::Cage>(std::move(placed));
    });
}

void FeatureForm::EditForm() {
    const auto cage = start_.cage;
    const auto shape = freeform::ShapeOf(*cage);
    auto problem = std::make_shared<QString>();
    problemOfInputs_ = [problem]() { return *problem; };
    if (!shape) {
        *problem = QString::fromStdString(shape.error);
        return;
    }
    const auto edges = std::make_shared<const std::vector<freeform::CageEdge>>(freeform::EdgesOf(*cage));
    const auto map = std::make_shared<const freeform::CageShape>(shape.value);
    const std::string bodyId = start_.outputBodyId;

    auto* parts = Pick("parts", Tr("Faces and edges:"), Tr("Select faces or edges of the form"), {Kind::Face, Kind::Edge}, true);
    parts->mixed = true;
    // What was selected when the command started is still there.
    std::vector<viewport::SelectionInfo> kept;
    for (const auto& item : workspace_.keptSelection_) {
        const auto index = item.kind == Kind::Face   ? workspace_.session_.ResolveFaceIndex(item.bodyId, item.subId)
                           : item.kind == Kind::Edge ? workspace_.session_.ResolveEdgeIndex(item.bodyId, item.subId)
                                                     : std::nullopt;
        if (index && item.bodyId == bodyId) {
            kept.push_back(item);
            kept.back().occtIndex = *index;
        }
    }
    panel_.SetItems(parts, std::move(kept));

    auto* action = panel_.AddChoice(QStringLiteral("action"), Tr("Do:"), {});
    const auto add = [action](const QString& text, CageAction value) { action->addItem(text, static_cast<int>(value)); };
    add(Tr("Move"), CageAction::Move);
    add(Tr("Extrude"), CageAction::Extrude);
    add(Tr("Add edge loop"), CageAction::InsertLoop);
    add(Tr("Sharpen edges"), CageAction::Crease);
    add(Tr("Smooth edges"), CageAction::Smooth);
    add(Tr("Delete faces"), CageAction::Delete);
    add(Tr("Divide faces"), CageAction::Refine);
    add(Tr("Bridge"), CageAction::Bridge);
    add(Tr("Fill hole"), CageAction::Fill);
    add(Tr("Weld edges"), CageAction::Weld);
    add(Tr("Merge to a point"), CageAction::Collapse);
    add(Tr("Slide edges"), CageAction::Slide);
    add(Tr("Flatten"), CageAction::Flatten);
    add(Tr("Straighten edges"), CageAction::Straighten);
    add(Tr("Pull to a face"), CageAction::PullTo);
    add(Tr("Match an edge"), CageAction::Match);
    add(Tr("Freeze"), CageAction::Freeze);
    add(Tr("Unfreeze"), CageAction::Unfreeze);
    add(Tr("Symmetry"), CageAction::Symmetry);
    const auto chosen = [action]() { return static_cast<CageAction>(action->currentData().toInt()); };

    const auto length = [this](const char* name, const QString& label) {
        return panel_.AddLength(QString::fromLatin1(name), label, 0.0, -kReach, kReach);
    };
    auto* outward = length("outward", Tr("Outward:"));
    auto* x = length("x", Tr("Along X:"));
    auto* y = length("y", Tr("Along Y:"));
    auto* z = length("z", Tr("Along Z:"));
    const auto angle = [this](const char* name, const QString& label) {
        return panel_.AddAngle(QString::fromLatin1(name), label, 0.0, -360.0, 360.0);
    };
    auto* turnX = angle("turnX", Tr("Turn around X:"));
    auto* turnY = angle("turnY", Tr("Turn around Y:"));
    auto* turnZ = angle("turnZ", Tr("Turn around Z:"));
    auto* scale = panel_.AddRatio(QStringLiteral("scale"), Tr("Scale:"), 1.0, 0.01, 100.0);
    auto* position = panel_.AddRatio(QStringLiteral("position"), Tr("Where, from 0 to 1:"), 0.5, 0.02, 0.98);
    auto* wholeRow = panel_.AddCheck(QStringLiteral("wholeRow"), Tr("Through the whole row of faces"), true);
    wholeRow->setToolTip(Tr("Without it, only the selected edges are joined within their faces"));
    auto* slide = panel_.AddRatio(QStringLiteral("slide"), Tr("How far, from -1 to 1:"), 0.5, -0.95, 0.95);
    slide->setToolTip(Tr("1 is where the next edge on one side lies, and -1 the one on the other side"));
    auto* target = Pick("target", Tr("Of another body:"), Tr("Select a face, or an edge to match"), {Kind::Face, Kind::Edge});
    target->button->setToolTip(Tr("The other body has to be above the form in the browser"));
    auto* tangent = panel_.AddCheck(QStringLiteral("tangent"), Tr("Run on smoothly"), true);
    auto* otherFace = panel_.AddCheck(QStringLiteral("otherFace"), Tr("From the other face at the edge"), false);
    auto* segments = panel_.AddWholeNumber(QStringLiteral("segments"), Tr("Rows of faces:"), 3, 1, 20);
    auto* arch = panel_.AddRatio(QStringLiteral("arch"), Tr("Arch:"), 1.0, 0.0, 10.0);
    arch->setToolTip(Tr("How far the bridge goes straight out before it bends over to the other side"));
    auto* whole = panel_.AddCheck(QStringLiteral("whole"), Tr("Go all around each opening"), true);
    auto* mirror = panel_.AddChoice(QStringLiteral("mirror"), Tr("Same on the other side:"),
                                    {Tr("No"), Tr("Across X"), Tr("Across Y"), Tr("Across Z")});
    mirror->setToolTip(Tr("Changes the matching parts on the other side of the middle of the form too"));
    auto* otherSide = panel_.AddCheck(QStringLiteral("otherSide"), Tr("Keep the other half"), false);
    otherSide->setToolTip(Tr("Where the halves differ, one of them is replaced by a copy of the other"));

    OnChange([=, this]() {
        const auto a = chosen();
        const bool moves = a == CageAction::Move || a == CageAction::Extrude;
        for (QWidget* input : std::initializer_list<QWidget*>{outward, x, y, z, turnX, turnY, turnZ, scale}) {
            panel_.SetShown(input, moves);
        }
        panel_.SetShown(position, a == CageAction::InsertLoop);
        panel_.SetShown(wholeRow, a == CageAction::InsertLoop);
        panel_.SetShown(slide, a == CageAction::Slide);
        const bool hadTarget = target->shown;
        panel_.SetShown(target->button, a == CageAction::PullTo || a == CageAction::Match);
        panel_.SetShown(tangent, a == CageAction::Match);
        panel_.SetShown(otherFace, a == CageAction::Match && tangent->isChecked());
        panel_.SetShown(otherSide, a == CageAction::Symmetry && mirror->currentIndex() > 0);
        parts->optional = a == CageAction::Refine || a == CageAction::Unfreeze;
        panel_.SetShown(segments, a == CageAction::Bridge);
        panel_.SetShown(arch, a == CageAction::Bridge);
        panel_.SetShown(whole, a == CageAction::Bridge || a == CageAction::Weld || a == CageAction::Match);
        whole->setText(a == CageAction::Match ? Tr("The whole side up to its corners") : Tr("Go all around each opening"));
        panel_.SetShown(mirror, a == CageAction::Symmetry || !cage->symmetry);
        panel_.SetShown(parts->button, a != CageAction::Symmetry);
        if (target->shown && !hadTarget && parts->items.empty()) {
            panel_.Activate(parts); // The form comes first.
        }
        workspace_.ShowPrompt();
    });

    // Dragging the form in the 3D view moves what is selected.
    auto from = std::make_shared<std::pair<kernel::Vec3, kernel::Vec3>>(); // The grabbed point, and the offset then
    workspace_.formDrag_ = [=, this](const std::string& body, const kernel::Vec3& point, bool begins) {
        if (body != bodyId || parts->items.empty() || (chosen() != CageAction::Move && chosen() != CageAction::Extrude)) {
            return;
        }
        if (begins) {
            *from = {point, {x->value(), y->value(), z->value()}};
            return;
        }
        const auto& [grabbed, before] = *from;
        dragging_ = true;
        x->setValue(before.x + point.x - grabbed.x);
        y->setValue(before.y + point.y - grabbed.y);
        z->setValue(before.z + point.z - grabbed.z);
        dragging_ = false;
    };
    workspace_.UpdateBodyDrags();

    freeform::CageSelection all;
    for (std::size_t i = 0; i < cage->faces.size(); ++i) {
        all.faces.push_back(static_cast<int>(i));
    }
    OnRead([=, this](FeatureNode& f) {
        freeform::CageEdit edit;
        edit.action = chosen();
        for (const auto& item : parts->items) {
            const auto index = static_cast<std::size_t>(std::max(item.occtIndex, 0));
            if (item.bodyId != bodyId || item.occtIndex < 0) {
                continue;
            }
            if (item.kind == Kind::Face && index < map->faces.size()) {
                edit.selection.faces.push_back(map->faces[index]);
            } else if (item.kind == Kind::Edge && index < map->edges.size()) {
                if (map->edges[index] >= 0) {
                    edit.selection.edges.push_back((*edges)[static_cast<std::size_t>(map->edges[index])]);
                } else { // A line inside of a face stands for that face.
                    edit.selection.faces.push_back(map->edgeFaces[index]);
                }
            }
        }
        std::sort(edit.selection.faces.begin(), edit.selection.faces.end());
        edit.selection.faces.erase(std::unique(edit.selection.faces.begin(), edit.selection.faces.end()), edit.selection.faces.end());
        edit.alongNormal = outward->value();
        edit.offset = {x->value(), y->value(), z->value()};
        edit.turnDegrees = {turnX->value(), turnY->value(), turnZ->value()};
        edit.scale = scale->value();
        edit.position = edit.action == CageAction::Slide ? slide->value() : position->value();
        edit.wholeRow = wholeRow->isChecked();
        edit.keepOtherSide = otherSide->isChecked();
        edit.segments = static_cast<int>(segments->value());
        edit.arch = arch->value();
        edit.wholeOpenings = whole->isChecked();
        if (mirror->currentIndex() > 0) {
            edit.mirror = MiddlePlane(*cage, mirror->currentIndex() - 1);
        }
        problem->clear();
        if (edit.action == CageAction::Symmetry) {
            edit.selection = {};
        }
        if ((edit.action == CageAction::PullTo || edit.action == CageAction::Match) && !target->items.empty()) {
            const auto& item = target->items.back();
            const bool wantsEdge = edit.action == CageAction::Match;
            if (item.bodyId == bodyId || item.occtIndex < 0 || (item.kind == Kind::Edge) != wantsEdge) {
                *problem = wantsEdge ? DesktopWorkspace::tr("Select an edge of another body to match")
                                     : DesktopWorkspace::tr("Select a face of another body to pull the form to");
                f.cage = cage;
                return;
            }
            const auto body = workspace_.session_.GetBodyShape(item.bodyId);
            if (body) {
                const auto part = wantsEdge ? kernel::KernelAdapter::GetEdgeSubShape(body.value, item.occtIndex)
                                            : kernel::KernelAdapter::GetFaceSubShape(body.value, item.occtIndex);
                edit.target = part ? part.value : kernel::Shape{};
                if (wantsEdge && tangent->isChecked()) {
                    edit.targetFace = freeform::FaceBeside(body.value, item.occtIndex, FrameOf(*cage, all).middle, otherFace->isChecked());
                }
            }
        }
        if (edit.selection.IsEmpty() && !parts->optional && edit.action != CageAction::Symmetry) {
            *problem = parts->items.empty() ? QString() : DesktopWorkspace::tr("Select faces of the form, or edges between them");
            f.cage = cage;
            return;
        }
        auto changed = freeform::Edit(*cage, edit);
        if (!changed) {
            *problem = QString::fromStdString(changed.error);
            return;
        }
        f.cage = std::make_shared<const freeform::Cage>(std::move(changed.value));
    });
}

} // namespace spark3d::ui::desktop
