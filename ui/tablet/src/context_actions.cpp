#include "context_actions.hpp"

#include "command_menu.hpp"
#include "spark3d/document/hole_place.hpp"
#include "spark3d/ui/tablet/tablet_bridge.hpp"

#include <algorithm>
#include <iterator>

namespace spark3d::ui::tablet {

using document::FeatureType;
using viewport::SelectionKind;

namespace {

struct EditAction {
    const char* id;
    const char* label;
    const char* icon;
    EditKind kind;
};

constexpr EditAction kEditActions[] = {
    {"edit.offset", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Offset Face"), "offset-face", EditKind::OffsetFace},
    {"edit.extrude", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Extrude"), "extrude", EditKind::Extrude},
    {"edit.tilt_face", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Tilt Face"), "tilt-face", EditKind::TiltFace},
    {"edit.shell", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Shell"), "shell", EditKind::Shell},
    {"edit.fillet", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Fillet"), "fillet", EditKind::Fillet},
    {"edit.chamfer", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Chamfer"), "chamfer", EditKind::Chamfer},
    {"edit.extrude_sketch", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Extrude"), "extrude", EditKind::ExtrudeSketch},
    {"edit.move_body", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Move / Rotate"), "move-body", EditKind::MoveBody},
    {"edit.scale_body", QT_TRANSLATE_NOOP("spark3d::ui::tablet::TabletBridge", "Scale"), "scale", EditKind::ScaleBody},
};

} // namespace

bool CanOffset(const document::ICommandSession& session, const std::vector<viewport::SelectionInfo>& items) {
    const auto faces = session.ListFaces(items.back().bodyId);
    return std::all_of(items.begin(), items.end(), [&](const auto& item) {
        return std::any_of(faces.begin(), faces.end(), [&](const auto& face) {
            return face.id == item.subId && (face.info.surfaceType == kernel::FaceSurfaceType::Plane ||
                                             face.info.surfaceType == kernel::FaceSurfaceType::Cylinder);
        });
    });
}

EditKind EditOf(const QString& command) {
    const auto found = std::find_if(std::begin(kEditActions), std::end(kEditActions), [&](const EditAction& action) { return command == QLatin1String(action.id); });
    return found == std::end(kEditActions) ? EditKind::None : found->kind;
}

QVariantList ContextActions(const ActionScene& scene) {
    QVariantList out;
    const SelectionKind kind = scene.items.empty() ? SelectionKind::None : scene.items.back().kind;
    const auto edit = [&](EditKind wanted) {
        for (const auto& action : kEditActions) {
            if (action.kind == wanted) {
                auto entry = MenuEntry(QLatin1String(action.id), TabletBridge::tr(action.label), QLatin1String(action.icon));
                entry[QStringLiteral("active")] = scene.activeEdit == wanted;
                out << entry;
            }
        }
    };
    const auto own = [&](const char* id, const QString& label, const char* icon) {
        out << MenuEntry(QLatin1String(id), label, QLatin1String(icon));
    };
    const auto desktop = [&](const char* id, const QString& label, const char* icon) {
        if (scene.hasHost) {
            own(id, label, icon);
        }
    };

    if (scene.viewOnly) {
        if (kind == SelectionKind::Body) {
            own("tablet.isolate", TabletBridge::tr("Isolate"), "isolate");
            own("tablet.hide", TabletBridge::tr("Hide"), "hide");
        }
        return out;
    }
    if (!scene.sketchId.empty()) {
        edit(EditKind::ExtrudeSketch);
        desktop("revolveButton", TabletBridge::tr("Revolve"), "revolve");
        desktop("tablet.edit_sketch", TabletBridge::tr("Edit Sketch"), "edit-sketch");
        return out;
    }
    if (!scene.datumId.empty()) {
        if (const auto datum = scene.session.GetFeature(scene.datumId); datum && datum->type == FeatureType::WorkPlane) {
            desktop("sketch.on_face", TabletBridge::tr("Sketch"), "sketch");
        }
        desktop("tablet.edit_datum", TabletBridge::tr("Edit"), "edit-feature");
        return out;
    }
    switch (kind) {
    case SelectionKind::Face: {
        const bool one = scene.items.size() == 1;
        const auto faces = scene.session.ListFaces(scene.items.back().bodyId);
        const auto allAre = [&](kernel::FaceSurfaceType type) {
            return std::all_of(scene.items.begin(), scene.items.end(), [&](const auto& item) {
                return std::any_of(faces.begin(), faces.end(), [&](const auto& f) {
                    return f.id == item.subId && f.info.surfaceType == type;
                });
            });
        };
        const bool flat = allAre(kernel::FaceSurfaceType::Plane);
        const bool round = allAre(kernel::FaceSurfaceType::Cylinder);
        if (CanOffset(scene.session, scene.items)) {
            edit(EditKind::OffsetFace);
        }
        if (flat) {
            edit(EditKind::Extrude);
        }
        if (flat && one) {
            edit(EditKind::TiltFace);
        }
        if (flat) {
            edit(EditKind::Shell);
            desktop("draftButton", TabletBridge::tr("Draft"), "draft");
        }
        if (flat && one) {
            desktop("sketch.on_face", TabletBridge::tr("Sketch"), "sketch");
            desktop("holeButton", TabletBridge::tr("Hole"), "hole");
        }
        if (round && one) {
            desktop("threadButton", TabletBridge::tr("Thread"), "thread");
            const auto face = std::find_if(faces.begin(), faces.end(), [&](const auto& f) { return f.id == scene.items.back().subId; });
            const auto shape = scene.session.GetBodyShape(scene.items.back().bodyId);
            if (shape && document::PlaneOnRoundFace(shape.value, face->currentIndex, 0.0)) { // Not inside a hole
                desktop("sketch.on_face", TabletBridge::tr("Sketch"), "sketch");
                desktop("holeButton", TabletBridge::tr("Hole"), "hole");
            }
        }
        own("tablet.delete_face", one ? TabletBridge::tr("Delete Face") : TabletBridge::tr("Delete Faces"), "delete-face");
        if (flat && one) {
            own("tablet.look_at", TabletBridge::tr("Look At"), "look-at");
        }
        break;
    }
    case SelectionKind::Edge:
        edit(EditKind::Fillet);
        edit(EditKind::Chamfer);
        break;
    case SelectionKind::Body:
        edit(EditKind::MoveBody);
        edit(EditKind::ScaleBody);
        if (scene.items.size() > 1) {
            own("tablet.union", TabletBridge::tr("Union"), "union");
            own("tablet.subtract", TabletBridge::tr("Subtract"), "subtract");
            own("tablet.intersect", TabletBridge::tr("Intersect"), "intersect");
        } else {
            desktop("splitBodyButton", TabletBridge::tr("Split"), "split-body");
        }
        desktop("rectangularPatternButton", TabletBridge::tr("Pattern"), "pattern-rect");
        desktop("circularPatternButton", TabletBridge::tr("Circular"), "pattern-circ");
        desktop("mirrorButton", TabletBridge::tr("Mirror"), "mirror");
        own("tablet.isolate", TabletBridge::tr("Isolate"), "isolate");
        own("tablet.hide", TabletBridge::tr("Hide"), "hide");
        break;
    case SelectionKind::Area:
    case SelectionKind::Vertex:
    case SelectionKind::Sketch:
    case SelectionKind::Datum:
    case SelectionKind::None:
        break;
    }
    return out;
}

} // namespace spark3d::ui::tablet
