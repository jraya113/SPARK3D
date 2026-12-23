// Freeform bodies: the panel that makes one, and the panel that pulls it into shape.
#include "feature_form.hpp"

#include "spark3d/freeform/cage_edit.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QToolButton>

#include <algorithm>
#include <memory>
#include <optional>
#include <utility>

namespace spark3d::ui::desktop {

using document::FeatureNode;
using document::FeatureType;
using freeform::CageAction;

namespace {

enum class StartForm { Box, Cylinder, Sphere, Ring, Sheet };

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
                                  {Tr("Box"), Tr("Cylinder"), Tr("Sphere"), Tr("Ring"), Tr("Flat sheet")});
    const auto size = [this](const char* name, const QString& label, double value) {
        return panel_.AddLength(QString::fromLatin1(name), label, value, 0.01, kReach);
    };
    auto* width = size("width", Tr("Width (X):"), 60.0);
    auto* depth = size("depth", Tr("Depth (Y):"), 40.0);
    auto* radius = size("radius", Tr("Radius:"), 25.0);
    auto* tube = size("tube", Tr("Radius of the tube:"), 8.0);
    auto* height = size("height", Tr("Height (Z):"), 30.0);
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

    const auto form = [type]() { return static_cast<StartForm>(type->currentIndex()); };
    OnChange([=, this]() {
        const auto k = form();
        const bool flatSides = k == StartForm::Box || k == StartForm::Sheet;
        const bool tall = k == StartForm::Box || k == StartForm::Cylinder;
        panel_.SetShown(width, flatSides);
        panel_.SetShown(depth, flatSides);
        panel_.SetShown(radius, !flatSides);
        panel_.SetShown(tube, k == StartForm::Ring);
        panel_.SetShown(height, tall);
        panel_.SetShown(sharp, k == StartForm::Cylinder);
        panel_.SetShown(across, flatSides);
        panel_.SetShown(along, flatSides);
        panel_.SetShown(around, k == StartForm::Cylinder || k == StartForm::Ring);
        panel_.SetShown(aroundTube, k == StartForm::Ring);
        panel_.SetShown(up, tall);
    });

    auto problem = std::make_shared<QString>();
    problemOfInputs_ = [problem]() { return *problem; };
    const auto whole = [](const ValueBox* box) { return static_cast<int>(box->value()); };
    OnRead([=, this](FeatureNode& f) {
        const auto k = form();
        const auto cage = [&]() {
            switch (k) {
            case StartForm::Box:
                return freeform::MakeBox(width->value(), depth->value(), height->value(), {whole(across), whole(along), whole(up)});
            case StartForm::Cylinder:
                return freeform::MakeCylinder(radius->value(), height->value(), sharp->isChecked(), {whole(around), whole(up), 1});
            case StartForm::Sphere: return freeform::MakeSphere(radius->value());
            case StartForm::Ring:
                return freeform::MakeTorus(radius->value(), tube->value(), {whole(around), whole(aroundTube), 1});
            case StartForm::Sheet: break;
            }
            return freeform::MakePlane(width->value(), depth->value(), {whole(across), whole(along), 1});
        }();
        *problem = cage ? QString() : QString::fromStdString(cage.error);
        if (!cage) {
            f.cage.reset();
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
    add(Tr("Refine all"), CageAction::Refine);
    add(Tr("Bridge"), CageAction::Bridge);
    add(Tr("Fill hole"), CageAction::Fill);
    add(Tr("Weld edges"), CageAction::Weld);
    add(Tr("Merge to a point"), CageAction::Collapse);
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
    auto* segments = panel_.AddWholeNumber(QStringLiteral("segments"), Tr("Rows of faces:"), 3, 1, 20);
    auto* arch = panel_.AddRatio(QStringLiteral("arch"), Tr("Arch:"), 1.0, 0.0, 10.0);
    arch->setToolTip(Tr("How far the bridge goes straight out before it bends over to the other side"));
    auto* whole = panel_.AddCheck(QStringLiteral("whole"), Tr("Go all around each opening"), true);
    auto* mirror = panel_.AddChoice(QStringLiteral("mirror"), Tr("Same on the other side:"),
                                    {Tr("No"), Tr("Across X"), Tr("Across Y"), Tr("Across Z")});
    mirror->setToolTip(Tr("Changes the matching parts on the other side of the middle of the form too"));

    OnChange([=, this]() {
        const auto a = chosen();
        const bool moves = a == CageAction::Move || a == CageAction::Extrude;
        for (QWidget* input : std::initializer_list<QWidget*>{outward, x, y, z, turnX, turnY, turnZ, scale}) {
            panel_.SetShown(input, moves);
        }
        panel_.SetShown(position, a == CageAction::InsertLoop);
        panel_.SetShown(segments, a == CageAction::Bridge);
        panel_.SetShown(arch, a == CageAction::Bridge);
        panel_.SetShown(whole, a == CageAction::Bridge || a == CageAction::Weld);
        panel_.SetShown(mirror, a != CageAction::Refine);
        panel_.SetShown(parts->button, a != CageAction::Refine);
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

    OnRead([=](FeatureNode& f) {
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
        edit.position = position->value();
        edit.segments = static_cast<int>(segments->value());
        edit.arch = arch->value();
        edit.wholeOpenings = whole->isChecked();
        if (mirror->currentIndex() > 0) {
            edit.mirror = MiddlePlane(*cage, mirror->currentIndex() - 1);
        }
        problem->clear();
        if (edit.action == CageAction::Refine) {
            edit.selection = {};
        } else if (edit.selection.IsEmpty()) {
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
