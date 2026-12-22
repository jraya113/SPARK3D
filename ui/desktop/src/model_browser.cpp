#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "parameter_dialog.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"
#include "theme.hpp"

#include <QComboBox>
#include <QDockWidget>
#include <QDoubleSpinBox>
#include <QFont>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QSpinBox>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <functional>
#include <map>
#include <memory>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

namespace {

constexpr int kRoleBodyId = Qt::UserRole;
constexpr int kRoleFeatureId = Qt::UserRole + 1;
constexpr int kRoleOriginPlane = Qt::UserRole + 2; // Entry in the list of standard planes, plus 1
constexpr int kRoleGroup = Qt::UserRole + 3;       // Name of a group that remembers being open

using document::FeatureType;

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
    case FeatureType::RotateFace: return QStringLiteral("rotate");
    case FeatureType::Shell: return QStringLiteral("shell");
    case FeatureType::DeleteFaces: return QStringLiteral("delete-face");
    case FeatureType::Hole: return QStringLiteral("hole");
    case FeatureType::Thread: return QStringLiteral("thread");
    case FeatureType::Rib:
    case FeatureType::RibSketch: return QStringLiteral("rib");
    case FeatureType::Draft: return QStringLiteral("draft");
    case FeatureType::Sweep:
    case FeatureType::SweepSketch: return QStringLiteral("sweep");
    case FeatureType::PatternRectangular:
    case FeatureType::PatternSketch:
    case FeatureType::PatternPath: return QStringLiteral("pattern-rect");
    case FeatureType::PatternCircular: return QStringLiteral("pattern-circ");
    case FeatureType::Mirror: return QStringLiteral("mirror");
    case FeatureType::CombineBodies: return QStringLiteral("union");
    case FeatureType::SplitBody: return QStringLiteral("split-body");
    case FeatureType::MoveBody: return QStringLiteral("move-body");
    case FeatureType::ScaleBody: return QStringLiteral("scale");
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
    case FeatureType::BoundaryPatch: return QStringLiteral("boundary-patch");
    case FeatureType::LoftSurface: return QStringLiteral("loft-surface");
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
    }
    return QStringLiteral("part");
}

/// How to show one numeric parameter of a feature for editing.
struct ParameterView {
    enum class Unit { Length, Angle, Radians, Ratio, Count, Choice, Hidden };
    QString label;
    Unit unit = Unit::Length;
    QStringList choices;
};

ParameterView ViewOf(FeatureType type, const std::string& name) {
    const auto tr = [](const char* text) { return DesktopWorkspace::tr(text); };
    using Unit = ParameterView::Unit;
    namespace param = document::param;
    if (name == param::kKind) {
        switch (type) {
        case FeatureType::Hole:
            return {tr("Type:"), Unit::Choice,
                    {tr("Simple"), tr("Counterbore"), tr("Countersink"), tr("Clearance for a metric screw")}};
        case FeatureType::Fastener:
            return {tr("Fastener:"), Unit::Choice,
                    {tr("Hex Bolt"), tr("Socket Head Cap Screw"), tr("Hex Nut"), tr("Flat Washer")}};
        case FeatureType::Mate: return {tr("Type:"), Unit::Choice, {tr("Mate"), tr("Flush"), tr("Angle")}};
        case FeatureType::Joint:
            return {tr("Type:"), Unit::Choice, {tr("Rigid"), tr("Rotational"), tr("Slider"), tr("Cylindrical")}};
        default: return {{}, Unit::Hidden, {}};
        }
    }
    const std::map<std::string, ParameterView> known{
        {param::kThroughAll, {tr("Extent:"), Unit::Choice, {tr("To a depth"), tr("Through all")}}},
        {param::kSide,
         {tr("Direction:"), Unit::Choice,
          {tr("Out of the sketch plane"), tr("Into the sketch plane"), tr("Both ways")}}},
        {param::kStandard, {tr("Standard:"), Unit::Choice, {tr("ISO"), tr("ANSI")}}},
        {param::kPlane, {tr("Plane:"), Unit::Choice, {tr("YZ Plane"), tr("XZ Plane"), tr("XY Plane")}}},
        {param::kAxis, {tr("Axis:"), Unit::Choice, {tr("X Axis"), tr("Y Axis"), tr("Z Axis")}}},
        {param::kAxisLine, {{}, Unit::Hidden, {}}}, // Chosen from the lines of the sketch
        {param::kAngleRadians, {tr("Angle:"), Unit::Radians, {}}},
        {param::kAngleDeg, {tr("Angle:"), Unit::Angle, {}}},
        {param::kHeadAngleDeg, {tr("Head angle:"), Unit::Angle, {}}},
        {param::kKFactor, {tr("K-Factor:"), Unit::Ratio, {}}},
        {param::kCount, {tr("Count:"), Unit::Count, {}}},
        {param::kCountX, {tr("Count X:"), Unit::Count, {}}},
        {param::kCountY, {tr("Count Y:"), Unit::Count, {}}},
        {param::kDx, {tr("X:"), Unit::Length, {}}},
        {param::kDy, {tr("Y:"), Unit::Length, {}}},
        {param::kDz, {tr("Z:"), Unit::Length, {}}},
        {param::kWidth, {tr("Width:"), Unit::Length, {}}},
        {param::kHeight, {tr("Height:"), Unit::Length, {}}},
        {param::kDistance, {tr("Distance:"), Unit::Length, {}}},
        {param::kRadius, {tr("Radius:"), Unit::Length, {}}},
        {param::kRadiusBottom, {tr("Bottom radius:"), Unit::Length, {}}},
        {param::kRadiusTop, {tr("Top radius:"), Unit::Length, {}}},
        {param::kMajorRadius, {tr("Major radius:"), Unit::Length, {}}},
        {param::kMinorRadius, {tr("Minor radius:"), Unit::Length, {}}},
        {param::kOffset, {tr("Offset:"), Unit::Length, {}}},
        {param::kThickness, {tr("Thickness:"), Unit::Length, {}}},
        {param::kDepth, {tr("Depth:"), Unit::Length, {}}},
        {param::kLength, {tr("Length:"), Unit::Length, {}}},
        {param::kRise, {tr("Rise:"), Unit::Length, {}}},
        {param::kPitch, {tr("Pitch:"), Unit::Length, {}}},
        {param::kDiameter, {tr("Diameter:"), Unit::Length, {}}},
        {param::kHeadDiameter, {tr("Head diameter:"), Unit::Length, {}}},
        {param::kHeadDepth, {tr("Head depth:"), Unit::Length, {}}},
        {param::kOffsetU, {tr("Offset, 1st direction:"), Unit::Length, {}}},
        {param::kOffsetV, {tr("Offset, 2nd direction:"), Unit::Length, {}}},
        {param::kSpacingX, {tr("Spacing X:"), Unit::Length, {}}},
        {param::kSpacingY, {tr("Spacing Y:"), Unit::Length, {}}},
        {param::kBendRadius, {tr("Bend radius:"), Unit::Length, {}}},
        {param::kGap, {tr("Gap:"), Unit::Length, {}}},
    };
    const auto it = known.find(name);
    return it == known.end() ? ParameterView{QString::fromStdString(name) + QLatin1Char(':'), Unit::Ratio, {}}
                             : it->second;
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
    modelBrowser_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(modelBrowser_, &QTreeWidget::customContextMenuRequested, this, &DesktopWorkspace::ShowBrowserMenu);
    connect(modelBrowser_, &QTreeWidget::itemClicked, this, &DesktopWorkspace::OnBrowserItemClicked);
    connect(modelBrowser_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        if (const QString feature = item->data(0, kRoleFeatureId).toString(); !feature.isEmpty()) {
            EditFeature(feature);
        }
    });
    connect(modelBrowser_, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem* item) {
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
    for (int i = 0; i < modelBrowser_->topLevelItemCount(); ++i) {
        show(modelBrowser_->topLevelItem(i));
    }
    if (modelBrowser_->topLevelItemCount() > 0) {
        modelBrowser_->topLevelItem(0)->setHidden(false); // The document itself
    }
}

void DesktopWorkspace::RefreshFromDocument() {
    UpdateDocumentTitle();
    if (selection_.kind != viewport::SelectionKind::None && !session_.GetBodyShape(selection_.bodyId)) {
        OnSelectionChanged({}); // The selected body is gone.
    }

    std::map<QString, bool> wasOpen{{QStringLiteral("root"), true}, {QStringLiteral("bodies"), true}};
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
        return item;
    };

    auto* root = new QTreeWidgetItem(modelBrowser_, {documentName_});
    root->setIcon(0, MakeCadIcon(QStringLiteral("part"), 16));
    root->setData(0, kRoleGroup, QStringLiteral("root"));

    const auto bodies = session_.ListBodies();
    auto* bodiesRoot = add(root, tr("Solid Bodies (%1)").arg(bodies.size()), QStringLiteral("solid-bodies"));
    bodiesRoot->setData(0, kRoleGroup, QStringLiteral("bodies"));
    for (const auto& body : bodies) {
        auto* item = add(bodiesRoot, QString::fromStdString(body.id), QStringLiteral("part"));
        item->setData(0, kRoleBodyId, QString::fromStdString(body.id));
        item->setToolTip(0, tr("%1 faces, %2 edges").arg(body.faceCount).arg(body.edgeCount));
    }

    auto* origin = add(root, tr("Origin"), QStringLiteral("origin"));
    origin->setData(0, kRoleGroup, QStringLiteral("origin"));
    int plane = 0;
    for (const auto& [name, icon] : {std::pair{tr("YZ Plane"), "plane-yz"}, std::pair{tr("XZ Plane"), "plane-xz"},
                                     std::pair{tr("XY Plane"), "plane-xy"}}) {
        add(origin, name, QString::fromLatin1(icon))->setData(0, kRoleOriginPlane, ++plane);
    }
    for (const auto& name : {tr("X Axis"), tr("Y Axis"), tr("Z Axis")}) {
        add(origin, name, QStringLiteral("work-axis"));
    }
    add(origin, tr("Center Point"), QStringLiteral("work-point"));

    const auto features = session_.ListFeatures();
    // A sketch moves below the first feature made from it.
    std::map<std::string, std::string> consumedBy;
    for (const auto& f : features) {
        if (f.type == FeatureType::ExtrudeSketch || f.type == FeatureType::RevolveSketch) {
            consumedBy.emplace(f.referenceFeatureId, f.id);
        }
    }
    const auto addFeature = [&](QTreeWidgetItem* parent, const document::FeatureNode& f) {
        auto* item = add(parent, QString::fromStdString(f.name.empty() ? f.id : f.name), IconOf(f));
        item->setData(0, kRoleFeatureId, QString::fromStdString(f.id));
        item->setFlags(item->flags() | Qt::ItemIsEditable);
        item->setToolTip(0, f.suppressed ? tr("Suppressed. Right-click to bring it back.") : tr("Double-click to edit"));
        if (f.suppressed) {
            QFont font = modelBrowser_->font();
            font.setStrikeOut(true);
            item->setFont(0, font);
            item->setForeground(0, CurrentTheme().faintText);
        }
        return item;
    };
    for (const auto& f : features) {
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
    add(root, tr("End of Part"), QStringLiteral("end-of-part"))->setForeground(0, CurrentTheme().error);

    for (QTreeWidgetItemIterator it(modelBrowser_); *it; ++it) {
        if (const QString group = (*it)->data(0, kRoleGroup).toString(); !group.isEmpty()) {
            (*it)->setExpanded(wasOpen[group]);
        }
    }
    if (const auto* search = findChild<QLineEdit*>(QStringLiteral("browserSearch")); !search->text().isEmpty()) {
        FilterBrowser(search->text());
    }
    UpdateBodyCount(static_cast<int>(bodies.size()));
}

void DesktopWorkspace::OnBrowserItemClicked(QTreeWidgetItem* item, int) {
    const QString body = item ? item->data(0, kRoleBodyId).toString() : QString();
    if (!body.isEmpty()) {
        viewport::SelectionInfo sel;
        sel.kind = viewport::SelectionKind::Body;
        sel.bodyId = body.toStdString();
        sel.label = sel.bodyId;
        Select(sel);
    }
}

void DesktopWorkspace::ShowBrowserMenu(const QPoint& at) {
    const auto* item = modelBrowser_->itemAt(at);
    const QString feature = item ? item->data(0, kRoleFeatureId).toString() : QString();
    const int plane = item ? item->data(0, kRoleOriginPlane).toInt() : 0;
    const auto run = [this](auto command) {
        return [this, command]() { ParameterDialog::RunCommand(this, command); };
    };
    QMenu menu(modelBrowser_);
    if (const auto f = session_.GetFeature(feature.toStdString())) {
        const bool isSketch = f->type == FeatureType::Sketch;
        menu.addAction(isSketch ? tr("Edit Sketch") : tr("Edit Feature"), this, [this, feature]() { EditFeature(feature); })
            ->setEnabled(isSketch || !f->parameters.empty());
        menu.addAction(tr("Rename"), this, [this, item]() { modelBrowser_->editItem(const_cast<QTreeWidgetItem*>(item)); });
        menu.addSeparator();
        auto* suppress = menu.addAction(tr("Suppress Feature"), this,
                                        run([this, feature]() { ToggleSuppressed(feature); }));
        suppress->setCheckable(true);
        suppress->setChecked(f->suppressed);
        menu.addAction(tr("Delete"), QKeySequence(Qt::Key_Delete), this,
                       run([this, feature]() { DeleteFeature(feature); }));
        menu.addSeparator();
    } else if (plane > 0) {
        menu.addAction(tr("New Sketch"), this, run([this, plane]() { StartSketch(plane - 1); }));
        menu.addSeparator();
    }
    menu.addAction(tr("Zoom All"), this, [this]() { ExecuteRegistryCommand(QStringLiteral("view.fit_all")); });
    menu.addAction(tr("Check the Model"), this, &DesktopWorkspace::OnValidate);
    menu.exec(modelBrowser_->viewport()->mapToGlobal(at));
}

void DesktopWorkspace::ToggleSuppressed(const QString& featureId) {
    if (auto f = session_.GetFeature(featureId.toStdString())) {
        f->suppressed = !f->suppressed;
        Report(session_.UpdateFeature(*f), f->suppressed ? tr("Suppressed %1.").arg(QString::fromStdString(f->name))
                                                         : tr("Brought back %1.").arg(QString::fromStdString(f->name)));
    }
}

void DesktopWorkspace::DeleteFeature(const QString& featureId) {
    const auto f = session_.GetFeature(featureId.toStdString());
    if (f && Report(session_.RemoveFeature(f->id), {})) {
        emit StatusMessage(tr("Deleted %1. Undo brings it back.").arg(QString::fromStdString(f->name)));
    }
}

QString DesktopWorkspace::FocusedFeature() const {
    const auto* item = modelBrowser_->hasFocus() ? modelBrowser_->currentItem() : nullptr;
    return item ? item->data(0, kRoleFeatureId).toString() : QString();
}

void DesktopWorkspace::EditFeature(const QString& featureId) {
    ParameterDialog::RunCommand(this, [this, featureId]() {
        const auto feature = session_.GetFeature(featureId.toStdString());
        if (!feature || inSketch_) {
            return;
        }
        if (feature->type == FeatureType::Sketch) {
            EditSketch(feature->id);
            return;
        }
        ParameterDialog dlg(QString::fromStdString(feature->name), this);
        constexpr double kReach = 100000.0;
        using Unit = ParameterView::Unit;
        std::vector<std::function<void(document::FeatureNode&)>> apply;
        for (const auto nameView : document::AllowedParameters(feature->type)) {
            const std::string name(nameView);
            const auto it = feature->parameters.find(name);
            const ParameterView view = ViewOf(feature->type, name);
            if (it == feature->parameters.end() || view.unit == Unit::Hidden) {
                continue;
            }
            const double old = it->second;
            const QString object = QString::fromStdString(name);
            if (view.unit == Unit::Choice) {
                auto* choice = dlg.AddChoice(object, view.label, view.choices);
                choice->setCurrentIndex(static_cast<int>(old));
                apply.emplace_back([name, choice](auto& f) { f.parameters[name] = choice->currentIndex(); });
            } else if (view.unit == Unit::Count) {
                const auto* count = dlg.AddCount(object, view.label, static_cast<int>(old), 1, 1000);
                apply.emplace_back([name, count](auto& f) { f.parameters[name] = count->value(); });
            } else {
                const double factor = view.unit == Unit::Radians ? 180.0 / std::numbers::pi : 1.0;
                const auto* number = view.unit == Unit::Length  ? dlg.AddLength(object, view.label, old, -kReach, kReach)
                                     : view.unit == Unit::Ratio ? dlg.AddRatio(object, view.label, old, -kReach, kReach)
                                                                : dlg.AddAngle(object, view.label, old * factor, -360.0, 360.0);
                // A field that was not touched must not round the exact value.
                const double shown = number->value();
                apply.emplace_back([name, number, shown, factor](auto& f) {
                    if (number->value() != shown) {
                        f.parameters[name] = number->value() / factor;
                    }
                });
            }
        }
        if (apply.empty()) {
            Refuse(tr("%1 has no values to edit.").arg(QString::fromStdString(feature->name)));
            return;
        }
        if (!dlg.Run()) {
            return;
        }
        auto edited = *feature;
        for (const auto& set : apply) {
            set(edited);
        }
        if (edited.parameters != feature->parameters) {
            Report(session_.UpdateFeature(edited), tr("Changed %1.").arg(QString::fromStdString(feature->name)));
        }
    });
}

} // namespace spark3d::ui::desktop
