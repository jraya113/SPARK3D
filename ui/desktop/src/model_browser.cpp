#include "spark3d/ui/desktop/desktop_workspace.hpp"

#ifdef SPARK3D_HAS_AIRCRAFT
#include "aircraft.hpp"
#endif
#include "parameter_dialog.hpp"
#ifdef SPARK3D_HAS_SIMULATION
#include "simulation.hpp"
#endif
#include "rocket_panel.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"
#include "theme.hpp"

#include <QDockWidget>
#include <QFont>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

constexpr int kRoleBodyId = Qt::UserRole;
constexpr int kRoleFeatureId = Qt::UserRole + 1;
constexpr int kRoleDatum = Qt::UserRole + 2;       // ID of a plane, axis or point of the origin, or of a work plane
constexpr int kRoleGroup = Qt::UserRole + 3;       // Name of a group that remembers being open
constexpr int kRoleEndOfPart = Qt::UserRole + 4;
constexpr int kRoleConfiguration = Qt::UserRole + 5; // Its name
constexpr int kRoleAnnotation = Qt::UserRole + 6;    // Its ID
constexpr int kRoleView = Qt::UserRole + 7;          // The ID of a view of a presentation

using document::FeatureType;

/// The icon with a warning sign in its corner.
QIcon WithWarning(const QIcon& icon) {
    constexpr int kSize = 16;
    constexpr int kScale = 2;
    QPixmap picture = icon.pixmap(QSize(kSize, kSize), kScale);
    QPainter painter(&picture);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(0x7a, 0x4a, 0x00), 0.8));
    painter.setBrush(QColor(0xff, 0xc1, 0x07));
    painter.drawPolygon(QPolygonF{{11.0, 6.5}, {15.5, 15.3}, {6.5, 15.3}});
    painter.setPen(QPen(QColor(0x2b, 0x2f, 0x36), 1.3));
    painter.drawLine(QPointF(11.0, 9.6), QPointF(11.0, 12.0));
    painter.drawPoint(QPointF(11.0, 13.8));
    return QIcon(picture);
}

QString IconOf(const document::FeatureNode& feature) {
    switch (feature.type) {
    case FeatureType::Box: return QStringLiteral("box");
    case FeatureType::Sphere: return QStringLiteral("sphere");
    case FeatureType::Cone: return QStringLiteral("cone");
    case FeatureType::Torus: return QStringLiteral("torus");
    case FeatureType::Cylinder: return QStringLiteral("cylinder");
    case FeatureType::ExtrudeRect:
    case FeatureType::ExtrudeCircle:
    case FeatureType::ExtrudePolygon:
    case FeatureType::ExtrudeSketch: return QStringLiteral("extrude");
    case FeatureType::RevolveRect:
    case FeatureType::RevolveSketch: return QStringLiteral("revolve");
    case FeatureType::LoftCircles:
    case FeatureType::LoftSketch: return QStringLiteral("loft");
    case FeatureType::Fillet: return QStringLiteral("fillet");
    case FeatureType::Chamfer: return QStringLiteral("chamfer");
    case FeatureType::PushPullFace: return QStringLiteral("push-pull");
    case FeatureType::OffsetFace: return QStringLiteral("offset-face");
    case FeatureType::MoveFace: return QStringLiteral("move-body");
    case FeatureType::RotateFace:
        return QStringLiteral("tilt-face");
    case FeatureType::Shell: return QStringLiteral("shell");
    case FeatureType::DeleteFaces: return QStringLiteral("delete-face");
    case FeatureType::Hole: return QStringLiteral("hole");
    case FeatureType::Thread: return QStringLiteral("thread");
    case FeatureType::Rib:
    case FeatureType::RibSketch: return QStringLiteral("rib");
    case FeatureType::Draft: return QStringLiteral("draft");
    case FeatureType::Sweep:
    case FeatureType::SweepSketch: return QStringLiteral("sweep");
    case FeatureType::PatternSketch: return QStringLiteral("pattern-sketch");
    case FeatureType::PatternPath: return QStringLiteral("pattern-path");
    case FeatureType::PatternRectangular: return QStringLiteral("pattern-rect");
    case FeatureType::PatternCircular: return QStringLiteral("pattern-circ");
    case FeatureType::Mirror: return QStringLiteral("mirror");
    case FeatureType::CombineBodies: return QStringLiteral("union");
    case FeatureType::SplitBody: return QStringLiteral("split-body");
    case FeatureType::SplitFace: return QStringLiteral("split-face");
    case FeatureType::MoveBody: return QStringLiteral("move-body");
    case FeatureType::ScaleBody: return QStringLiteral("scale");
    case FeatureType::Freeform: return QStringLiteral("form");
    case FeatureType::Coil: return QStringLiteral("coil");
    case FeatureType::Emboss: return QStringLiteral("emboss");
    case FeatureType::WorkPlane: return QStringLiteral("work-plane");
    case FeatureType::WorkAxis: return QStringLiteral("work-axis");
    case FeatureType::WorkPoint: return QStringLiteral("work-point");
    case FeatureType::Fastener: return QStringLiteral("fastener");
    case FeatureType::Mate: return QStringLiteral("constrain");
    case FeatureType::Joint: return QStringLiteral("joint");
    case FeatureType::SheetMetalFace: return QStringLiteral("sheet-face");
    case FeatureType::SheetMetalFlange: return QStringLiteral("sheet-flange");
    case FeatureType::SheetMetalHem: return QStringLiteral("sheet-hem");
    case FeatureType::SheetMetalContour: return QStringLiteral("sheet-contour");
    case FeatureType::SheetMetalFold: return QStringLiteral("sheet-bend");
    case FeatureType::SheetMetalJoin: return QStringLiteral("sheet-join");
    case FeatureType::SheetMetalCut: return QStringLiteral("sheet-cut");
    case FeatureType::SheetMetalSide: return QStringLiteral("sheet-side");
    case FeatureType::SheetMetalMark: return QStringLiteral("sheet-mark");
    case FeatureType::SheetMetalRip: return QStringLiteral("sheet-rip");
    case FeatureType::SheetMetalCorner: return QStringLiteral("sheet-corner");
    case FeatureType::SheetMetalConvert: return QStringLiteral("sheet-convert");
    case FeatureType::SheetMetalUnfold: return QStringLiteral("sheet-unfold");
    case FeatureType::SheetMetalRefold: return QStringLiteral("sheet-refold");
    case FeatureType::SheetMetalPunch: return QStringLiteral("sheet-punch");
    case FeatureType::SheetMetalRoll: return QStringLiteral("sheet-roll");
    case FeatureType::SheetMetalLoft: return QStringLiteral("sheet-loft");
    case FeatureType::BoundaryPatch: return QStringLiteral("boundary-patch");
    case FeatureType::LoftSurface: return QStringLiteral("loft-surface");
    case FeatureType::OffsetSurface: return QStringLiteral("offset-surface");
    case FeatureType::RuledSurface: return QStringLiteral("ruled-surface");
    case FeatureType::ReplaceFace: return QStringLiteral("replace-face");
    case FeatureType::ExtendEdges:
    case FeatureType::ExtendSurface: return QStringLiteral("extend-surface");
    case FeatureType::TrimSurface: return QStringLiteral("trim-surface");
    case FeatureType::StitchSurfaces: return QStringLiteral("stitch");
    case FeatureType::ThickenFace: return QStringLiteral("thicken");
    case FeatureType::Sketch: return QStringLiteral("sketch");
    case FeatureType::Boolean:
        switch (feature.booleanOp) {
        case kernel::BooleanOp::Fuse: return QStringLiteral("union");
        case kernel::BooleanOp::Cut: return QStringLiteral("subtract");
        case kernel::BooleanOp::Common: return QStringLiteral("intersect");
        }
        break;
    case FeatureType::ImportedBody: return QStringLiteral("import");
    case FeatureType::GearPair: return QStringLiteral("gear-pair");
    case FeatureType::Shaft: return QStringLiteral("shaft");
    case FeatureType::Spring: return QStringLiteral("spring");
    case FeatureType::Bearing: return QStringLiteral("bearing");
    case FeatureType::BoltedJoint: return QStringLiteral("bolted-joint");
    case FeatureType::Frame: return QStringLiteral("frame");
    case FeatureType::TrimMember: return QStringLiteral("trim-member");
    case FeatureType::EndCap: return QStringLiteral("end-cap");
    case FeatureType::Gusset: return QStringLiteral("gusset");
    case FeatureType::Pipe: return QStringLiteral("pipe");
    case FeatureType::Harness: return QStringLiteral("harness");
    case FeatureType::MoldSplit: return QStringLiteral("mold");
    case FeatureType::MoldCooling: return QStringLiteral("mold-cooling");
    case FeatureType::EjectorPins: return QStringLiteral("ejector-pins");
    case FeatureType::MoldBase: return QStringLiteral("mold-base");
    case FeatureType::Constraint: {
        const auto kind = feature.parameters.find(document::param::kKind);
        const int value = kind == feature.parameters.end() ? 0 : static_cast<int>(kind->second);
        if (document::IsSetOfParts(feature)) {
            return static_cast<document::ConstraintKind>(value) == document::ConstraintKind::RigidGroup ? QStringLiteral("rigid-group")
                                                                                                        : QStringLiteral("contact-set");
        }
        if (assembly::IsMotion(static_cast<document::ConstraintKind>(value))) {
            return QStringLiteral("motion");
        }
        return assembly::IsJoint(static_cast<document::ConstraintKind>(value)) ? QStringLiteral("joint")
                                                                               : QStringLiteral("constrain");
    }
    case FeatureType::RocketNose:
        return feature.toolBodyId.empty() ? QStringLiteral("nose-cone") : QStringLiteral("side-boosters");
    case FeatureType::RocketTube: return QStringLiteral("body-tube");
    case FeatureType::RocketTransition: return QStringLiteral("rocket-transition");
    case FeatureType::RocketFins: return QStringLiteral("rocket-fins");
    case FeatureType::RocketMotorMount: return QStringLiteral("motor-mount");
    case FeatureType::RocketLug: return QStringLiteral("launch-lug");
    case FeatureType::RocketLoad: return QStringLiteral("parachute");
    case FeatureType::Derive:
    case FeatureType::DerivedParameters: return QStringLiteral("derive");
    case FeatureType::JointOrigin: return QStringLiteral("joint-origin");
    case FeatureType::Component:
        if (const auto item = generators::ReadLibraryKey(feature.componentFile)) {
            const auto* family = generators::FindLibraryFamily(item->family);
            const auto group = family ? family->group : generators::LibraryGroup::Bolts;
            return group == generators::LibraryGroup::Steel      ? QStringLiteral("frame")
                   : group == generators::LibraryGroup::Bearings ? QStringLiteral("bearing")
                                                                 : QStringLiteral("fastener");
        }
        return feature.component && !feature.component->children.empty() ? QStringLiteral("assembly") : QStringLiteral("part");
    }
    return QStringLiteral("part");
}

/// How a component can still move.
QString FreedomText(const document::FeatureNode& component, const document::AssemblyState& state) {
    const auto grounded = component.parameters.find(document::param::kGrounded);
    if (grounded != component.parameters.end() && grounded->second != 0.0) {
        return DesktopWorkspace::tr("Grounded");
    }
    const auto freedom = state.freedom.find(component.id);
    const int ways = freedom == state.freedom.end() ? 0 : freedom->second;
    return ways == 0 ? DesktopWorkspace::tr("Held in place")
                     : DesktopWorkspace::tr("Can still move in %1 of 6 ways").arg(ways);
}

} // namespace

void DesktopWorkspace::BuildModelBrowser() {
    browserDock_ = new QDockWidget(tr("Model"), this);
    browserDock_->setObjectName(QStringLiteral("browserDock"));
    browserDock_->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);

    auto* pane = new QWidget(browserDock_);
    pane->setObjectName(QStringLiteral("browserPane"));
    pane->setAttribute(Qt::WA_StyledBackground);
    auto* column = new QVBoxLayout(pane);
    column->setContentsMargins(4, 4, 4, 0);
    column->setSpacing(4);
    auto* search = new QLineEdit(pane);
    search->setObjectName(QStringLiteral("browserSearch"));
    search->setPlaceholderText(tr("Search the model"));
    search->setClearButtonEnabled(true);
    connect(search, &QLineEdit::textChanged, this, &DesktopWorkspace::FilterBrowser);
    column->addWidget(search);

    modelBrowser_ = new QTreeWidget(pane);
    modelBrowser_->setObjectName(QStringLiteral("modelBrowser"));
    modelBrowser_->setMinimumWidth(220);
    modelBrowser_->setHeaderHidden(true);
    modelBrowser_->setIndentation(16);
    modelBrowser_->setIconSize(QSize(16, 16));
    // As in a file list: F2, or a second click on the selected name, renames.
    modelBrowser_->setEditTriggers(QAbstractItemView::EditKeyPressed | QAbstractItemView::SelectedClicked);
    modelBrowser_->setDragDropMode(QAbstractItemView::InternalMove);
    modelBrowser_->viewport()->installEventFilter(this); // Drops change the document, not the tree.
    modelBrowser_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(modelBrowser_, &QTreeWidget::customContextMenuRequested, this, &DesktopWorkspace::ShowBrowserMenu);
    connect(modelBrowser_, &QTreeWidget::itemClicked, this, &DesktopWorkspace::OnBrowserItemClicked);
    connect(modelBrowser_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
#ifdef SPARK3D_HAS_SIMULATION
        if (simulation_->OpenBrowserItem(item)) {
            return;
        }
#endif
        if (const QString feature = item->data(0, kRoleFeatureId).toString(); !feature.isEmpty()) {
            EditFeature(feature);
        } else if (const int annotation = item->data(0, kRoleAnnotation).toInt(); annotation != 0) {
            OnAnnotationActivated(annotation);
        } else if (const int view = item->data(0, kRoleView).toInt(); view != 0) {
            // The tree must not be rebuilt while it handles the click.
            QMetaObject::invokeMethod(this, [this, view]() {
                ParameterDialog::RunCommand(this, [this, view]() { ShowView(view, true); });
            }, Qt::QueuedConnection);
        } else if (const QString row = item->data(0, kRoleConfiguration).toString(); !row.isEmpty()) {
            // The tree must not be rebuilt while it handles the click.
            QMetaObject::invokeMethod(this, [this, row]() {
                ParameterDialog::RunCommand(this, [this, row]() { ActivateConfiguration(row); });
            }, Qt::QueuedConnection);
        }
    });
    connect(modelBrowser_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item) {
        if (const int view = item->data(0, kRoleView).toInt(); view != 0) {
            QMetaObject::invokeMethod(this, [this, view, name = item->text(0).trimmed()]() { RenameView(view, name); }, Qt::QueuedConnection);
            return;
        }
        const std::string id = item->data(0, kRoleFeatureId).toString().toStdString();
        const auto feature = session_.GetFeature(id);
        const std::string name = item->text(0).trimmed().toStdString();
        if (!feature || feature->name == name) {
            return;
        }
        // The tree must not be rebuilt while it reports this change.
        QMetaObject::invokeMethod(this, [this, renamed = *feature, name]() mutable {
            if (name.empty()) {
                RefreshFromDocument();
                return;
            }
            renamed.name = name;
            Report(session_.UpdateFeature(renamed), tr("Renamed to %1.").arg(QString::fromStdString(name)));
        }, Qt::QueuedConnection);
    });
    modelControls_.push_back(modelBrowser_);
    column->addWidget(modelBrowser_);
    BuildDrawingBrowser(pane);
    column->addWidget(drawingBrowser_);

    browserDock_->setWidget(pane);
    addDockWidget(Qt::LeftDockWidgetArea, browserDock_);
}

void DesktopWorkspace::FilterBrowser(const QString& text) {
    const std::function<bool(QTreeWidgetItem*)> show = [&](QTreeWidgetItem* item) {
        bool any = text.isEmpty() || item->text(0).contains(text, Qt::CaseInsensitive);
        for (int i = 0; i < item->childCount(); ++i) {
            any = show(item->child(i)) || any;
        }
        item->setHidden(!any);
        if (any && !text.isEmpty()) {
            item->setExpanded(true);
        }
        return any;
    };
    if (drawingBrowser_->topLevelItemCount() > 0) {
        show(drawingBrowser_->topLevelItem(0));
        drawingBrowser_->topLevelItem(0)->setHidden(false);
    }
    for (int i = 0; i < modelBrowser_->topLevelItemCount(); ++i) {
        show(modelBrowser_->topLevelItem(i));
    }
    if (modelBrowser_->topLevelItemCount() > 0) {
        modelBrowser_->topLevelItem(0)->setHidden(false); // The document itself
    }
}

void DesktopWorkspace::RefreshFromDocument() {
    FollowConfiguration();
    ShowSurroundings();
    ShowJointOrigins();
    ShowUsableTabs();
    if (presentation_) {
        TakeShownView();
    }
    UpdateDocumentTitle();
    RefreshDrawing();
    RefreshRender();
    if (exploded_.on) {
        ShowExploded();
    }
    UpdateBodyDrags();
    ShowBodyLooks();
    ShowHiddenBodies();
    ShowCenterOfMass();
    rocketPanel_->Refresh();
    if (selection_.kind == viewport::SelectionKind::Sketch ? !session_.GetFeature(selection_.bodyId)
        : selection_.kind != viewport::SelectionKind::None && !session_.GetBodyShape(selection_.bodyId)) {
        OnSelectionChanged({}); // The selected body is gone.
    }

    std::map<QString, bool> wasOpen{{QStringLiteral("root"), true}, {QStringLiteral("bodies"), true}, {QStringLiteral("views"), true}};
    for (QTreeWidgetItemIterator it(modelBrowser_); *it; ++it) {
        if (const QString group = (*it)->data(0, kRoleGroup).toString(); !group.isEmpty()) {
            wasOpen[group] = (*it)->isExpanded();
        }
    }
    const QSignalBlocker quiet(modelBrowser_);
    modelBrowser_->clear();
    const auto add = [](QTreeWidgetItem* parent, const QString& text, const QString& icon) {
        auto* item = new QTreeWidgetItem(parent, {text});
        item->setIcon(0, MakeCadIcon(icon, 16));
        item->setFlags(item->flags() & ~Qt::ItemIsDragEnabled);
        return item;
    };

    // Only features and the End of Part marker can be dragged.
    const auto dragging = [](QTreeWidgetItem* item, bool on) {
        item->setFlags(on ? item->flags() | Qt::ItemIsDragEnabled : item->flags() & ~Qt::ItemIsDragEnabled);
        return item;
    };
    auto* root = dragging(new QTreeWidgetItem(modelBrowser_, {surroundings_ ? tr("%1 in %2").arg(documentName_, surroundings_->assembly) : documentName_}), false);
    const auto features = session_.ListFeatures();
    const bool isAssembly = std::any_of(features.begin(), features.end(),
                                        [](const auto& f) { return f.type == FeatureType::Component; });
    root->setIcon(0, MakeCadIcon(presentation_ ? QStringLiteral("new-presentation") : isAssembly ? QStringLiteral("assembly") : QStringLiteral("part"), 16));
    root->setData(0, kRoleGroup, QStringLiteral("root"));
    const auto finish = [&]() {
        for (QTreeWidgetItemIterator it(modelBrowser_); *it; ++it) {
            if (const QString group = (*it)->data(0, kRoleGroup).toString(); !group.isEmpty()) {
                (*it)->setExpanded(wasOpen[group]);
            }
        }
        if (const auto* search = findChild<QLineEdit*>(QStringLiteral("browserSearch")); !search->text().isEmpty()) {
            FilterBrowser(search->text());
        }
        UpdateBodyCount(static_cast<int>(session_.ListBodies().size()));
    };

    if (presentation_) {
        const auto views = PresentedViews();
        auto* group = add(root, tr("Views (%1)").arg(views.views.size()), QStringLiteral("presentation"));
        group->setData(0, kRoleGroup, QStringLiteral("views"));
        for (const auto& view : views.views) {
            auto* item = add(group, QString::fromStdString(view.name), QStringLiteral("save-view"));
            item->setData(0, kRoleView, view.id);
            item->setFlags(item->flags() | Qt::ItemIsEditable);
            item->setToolTip(0, tr("Double-click to show this view"));
            if (view.id == presentation_->shown) {
                QFont bold = modelBrowser_->font();
                bold.setBold(true);
                item->setFont(0, bold);
            }
        }
    }

    const auto bodies = session_.ListBodies();
    const auto bodyMaterials = document::BodyMaterials(session_);
    auto* bodiesRoot = add(root, tr("Solid Bodies (%1)").arg(bodies.size()), QStringLiteral("solid-bodies"));
    bodiesRoot->setData(0, kRoleGroup, QStringLiteral("bodies"));
    for (const auto& body : bodies) {
        QString label = QString::fromStdString(body.id);
        const auto owner = std::find_if(features.begin(), features.end(), [&](const auto& f) {
            return f.type >= FeatureType::GearPair && !f.outputBodyId.empty() &&
                   (body.id == f.outputBodyId || body.id.rfind(f.outputBodyId + ".", 0) == 0);
        });
        if (owner != features.end() && body.name != owner->name) { // A standard part has a name of its own.
            label = tr("%1 (%2)").arg(label, QString::fromStdString(body.name));
        }
        if (const auto placed = document::ComponentOfBody(features, body.id); placed.pattern) {
            label = tr("%1, copy %2 in %3")
                       .arg(QString::fromStdString(placed.component->name),
                            QString::fromStdString(body.id.substr(body.id.find_last_not_of("0123456789") + 1)),
                            QString::fromStdString(placed.pattern->name));
        }
        if (const auto own = bodyMaterials.find(body.id); own != bodyMaterials.end()) {
            label = tr("%1: %2").arg(label, QString::fromStdString(own->second));
        }
        auto* item = add(bodiesRoot, label, QStringLiteral("part"));
        item->setData(0, kRoleBodyId, QString::fromStdString(body.id));
        item->setToolTip(0, tr("%1 faces, %2 edges").arg(body.faceCount).arg(body.edgeCount));
        MarkHiddenBody(item);
    }

    if (const auto table = session_.Configurations(); !table.rows.empty()) {
        auto* group = add(root, tr("Configurations: %1").arg(QString::fromStdString(table.active)), QStringLiteral("configurations"));
        group->setData(0, kRoleGroup, QStringLiteral("configurations"));
        for (const auto& row : table.rows) {
            auto* item = add(group, QString::fromStdString(row.name), QStringLiteral("part"));
            item->setData(0, kRoleConfiguration, QString::fromStdString(row.name));
            item->setToolTip(0, tr("Double-click to show this one"));
            if (row.name == table.active) {
                QFont bold = modelBrowser_->font();
                bold.setBold(true);
                item->setFont(0, bold);
            }
        }
    }

    if (const auto rows = AnnotationRows(); !rows.empty()) {
        auto* group = add(root, tr("Annotations (%1)").arg(rows.size()), QStringLiteral("annotations"));
        group->setData(0, kRoleGroup, QStringLiteral("annotations"));
        for (const auto& row : rows) {
            auto* item = add(group, row.text.isEmpty() ? row.kind : tr("%1: %2").arg(row.kind, row.text), row.icon);
            item->setData(0, kRoleAnnotation, row.id);
            item->setToolTip(0, tr("Double-click to edit"));
            if (row.lost) {
                item->setIcon(0, WithWarning(item->icon(0)));
                item->setForeground(0, CurrentTheme().error);
                item->setToolTip(0, tr("The face or edge that this is about is gone. Double-click to pick another one."));
            } else if (row.hidden) {
                item->setForeground(0, CurrentTheme().faintText);
                item->setToolTip(0, tr("Hidden. Right-click to show it again."));
            }
        }
    }

    if (presentation_) {
        finish(); // The steps belong to the file of the model.
        return;
    }
    auto* origin = add(root, tr("Origin"), QStringLiteral("origin"));
    origin->setData(0, kRoleGroup, QStringLiteral("origin"));
    const auto datums = document::ListDatums(session_);
    if (std::none_of(datums.begin(), datums.end(), [this](const auto& d) { return d.id == selectedDatum_; })) {
        selectedDatum_.clear();
    }
    const auto asDatum = [](QTreeWidgetItem* item, const std::string& id, bool shown) {
        item->setData(0, kRoleDatum, QString::fromStdString(id));
        if (!shown) {
            item->setForeground(0, CurrentTheme().faintText);
            item->setToolTip(0, tr("Hidden. Right-click to show it."));
        }
    };
    const std::map<std::string, std::pair<QString, const char*>> originRows{
        {"origin/yz", {tr("YZ Plane"), "plane-yz"}}, {"origin/xz", {tr("XZ Plane"), "plane-xz"}},
        {"origin/xy", {tr("XY Plane"), "plane-xy"}}, {"origin/x", {tr("X Axis"), "work-axis"}},
        {"origin/y", {tr("Y Axis"), "work-axis"}},   {"origin/z", {tr("Z Axis"), "work-axis"}},
        {"origin/center", {tr("Center Point"), "work-point"}}};
    for (const auto& datum : datums) {
        if (const auto row = originRows.find(datum.id); row != originRows.end()) {
            asDatum(add(origin, row->second.first, QString::fromLatin1(row->second.second)), datum.id, datum.shown);
        }
    }

    // A sketch moves below the first feature made from it.
    std::map<std::string, std::string> consumedBy;
    for (const auto& f : features) {
        if (f.type == FeatureType::Sketch) {
            continue;
        }
        std::vector<std::string> used = f.referenceFeatureIds;
        used.push_back(f.referenceFeatureId);
        for (const auto& id : used) {
            const auto sketch = std::find_if(features.begin(), features.end(), [&](const auto& s) { return s.id == id; });
            if (sketch != features.end() && sketch->type == FeatureType::Sketch) {
                consumedBy.emplace(id, f.id);
            }
        }
    }
    const auto motion = isAssembly ? session_.GetAssemblyState() : document::AssemblyState{};
    const auto addFeature = [&](QTreeWidgetItem* parent, const document::FeatureNode& f) {
        auto* item = add(parent, QString::fromStdString(f.name.empty() ? f.id : f.name), IconOf(f));
        item->setData(0, kRoleFeatureId, QString::fromStdString(f.id));
        dragging(item, true)->setFlags(item->flags() | Qt::ItemIsEditable);
        item->setToolTip(0, f.type == FeatureType::Component
                                ? (f.component && generators::IsLibraryKey(f.componentFile)
                                       ? tr("%1\n%2\nDouble-click to change its size or place")
                                             .arg(QString::fromStdString(f.component->name), FreedomText(f, motion))
                                       : tr("%1\n%2\nDouble-click to change its place")
                                             .arg(f.componentConfiguration.empty()
                                                      ? QString::fromStdString(f.componentFile)
                                                      : tr("%1, version %2").arg(QString::fromStdString(f.componentFile),
                                                                                 QString::fromStdString(f.componentConfiguration)),
                                                  FreedomText(f, motion)))
                            : document::IsDerived(f)
                                ? tr("From %1\nRight-click to open that file").arg(QString::fromStdString(f.componentFile))
                                : tr("Double-click to edit, drag to move in the history"));
        if (document::IsWorkFeature(f.type)) {
            const auto datum = std::find_if(datums.begin(), datums.end(), [&](const auto& d) { return d.id == f.id; });
            if (datum != datums.end()) {
                asDatum(item, f.id, datum->shown);
            }
        }
        if (!f.error.empty()) {
            item->setIcon(0, WithWarning(item->icon(0)));
            item->setForeground(0, CurrentTheme().error);
            item->setToolTip(0, tr("This feature no longer works: %1").arg(QString::fromStdString(f.error)));
        }
        if (f.rolledBack) {
            item->setForeground(0, CurrentTheme().faintText);
            item->setToolTip(0, tr("Not active, because it lies after the end of the part"));
        }
        if (f.suppressed) {
            item->setToolTip(0, tr("Suppressed. Right-click to bring it back."));
            QFont font = modelBrowser_->font();
            font.setStrikeOut(true);
            item->setFont(0, font);
            item->setForeground(0, CurrentTheme().faintText);
        }
        return item;
    };
    bool markerShown = false;
    const auto addMarker = [&]() {
        auto* marker = dragging(add(root, tr("End of Part"), QStringLiteral("end-of-part")), true);
        marker->setData(0, kRoleEndOfPart, true);
        marker->setForeground(0, CurrentTheme().error);
        marker->setToolTip(0, tr("Drag it up to roll the model back"));
        markerShown = true;
    };
    for (const auto& f : features) {
        if (f.rolledBack && !markerShown) {
            addMarker();
        }
        if (consumedBy.contains(f.id)) {
            continue;
        }
        auto* item = addFeature(root, f);
        for (const auto& sketch : features) {
            if (const auto user = consumedBy.find(sketch.id); user != consumedBy.end() && user->second == f.id) {
                addFeature(item, sketch);
            }
        }
    }
    if (!markerShown) {
        addMarker();
    }
#ifdef SPARK3D_HAS_SIMULATION
    simulation_->AddToBrowser(root, add);
    simulation_->ModelChanged();
#endif
#ifdef SPARK3D_HAS_AIRCRAFT
    aircraft_->ModelChanged();
#endif

    finish();
}

void DesktopWorkspace::MarkHiddenBody(QTreeWidgetItem* item) const {
    const QString body = item->data(0, kRoleBodyId).toString();
    if (body.isEmpty()) {
        return;
    }
    const bool isHidden = hiddenBodies_.contains(body.toStdString());
    item->setData(0, Qt::ForegroundRole, isHidden ? QVariant(QBrush(CurrentTheme().faintText)) : QVariant());
    item->setIcon(0, MakeCadIcon(isHidden ? QStringLiteral("hide") : QStringLiteral("part"), 16));
}

void DesktopWorkspace::OnBrowserItemClicked(QTreeWidgetItem* item, int) {
    if (const int annotation = item ? item->data(0, kRoleAnnotation).toInt() : 0; annotation != 0) {
        if (!ParameterDialog::Current()) {
            SelectAnnotation(annotation);
        }
        return;
    }
    const QString body = item ? item->data(0, kRoleBodyId).toString() : QString();
    if (!body.isEmpty()) {
        viewport::SelectionInfo sel;
        sel.kind = viewport::SelectionKind::Body;
        sel.bodyId = body.toStdString();
        sel.label = sel.bodyId;
        Select(sel);
    } else if (const QString datum = item ? item->data(0, kRoleDatum).toString() : QString();
               !datum.isEmpty() && !ParameterDialog::Current()) {
        SelectDatum(datum.toStdString());
    }
}

void DesktopWorkspace::MarkFeature(const std::string& id) {
    selectedFeature_ = id;
    const QSignalBlocker quiet(modelBrowser_);
    for (QTreeWidgetItemIterator it(modelBrowser_); *it; ++it) {
        if (!id.empty() && (*it)->data(0, kRoleFeatureId).toString().toStdString() == id) {
            modelBrowser_->setCurrentItem(*it);
            emit StatusMessage((*it)->text(0));
            return;
        }
    }
}

void DesktopWorkspace::MarkInBrowser(const std::string& datum) {
    const QSignalBlocker quiet(modelBrowser_);
    for (QTreeWidgetItemIterator it(modelBrowser_); *it; ++it) {
        if ((*it)->data(0, kRoleDatum).toString().toStdString() == datum) {
            modelBrowser_->setCurrentItem(*it);
            emit StatusMessage((*it)->text(0));
            return;
        }
    }
}

void DesktopWorkspace::ShowBrowserMenu(const QPoint& at) {
    const auto* item = modelBrowser_->itemAt(at);
#ifdef SPARK3D_HAS_SIMULATION
    if (simulation_->ShowBrowserMenu(item, modelBrowser_->viewport()->mapToGlobal(at))) {
        return;
    }
#endif
    const QString feature = item ? item->data(0, kRoleFeatureId).toString() : QString();
    const std::string datum = item ? item->data(0, kRoleDatum).toString().toStdString() : std::string();
    const auto run = [this](auto command) {
        return [this, command]() { ParameterDialog::RunCommand(this, command); };
    };
    QMenu menu(modelBrowser_);
    if (!datum.empty()) {
        const auto datums = document::ListDatums(session_);
        const auto each = std::find_if(datums.begin(), datums.end(), [&](const auto& d) { return d.id == datum; });
        if (each != datums.end() && each->kind == document::DatumKind::Plane) {
            menu.addAction(tr("New Sketch"), this, run([this, datum]() {
                               SelectDatum(datum);
                               OnStartFaceSketch();
                           }));
        }
        auto* visible = menu.addAction(tr("Visibility"), this,
                                       run([this, datum]() { ShowDatums({datum}, !document::IsDatumShown(session_, datum)); }));
        visible->setCheckable(true);
        visible->setChecked(document::IsDatumShown(session_, datum));
        menu.addSeparator();
    } else if (item && item->data(0, kRoleGroup).toString() == QLatin1String("origin")) {
        std::vector<std::string> planes;
        std::vector<std::string> all;
        for (int i = 0; i < item->childCount(); ++i) {
            all.push_back(item->child(i)->data(0, kRoleDatum).toString().toStdString());
            if (document::OriginPlaneOf(all.back()) >= 0) {
                planes.push_back(all.back());
            }
        }
        menu.addAction(tr("Show Planes"), this, run([this, planes]() { ShowDatums(planes, true); }));
        menu.addAction(tr("Hide Planes"), this, run([this, planes]() { ShowDatums(planes, false); }));
        menu.addAction(tr("Show All"), this, run([this, all]() { ShowDatums(all, true); }));
        menu.addAction(tr("Hide All"), this, run([this, all]() { ShowDatums(all, false); }));
        menu.addSeparator();
    }
    if (const auto f = session_.GetFeature(feature.toStdString())) {
        const bool isSketch = f->type == FeatureType::Sketch && !document::IsDerived(*f);
        menu.addAction(isSketch ? tr("Edit Sketch") : tr("Edit Feature"), this, [this, feature]() { EditFeature(feature); });
        if (f->type == FeatureType::Component) {
            menu.addAction(tr("Edit in Place"), this, run([this]() { OnEditInPlace(); }));
            menu.addAction(tr("Open Part"), this, run([this]() { OnOpenPart(); }));
            menu.addAction(tr("Replace Part..."), this, run([this]() { OnReplaceComponent(); }));
        } else if (document::IsDerived(*f)) {
            menu.addAction(tr("Open Part"), this, run([this]() { OnOpenPart(); }));
        }
        menu.addAction(tr("Rename"), this, [this, item]() { modelBrowser_->editItem(const_cast<QTreeWidgetItem*>(item)); });
        menu.addSeparator();
        auto* suppress = menu.addAction(tr("Suppress Feature"), this,
                                        run([this, feature]() { ToggleSuppressed(feature); }));
        suppress->setCheckable(true);
        suppress->setChecked(f->suppressed);
        menu.addAction(tr("Delete"), QKeySequence(Qt::Key_Delete), this,
                       run([this, feature]() { DeleteFeature(feature); }));
        menu.addSeparator();
        const auto features = session_.ListFeatures();
        const auto here = std::find_if(features.begin(), features.end(), [&](const auto& other) { return other.id == f->id; });
        const QString next = here + 1 == features.end() ? QString() : QString::fromStdString((here + 1)->id);
        menu.addAction(tr("Move End of Part Here"), this, run([this, next]() { MoveInHistory({}, next); }));
        menu.addSeparator();
    } else if (item && item->data(0, kRoleEndOfPart).toBool()) {
        menu.addAction(tr("Move to the End"), this, run([this]() { MoveInHistory({}, {}); }));
        menu.addSeparator();
    } else if (item && item->data(0, kRoleConfiguration).isValid()) {
        const QString row = item->data(0, kRoleConfiguration).toString();
        menu.addAction(tr("Show in the Model"), this, run([this, row]() { ActivateConfiguration(row); }));
        menu.addAction(tr("Edit Table..."), this, run([this]() { OnShowConfigurations(); }));
        menu.addSeparator();
    } else if (const int view = item ? item->data(0, kRoleView).toInt() : 0; view != 0) {
        menu.addAction(tr("Show This View"), this, run([this, view]() { ShowView(view, true); }));
        menu.addAction(tr("Rename"), this, [this, item]() { modelBrowser_->editItem(const_cast<QTreeWidgetItem*>(item)); });
        menu.addAction(tr("Delete"), QKeySequence(Qt::Key_Delete), this, run([this, view]() { DeleteView(view); }));
        menu.addSeparator();
    } else if (const int annotation = item ? item->data(0, kRoleAnnotation).toInt() : 0; annotation != 0) {
        const auto rows = AnnotationRows();
        const bool isHidden = std::any_of(rows.begin(), rows.end(), [&](const auto& row) { return row.id == annotation && row.hidden; });
        menu.addAction(tr("Edit Annotation"), this, [this, annotation]() { OnAnnotationActivated(annotation); });
        menu.addAction(isHidden ? tr("Show") : tr("Hide"), this, run([this, annotation, isHidden]() { HideAnnotation(annotation, !isHidden); }));
        menu.addAction(tr("Delete"), QKeySequence(Qt::Key_Delete), this, run([this, annotation]() { DeleteAnnotation(annotation); }));
        menu.addSeparator();
    } else if (const std::string body = item ? item->data(0, kRoleBodyId).toString().toStdString() : std::string(); !body.empty()) {
        // The row under the pointer, or all selected bodies when it is one of them.
        auto bodies = SelectedBodies();
        if (std::find(bodies.begin(), bodies.end(), body) == bodies.end()) {
            bodies = {body};
        }
        if (hiddenBodies_.contains(body)) {
            menu.addAction(tr("Show"), this, [this, body]() { ShowBody(body); });
        } else {
            menu.addAction(tr("Hide"), this, [this, bodies]() { HideBodies(bodies); });
        }
        menu.addAction(tr("Isolate"), this, [this, bodies]() { IsolateBodies(bodies); });
        auto* all = menu.addAction(tr("Show All"), this, [this]() { ExecuteRegistryCommand(QStringLiteral("view.show_all")); });
        all->setEnabled(!hiddenBodies_.empty());
        menu.addSeparator();
    }
    menu.addAction(tr("Zoom All"), this, [this]() { ExecuteRegistryCommand(QStringLiteral("view.fit_all")); });
    menu.addAction(tr("Check the Model"), this, &DesktopWorkspace::OnValidate);
    menu.exec(modelBrowser_->viewport()->mapToGlobal(at));
}

void DesktopWorkspace::DropInBrowser(const QPoint& at) {
    const auto* dragged = modelBrowser_->currentItem();
    auto* target = modelBrowser_->itemAt(at);
    if (!dragged || dragged == target) {
        return;
    }
    const QString feature = dragged->data(0, kRoleFeatureId).toString();
    if (feature.isEmpty() && !dragged->data(0, kRoleEndOfPart).toBool()) {
        return;
    }
    QString before; // The end of the history
    if (target) {
        if (!target->data(0, kRoleFeatureId).isValid() && !target->data(0, kRoleEndOfPart).toBool()) {
            return; // Not a place in the history
        }
        // The lower half of a row means after it.
        if (at.y() > modelBrowser_->visualItemRect(target).center().y()) {
            target = target->parent() ? target->parent()->child(target->parent()->indexOfChild(target) + 1) : nullptr;
        }
        if (target && target->data(0, kRoleEndOfPart).toBool()) {
            const auto* root = target->parent();
            target = root->child(root->indexOfChild(target) + 1);
        }
        before = target ? target->data(0, kRoleFeatureId).toString() : QString();
    }
    if (before == feature && !feature.isEmpty()) {
        return;
    }
    // The tree must not be rebuilt while it handles the drop.
    QMetaObject::invokeMethod(this, [this, feature, before]() {
        ParameterDialog::RunCommand(this, [this, feature, before]() { MoveInHistory(feature, before); });
    }, Qt::QueuedConnection);
}

QString DesktopWorkspace::FocusedFeature() const {
    const auto* item = modelBrowser_->hasFocus() ? modelBrowser_->currentItem() : nullptr;
    return item ? item->data(0, kRoleFeatureId).toString() : QString::fromStdString(selectedFeature_);
}

int DesktopWorkspace::FocusedView() const {
    const auto* item = modelBrowser_->hasFocus() ? modelBrowser_->currentItem() : nullptr;
    return item ? item->data(0, kRoleView).toInt() : 0;
}

int DesktopWorkspace::FocusedAnnotation() const {
    const auto* item = modelBrowser_->hasFocus() ? modelBrowser_->currentItem() : nullptr;
    return item ? item->data(0, kRoleAnnotation).toInt() : selectedAnnotation_;
}

} // namespace spark3d::ui::desktop
