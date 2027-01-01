#include "spark3d/ui/desktop/desktop_workspace.hpp"

#ifdef SPARK3D_HAS_AIRCRAFT
#include "aircraft.hpp"
#endif
#include "browser_rows.hpp"
#include "building_controller.hpp"
#include "parameter_dialog.hpp"
#ifdef SPARK3D_HAS_SIMULATION
#include "simulation.hpp"
#endif
#include "rocket_panel.hpp"
#include "spark3d/document/point_clouds.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"
#include "theme.hpp"

#include <QDockWidget>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QTabBar>
#include <QToolButton>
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
    case FeatureType::EditFaces:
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
    case FeatureType::PatternFollow: return QStringLiteral("pattern-follow");
    case FeatureType::PatternRectangular: return QStringLiteral("pattern-rect");
    case FeatureType::PatternCircular: return QStringLiteral("pattern-circ");
    case FeatureType::Mirror: return QStringLiteral("mirror");
    case FeatureType::CombineBodies: return QStringLiteral("union");
    case FeatureType::SplitBody: return QStringLiteral("split-body");
    case FeatureType::SplitFace: return QStringLiteral("split-face");
    case FeatureType::AlignBody: return QStringLiteral("align");
    case FeatureType::Boss: return QStringLiteral("boss");
    case FeatureType::SnapFit: return QStringLiteral("snap-fit");
    case FeatureType::Lip: return QStringLiteral("lip");
    case FeatureType::Rest: return QStringLiteral("rest");
    case FeatureType::Teardrop: return QStringLiteral("teardrop");
    case FeatureType::Lightening: return QStringLiteral("lightening");
    case FeatureType::Knurl: return QStringLiteral("knurl");
    case FeatureType::EdgeJoint: return QStringLiteral("edge-joint");
    case FeatureType::BodyJoint: return QStringLiteral("body-joint");
    case FeatureType::TwistLock: return QStringLiteral("twist-lock");
    case FeatureType::BoltPocket: return QStringLiteral("bolt-pocket");
    case FeatureType::PrintHinge: return QStringLiteral("print-hinge");
    case FeatureType::SplitForBed: return QStringLiteral("split-for-bed");
    case FeatureType::FitCoupon: return QStringLiteral("fit-coupon");
    case FeatureType::Weld: return QStringLiteral("weld");
    case FeatureType::GlueJoint: return QStringLiteral("glue-joint");
    case FeatureType::CompositeLayup: return QStringLiteral("composite-layup");
    case FeatureType::MoldedPart: return QStringLiteral("molded-part");
    case FeatureType::MoldedElement: return QStringLiteral("molded-element");
    case FeatureType::Slot: return QStringLiteral("cut-slot");
    case FeatureType::Grill: return QStringLiteral("grill");
    case FeatureType::RuleFillet: return QStringLiteral("rule-fillet");
    case FeatureType::Sculpt: return QStringLiteral("sculpt");
    case FeatureType::CopyObject: return QStringLiteral("copy-object");
    case FeatureType::BendPart: return QStringLiteral("bend-part");
    case FeatureType::Unwrap: return QStringLiteral("unwrap");
    case FeatureType::Mark: return QStringLiteral("mark");
    case FeatureType::Finish: return QStringLiteral("finish");
    case FeatureType::Decal: return QStringLiteral("decal");
    case FeatureType::MeshEdit: return QString::fromLatin1(document::IconOfMeshEdit(feature));
    case FeatureType::Sketch3D: return QString::fromLatin1(document::IconOfSpaceSketch(feature));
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
    case FeatureType::BlendSurface: return QStringLiteral("blend-surface");
    case FeatureType::MatchSurface: return QStringLiteral("match-surface");
    case FeatureType::ExtendEdges:
    case FeatureType::ExtendSurface: return QStringLiteral("extend-surface");
    case FeatureType::TrimSurface: return QStringLiteral("trim-surface");
    case FeatureType::ControlPoints: return QStringLiteral("control-points");
    case FeatureType::HealSurfaces: return QStringLiteral("heal-surfaces");
    case FeatureType::StitchSurfaces: return QStringLiteral("stitch");
    case FeatureType::Untrim: return QStringLiteral("untrim");
    case FeatureType::Unstitch: return QStringLiteral("unstitch");
    case FeatureType::ReverseNormal: return QStringLiteral("reverse-normal");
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
    case FeatureType::BeltDrive: return QStringLiteral("belt-drive");
    case FeatureType::Track: return QStringLiteral("track");
    case FeatureType::Cam: return QStringLiteral("cam");
    case FeatureType::SplineCut: return QStringLiteral("spline-shaft");
    case FeatureType::ORing: return QStringLiteral("o-ring");
    case FeatureType::CutParts: return QStringLiteral("cut-parts");
    case FeatureType::Lattice: return QStringLiteral("lattice");
    case FeatureType::FacePattern: return QStringLiteral("face-pattern");
    case FeatureType::ConnectFaces: return QStringLiteral("connect-faces");
    case FeatureType::FittedSurface: return QStringLiteral("scan-surfaces");
    case FeatureType::ScanSolid: return QStringLiteral("scan-solid");
    case FeatureType::FreeSurface: return QStringLiteral("scan-freeform");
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
        switch (static_cast<document::ConstraintKind>(value)) {
        case document::ConstraintKind::Flush: return QStringLiteral("relation-flush");
        case document::ConstraintKind::Angle: return QStringLiteral("relation-angle");
        case document::ConstraintKind::Tangent: return QStringLiteral("relation-tangent");
        case document::ConstraintKind::Insert: return QStringLiteral("relation-insert");
        case document::ConstraintKind::Symmetry: return QStringLiteral("relation-symmetry");
        case document::ConstraintKind::Mate: return QStringLiteral("constrain");
        default: return QStringLiteral("joint");
        }
    }
    case FeatureType::RocketNose:
        return feature.toolBodyId.empty() ? QStringLiteral("nose-cone") : QStringLiteral("side-boosters");
    case FeatureType::RocketTube: return QStringLiteral("body-tube");
    case FeatureType::RocketTransition: return QStringLiteral("rocket-transition");
    case FeatureType::RocketFins: return QStringLiteral("rocket-fins");
    case FeatureType::RocketMotorMount: return QStringLiteral("motor-mount");
    case FeatureType::RocketLug: {
        const auto kind = feature.parameters.find(document::param::kKind);
        const bool buttons = kind != feature.parameters.end() && kind->second == static_cast<double>(document::RocketGuideKind::Buttons);
        return buttons ? QStringLiteral("rail-buttons") : QStringLiteral("launch-lug");
    }
    case FeatureType::RocketLoad: return QStringLiteral("parachute");
    case FeatureType::Derive:
    case FeatureType::DerivedParameters: return QStringLiteral("derive");
    case FeatureType::JointOrigin: return QStringLiteral("joint-origin");
    case FeatureType::Component:
        if (const auto item = generators::ReadLibraryKey(feature.componentFile)) {
            const auto* family = generators::FindLibraryFamily(item->family);
            const auto group = family ? family->group : generators::LibraryGroup::Bolts;
            switch (group) {
            case generators::LibraryGroup::Steel:
            case generators::LibraryGroup::Extrusions:
            case generators::LibraryGroup::Lumber: return QStringLiteral("frame");
            case generators::LibraryGroup::Bearings:
            case generators::LibraryGroup::LinearMotion: return QStringLiteral("bearing");
            case generators::LibraryGroup::HobbyMotors:
            case generators::LibraryGroup::HobbyServos:
            case generators::LibraryGroup::HobbyPower:
            case generators::LibraryGroup::HobbyAirframe:
            case generators::LibraryGroup::HobbyElectronics: return QStringLiteral("part");
            default: return QStringLiteral("fastener");
            }
        }
        return feature.component && !feature.component->children.empty() ? QStringLiteral("assembly") : QStringLiteral("part");
    }
    return QStringLiteral("part");
}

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
    auto* top = new QHBoxLayout();
    top->setSpacing(2);
    top->addWidget(search);
    top->addWidget(MakeBrowserFilter(pane));
    column->addLayout(top);
    // As in Autodesk Inventor: an assembly by its parts and relationships, or by the steps it was made in.
    browserMode_ = new QTabBar(pane);
    browserMode_->setObjectName(QStringLiteral("browserMode"));
    browserMode_->setDrawBase(false);
    browserMode_->setExpanding(false);
    browserMode_->addTab(tr("Assembly"));
    browserMode_->addTab(tr("Modeling"));
    browserMode_->setTabToolTip(0, tr("The parts, and below each one what holds it in place"));
    browserMode_->setTabToolTip(1, tr("Every step in the order in which it was made"));
    browserMode_->hide();
    connect(browserMode_, &QTabBar::currentChanged, this, [this]() { RefreshBrowser(); });
    column->addWidget(browserMode_);

    modelBrowser_ = new QTreeWidget(pane);
    modelBrowser_->setObjectName(QStringLiteral("modelBrowser"));
    modelBrowser_->setMinimumWidth(220);
    modelBrowser_->setHeaderHidden(true);
    modelBrowser_->setSelectionMode(QAbstractItemView::ExtendedSelection);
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
        } else if (const auto cloud = PointCloudOf(item)) {
            QMetaObject::invokeMethod(this, [this, link = *cloud]() {
                ParameterDialog::RunCommand(this, [this, link]() { EditPointCloud(link, false); });
            }, Qt::QueuedConnection);
        } else if (const int view = item->data(0, kRoleView).toInt(); view != 0) {
            // The tree must not be rebuilt while it handles the click.
            QMetaObject::invokeMethod(this, [this, view]() {
                ParameterDialog::RunCommand(this, [this, view]() { ShowView(view, true); });
            }, Qt::QueuedConnection);
        } else if (item->data(0, kRoleDesignView).isValid() || item->data(0, kRolePosition).isValid()) {
            const bool isView = item->data(0, kRoleDesignView).isValid();
            const int id = item->data(0, isView ? kRoleDesignView : kRolePosition).toInt();
            QMetaObject::invokeMethod(this, [this, isView, id]() {
                ParameterDialog::RunCommand(this, [this, isView, id]() { isView ? ActivateDesignView(id) : ActivatePosition(id); });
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
        if (const int folder = item->data(0, kRoleFolder).toInt(); folder != 0) {
            QMetaObject::invokeMethod(this, [this, folder, name = item->text(0).trimmed()]() { RenameFolder(folder, name); }, Qt::QueuedConnection);
            return;
        }
        for (const int role : {kRoleDesignView, kRolePosition}) {
            if (item->data(0, role).isValid()) {
                QMetaObject::invokeMethod(this, [this, role, each = item->data(0, role).toInt(), name = item->text(0).trimmed()]() {
                    RenameRepresentation(role, each, name);
                }, Qt::QueuedConnection);
                return;
            }
        }
        const std::string id = item->data(0, kRoleFeatureId).toString().toStdString();
        if (const std::string body = item->data(0, kRoleBodyId).toString().toStdString(); id.empty() && !body.empty()) {
            QString name = item->text(0);
            if (const QString suffix = item->data(0, kRoleSuffix).toString(); !suffix.isEmpty() && name.endsWith(suffix)) {
                name.chop(suffix.size());
            }
            QMetaObject::invokeMethod(this, [this, body, name = name.trimmed()]() { RenameBody(body, name); }, Qt::QueuedConnection);
            return;
        }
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
    const int without = browserFilter_ & ~kRowProblem;
    const bool onlyProblems = (browserFilter_ & kRowProblem) != 0;
    const std::function<bool(QTreeWidgetItem*)> show = [&](QTreeWidgetItem* item) {
        const int traits = item->data(0, kRoleTraits).toInt();
        bool any = (text.isEmpty() || item->text(0).contains(text, Qt::CaseInsensitive)) && (!onlyProblems || (traits & kRowProblem) != 0);
        for (int i = 0; i < item->childCount(); ++i) {
            any = show(item->child(i)) || any;
        }
        any = any && (traits & without) == 0;
        item->setHidden(!any);
        if (any && (!text.isEmpty() || onlyProblems)) {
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
    } else {
        TakeDesignView();
    }
    UpdateDocumentTitle();
    RefreshDrawing();
    RefreshRender();
    if (exploded_.on || (viewport_ && viewport_->ShowsExplodedView())) {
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

    RefreshBrowser();
    ShowRelations();
    if (auto* building = BuildingController::Of(*this)) { // Null while the window is being built
        building->Refresh();
    }
#ifdef SPARK3D_HAS_SIMULATION
    if (!presentation_) {
        simulation_->ModelChanged();
    }
#endif
#ifdef SPARK3D_HAS_AIRCRAFT
    if (!presentation_) {
        aircraft_->ModelChanged();
    }
#endif
}

std::map<QString, bool> DesktopWorkspace::OpenRows() const {
    if (browserRows_) {
        return *browserRows_;
    }
    std::map<QString, bool> open{{QStringLiteral("root"), true}, {QStringLiteral("bodies"), true}, {QStringLiteral("views"), true}};
    for (QTreeWidgetItemIterator it(modelBrowser_); *it; ++it) {
        if (const QString group = (*it)->data(0, kRoleGroup).toString(); !group.isEmpty()) {
            open[group] = (*it)->isExpanded();
        }
    }
    return open;
}

void DesktopWorkspace::RefreshBrowser() {
    std::map<QString, bool> wasOpen = OpenRows();
    browserRows_.reset();
    // The same rows stay selected.
    const auto keyOf = [](const QTreeWidgetItem* item) {
        const QTreeWidgetItem* above = item->parent();
        return QStringList{item->data(0, kRoleFeatureId).toString(), item->data(0, kRoleBodyId).toString(), item->data(0, kRoleDatum).toString(),
                           item->data(0, kRoleFolder).toString(), above ? above->data(0, kRoleFeatureId).toString() : QString()};
    };
    std::vector<QStringList> wasSelected;
    for (const auto* item : modelBrowser_->selectedItems()) {
        wasSelected.push_back(keyOf(item));
    }
    const QStringList wasCurrent = modelBrowser_->currentItem() ? keyOf(modelBrowser_->currentItem()) : QStringList();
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
    const bool isAssembly = IsAssembly();
    const bool byParts = isAssembly && !presentation_ && browserMode_->currentIndex() == 0;
    browserMode_->setVisible(isAssembly && !presentation_ && !drawingShown_);
    const auto notes = document::ReadBrowserNotes(session_);
    const auto trait = [](QTreeWidgetItem* item, int more) {
        item->setData(0, kRoleTraits, item->data(0, kRoleTraits).toInt() | more);
    };
    root->setIcon(0, MakeCadIcon(presentation_ ? QStringLiteral("new-presentation") : isAssembly ? QStringLiteral("assembly") : QStringLiteral("part"), 16));
    root->setData(0, kRoleGroup, QStringLiteral("root"));
    const auto finish = [&]() {
        for (QTreeWidgetItemIterator it(modelBrowser_); *it; ++it) {
            if (const QString group = (*it)->data(0, kRoleGroup).toString(); !group.isEmpty()) {
                (*it)->setExpanded(wasOpen[group]);
            }
            const QStringList key = keyOf(*it);
            if (key.join(QString()).isEmpty()) {
                continue;
            }
            if (key == wasCurrent) {
                modelBrowser_->setCurrentItem(*it, 0, QItemSelectionModel::NoUpdate);
            }
            if (std::find(wasSelected.begin(), wasSelected.end(), key) != wasSelected.end()) {
                (*it)->setSelected(true);
            }
        }
        const auto* search = findChild<QLineEdit*>(QStringLiteral("browserSearch"));
        if (!search->text().isEmpty() || browserFilter_ != 0) {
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
    const auto addBody = [&](QTreeWidgetItem* parent, const document::BodySummary& body) {
        const auto placed = document::ComponentOfBody(features, body.id);
        const QString name = NameOfPart(body.id);
        QString label = name;
        const auto owner = std::find_if(features.begin(), features.end(), [&](const auto& f) {
            return f.type >= FeatureType::GearPair && f.type != FeatureType::Component && !f.outputBodyId.empty() &&
                   (body.id == f.outputBodyId || body.id.rfind(f.outputBodyId + ".", 0) == 0);
        });
        if (!placed.component && owner != features.end() && body.name != owner->name) { // A standard part has a name of its own.
            label = tr("%1 (%2)").arg(label, QString::fromStdString(body.name));
        }
        if (const auto own = bodyMaterials.find(body.id); own != bodyMaterials.end()) {
            label = tr("%1: %2").arg(label, QString::fromStdString(own->second));
        }
        auto* item = add(parent, label, QStringLiteral("part"));
        item->setData(0, kRoleBodyId, QString::fromStdString(body.id));
        item->setData(0, kRoleSuffix, label.mid(name.size()));
        if (!placed.component && !presentation_) {
            item->setFlags(item->flags() | Qt::ItemIsEditable);
        }
        item->setToolTip(0, tr("%1 faces, %2 edges").arg(body.faceCount).arg(body.edgeCount));
        MarkHiddenBody(item);
        return item;
    };
    const auto modeled = std::count_if(bodies.begin(), bodies.end(), [&](const auto& body) {
        return !document::ComponentOfBody(features, body.id).component;
    });
    if (!byParts || modeled > 0) {
        auto* bodiesRoot = add(root, tr("Solid Bodies (%1)").arg(byParts ? modeled : static_cast<std::ptrdiff_t>(bodies.size())),
                               QStringLiteral("solid-bodies"));
        bodiesRoot->setData(0, kRoleGroup, QStringLiteral("bodies"));
        for (const auto& body : bodies) {
            if (!byParts || !document::ComponentOfBody(features, body.id).component) {
                addBody(bodiesRoot, body);
            }
        }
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

    if (!presentation_) {
        AddRepresentationRows(root);
    }

    AddPointCloudRows(root);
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
    trait(origin, kRowOrigin);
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
        if (document::IsAnySketch(f.type)) {
            continue;
        }
        std::vector<std::string> used = f.referenceFeatureIds;
        used.push_back(f.referenceFeatureId);
        for (const auto& id : used) {
            const auto sketch = std::find_if(features.begin(), features.end(), [&](const auto& s) { return s.id == id; });
            if (sketch != features.end() && document::IsAnySketch(sketch->type)) {
                consumedBy.emplace(id, f.id);
            }
        }
    }
    const auto components = std::any_of(features.begin(), features.end(), [](const auto& f) { return f.type == FeatureType::Component; });
    const auto motion = components ? session_.GetAssemblyState() : document::AssemblyState{};
    const auto addFeature = [&](QTreeWidgetItem* parent, const document::FeatureNode& f) {
        auto* item = add(parent, QString::fromStdString(f.name.empty() ? f.id : f.name), IconOf(f));
        item->setData(0, kRoleFeatureId, QString::fromStdString(f.id));
        dragging(item, true)->setFlags(item->flags() | Qt::ItemIsEditable);
        if (document::IsAnySketch(f.type)) {
            trait(item, kRowSketch);
        } else if (document::IsWorkFeature(f.type)) {
            trait(item, kRowWorkFeature);
        }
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
        if (f.type == FeatureType::Component && !f.outputBodyId.empty()) {
            item->setData(0, kRoleBodyId, QString::fromStdString(f.outputBodyId));
            item->setData(0, kRoleIcon, IconOf(f));
            MarkHiddenBody(item);
        }
        if (document::IsAnySketch(f.type) && document::IsSketchShown(notes, features, f.id) != !document::IsSketchUsed(features, f.id)) {
            // Someone chose this. Otherwise a sketch hides once a feature uses it.
            item->setToolTip(0, document::IsSketchShown(notes, features, f.id) ? tr("Stays visible. Right-click to change it.")
                                                                              : tr("Hidden. Right-click to show it."));
        }
        if (!f.error.empty()) {
            trait(item, kRowProblem);
            item->setIcon(0, WithWarning(item->icon(0)));
            item->setForeground(0, CurrentTheme().error);
            item->setToolTip(0, tr("This feature no longer works: %1").arg(QString::fromStdString(f.error)));
        }
        if (f.rolledBack) {
            item->setForeground(0, CurrentTheme().faintText);
            item->setToolTip(0, tr("Not active, because it lies after the end of the part"));
        }
        if (f.notLoaded) {
            trait(item, kRowSuppressed);
            item->setToolTip(0, tr("Not loaded, to keep a large assembly fast. Right-click to load it."));
            item->setForeground(0, CurrentTheme().faintText);
        } else if (f.suppressed) {
            trait(item, kRowSuppressed);
            item->setToolTip(0, tr("Suppressed. Right-click to bring it back."));
            QFont font = modelBrowser_->font();
            font.setStrikeOut(true);
            item->setFont(0, font);
            item->setForeground(0, CurrentTheme().faintText);
        }
        return item;
    };
    const auto isRelation = [](const document::FeatureNode& f) { return f.type == FeatureType::Constraint; };
    /// The parts that a relationship is about.
    const auto partsOf = [](const document::FeatureNode& f) {
        std::vector<std::string> parts = f.toolBodyIds;
        parts.push_back(f.targetBodyId);
        parts.push_back(f.toolBodyId);
        std::erase(parts, std::string());
        std::sort(parts.begin(), parts.end());
        parts.erase(std::unique(parts.begin(), parts.end()), parts.end());
        return parts;
    };
    if (byParts) {
        const auto count = std::count_if(features.begin(), features.end(), isRelation);
        if (count > 0) {
            auto* group = add(root, tr("Relationships (%1)").arg(count), QStringLiteral("constrain"));
            group->setData(0, kRoleGroup, QStringLiteral("relationships"));
            for (const auto& f : features) {
                if (isRelation(f)) {
                    auto* row = dragging(addFeature(group, f), false);
                    if (!f.error.empty()) {
                        group->setIcon(0, WithWarning(MakeCadIcon(QStringLiteral("constrain"), 16)));
                        row->setToolTip(0, tr("This relationship no longer holds: %1\nDouble-click to pick its faces again.").arg(QString::fromStdString(f.error)));
                    }
                }
            }
        }
    }
    const std::function<void(QTreeWidgetItem*, const document::ComponentPart&)> addChildren =
        [&](QTreeWidgetItem* parent, const document::ComponentPart& part) {
            for (const auto& child : part.children) {
                const bool isGroup = child.part && !child.part->children.empty();
                auto* row = add(parent, QString::fromStdString(child.name), isGroup ? QStringLiteral("assembly") : QStringLiteral("part"));
                row->setToolTip(0, tr("A part of %1. Open that file to change it.").arg(QString::fromStdString(part.name)));
                if (child.part) {
                    addChildren(row, *child.part);
                }
            }
        };
    /// What belongs below a part of the assembly: its own parts, and what holds it in place.
    const auto addBelowPart = [&](QTreeWidgetItem* item, const document::FeatureNode& f) {
        item->setData(0, kRoleGroup, QStringLiteral("part/") + QString::fromStdString(f.id));
        if (f.component) {
            // Constraints and joints hold on to these too.
            auto* own = add(item, tr("Origin"), QStringLiteral("origin"));
            own->setData(0, kRoleGroup, QStringLiteral("partOrigin/") + QString::fromStdString(f.id));
            const auto addDatum = [&](const QString& name, const QString& icon, const std::string& id) {
                auto* row = add(own, name, icon);
                row->setData(0, kRolePartDatum, QString::fromStdString(document::PartDatumId(f.outputBodyId, id)));
                row->setToolTip(0, tr("Click it while Constrain, Joint or Assemble asks for a place"));
            };
            for (const auto& datum : datums) {
                if (const auto row = originRows.find(datum.id); row != originRows.end()) {
                    addDatum(row->second.first, QString::fromLatin1(row->second.second), datum.id);
                }
            }
            for (const auto& each : f.component->workFeatures) {
                addDatum(QString::fromStdString(each.name),
                         each.kind == document::DatumKind::Plane  ? QStringLiteral("work-plane")
                         : each.kind == document::DatumKind::Axis ? QStringLiteral("work-axis")
                                                                  : QStringLiteral("work-point"),
                         each.id);
            }
            addChildren(item, *f.component);
        }
        for (const auto& relation : features) {
            const auto parts = isRelation(relation) ? partsOf(relation) : std::vector<std::string>();
            if (std::find(parts.begin(), parts.end(), f.outputBodyId) == parts.end()) {
                continue;
            }
            auto* row = dragging(addFeature(item, relation), false);
            row->setFlags(row->flags() & ~Qt::ItemIsEditable); // It is renamed where all of them are.
            QStringList others;
            for (const auto& part : parts) {
                if (part != f.outputBodyId) {
                    others << NameOfPart(part);
                }
            }
            if (!others.isEmpty()) {
                row->setText(0, tr("%1 (%2)").arg(row->text(0), others.join(QStringLiteral(", "))));
            }
            if (!relation.error.empty()) {
                item->setIcon(0, WithWarning(MakeCadIcon(IconOf(f), 16)));
                item->setToolTip(0, tr("%1 no longer holds: %2").arg(QString::fromStdString(relation.name), QString::fromStdString(relation.error)));
            }
        }
    };

    bool markerShown = false;
    const auto addMarker = [&]() {
        auto* marker = dragging(add(root, tr("End of Part"), QStringLiteral("end-of-part")), true);
        marker->setData(0, kRoleEndOfPart, true);
        marker->setForeground(0, CurrentTheme().error);
        marker->setToolTip(0, tr("Drag it up to roll the model back"));
        markerShown = true;
    };
    std::map<int, QTreeWidgetItem*> folders;
    for (const auto& f : features) {
        if (f.rolledBack && !markerShown) {
            addMarker();
        }
        if (byParts && isRelation(f)) {
            continue;
        }
        if (consumedBy.contains(f.id) && !notes.sharedSketches.contains(f.id)) {
            continue;
        }
        QTreeWidgetItem* parent = root;
        if (const auto* folder = notes.FolderOf(f.id)) {
            auto& row = folders[folder->id]; // At the place of the first thing in it
            if (!row) {
                row = add(root, QString::fromStdString(folder->name), QStringLiteral("folder"));
                row->setData(0, kRoleFolder, folder->id);
                row->setData(0, kRoleGroup, QStringLiteral("folder/%1").arg(folder->id));
                row->setFlags(row->flags() | Qt::ItemIsEditable);
                row->setToolTip(0, tr("A folder. Drag rows onto it, or out of it."));
            }
            parent = row;
        }
        auto* item = addFeature(parent, f);
        for (const auto& sketch : features) {
            if (const auto user = consumedBy.find(sketch.id); user != consumedBy.end() && user->second == f.id) {
                addFeature(item, sketch);
                item->setData(0, kRoleGroup, QStringLiteral("feature/") + QString::fromStdString(f.id)); // Stays open
            }
        }
        if (!byParts) {
            continue;
        }
        if (f.type == FeatureType::Component) {
            addBelowPart(item, f);
        } else {
            for (const auto& body : bodies) { // The copies of a pattern
                if (const auto placed = document::ComponentOfBody(features, body.id); placed.pattern && placed.pattern->id == f.id) {
                    addBody(item, body);
                }
            }
        }
    }
    if (!markerShown && !byParts) {
        addMarker();
    }
#ifdef SPARK3D_HAS_SIMULATION
    simulation_->AddToBrowser(root, add);
#endif

    finish();
}

void DesktopWorkspace::MarkHiddenBody(QTreeWidgetItem* item) const {
    const QString body = item->data(0, kRoleBodyId).toString();
    if (body.isEmpty()) {
        return;
    }
    const bool isHidden = hiddenBodies_.contains(body.toStdString());
    const QString icon = item->data(0, kRoleIcon).toString();
    item->setData(0, Qt::ForegroundRole, isHidden ? QVariant(QBrush(CurrentTheme().faintText)) : QVariant());
    if (isHidden || (item->data(0, kRoleTraits).toInt() & (kRowProblem | kRowSuppressed)) == 0) {
        item->setIcon(0, MakeCadIcon(isHidden ? QStringLiteral("hide") : icon.isEmpty() ? QStringLiteral("part") : icon, 16));
    }
}

void DesktopWorkspace::OnBrowserItemClicked(QTreeWidgetItem* item, int) {
    if (const int annotation = item ? item->data(0, kRoleAnnotation).toInt() : 0; annotation != 0) {
        if (!ParameterDialog::Current()) {
            SelectAnnotation(annotation);
        }
        return;
    }
    if (const auto datum = item ? item->data(0, kRolePartDatum).toString() + item->data(0, kRoleDatum).toString() : QString();
        !datum.isEmpty() && TakeDatum(datum.toStdString())) {
        return;
    }
    const QString body = item ? item->data(0, kRoleBodyId).toString() : QString();
    if (!body.isEmpty()) {
        SelectBrowserBodies(*item);
    } else if (const QString datum = item ? item->data(0, kRoleDatum).toString() : QString();
               !datum.isEmpty() && !ParameterDialog::Current()) {
        SelectDatum(datum.toStdString());
    }
}

void DesktopWorkspace::SelectBrowserBodies(const QTreeWidgetItem& clicked) {
    std::vector<viewport::SelectionInfo> chosen;
    const auto add = [&chosen](const QTreeWidgetItem& row) {
        const std::string id = row.data(0, kRoleBodyId).toString().toStdString();
        if (!id.empty() && std::ranges::none_of(chosen, [&id](const auto& each) { return each.bodyId == id; })) {
            chosen.push_back({viewport::SelectionKind::Body, id, {}, -1, id});
        }
    };
    if (clicked.isSelected()) { // With Ctrl or Shift, there are more.
        for (const auto* row : modelBrowser_->selectedItems()) {
            add(*row);
        }
    }
    const bool several = chosen.size() > 1;
    if (!several) {
        chosen.clear();
        add(clicked);
    }
    const auto* panel = ParameterDialog::Current();
    const auto* field = panel ? panel->ActiveField() : nullptr;
    if (field && field->many && field->Takes(viewport::SelectionKind::Body)) {
        // As in the view, a click adds to what the field holds, or takes it out again.
        auto items = selectedItems_;
        for (const auto& each : chosen) {
            const auto isIt = [&each](const auto& item) { return item.kind == each.kind && item.bodyId == each.bodyId; };
            const bool isIn = std::ranges::any_of(items, isIt);
            if (!isIn) {
                items.push_back(each);
            } else if (!several) {
                std::erase_if(items, isIt);
            }
        }
        chosen = std::move(items);
    } else if (!several) {
        Select(chosen.front());
        return;
    }
    pickedByMouse_ = false;
    if (viewport_) {
        viewport_->SetSelectedItems(chosen);
        return;
    }
    selectedItems_ = chosen;
    ShowSelection(chosen.empty() ? viewport::SelectionInfo{} : chosen.back());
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
    if (!feature.isEmpty()) {
        // Onto a folder or a row in it: into the folder. Anywhere else: out of it.
        const auto folderOf = [](const QTreeWidgetItem* item) {
            const QTreeWidgetItem* above = item ? item->parent() : nullptr;
            return !item ? 0 : item->data(0, kRoleFolder).toInt() != 0 ? item->data(0, kRoleFolder).toInt() : above ? above->data(0, kRoleFolder).toInt() : 0;
        };
        const int from = folderOf(dragged);
        const int to = folderOf(target);
        const bool onFolder = target && target->data(0, kRoleFolder).toInt() != 0;
        if (from != to) {
            QMetaObject::invokeMethod(this, [this, features = ChosenFeatures(dragged), to]() { PutInFolder(features, to); }, Qt::QueuedConnection);
        }
        if (onFolder) {
            return;
        }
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
