#include "browser_tree.hpp"

#include "browser_rows.hpp"
#include "theme.hpp"
#include "workspace_commands.hpp"
#ifdef SPARK3D_HAS_SIMULATION
#include "simulation.hpp"
#endif
#include "spark3d/document/body_materials.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QFont>
#include <QLineEdit>
#include <QPainter>
#include <QPixmap>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

#include <algorithm>
#include <cstddef>

namespace spark3d::ui::desktop {

using document::FeatureType;

namespace {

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

/// What a row stands for, to find it again among the new ones.
QStringList KeyOf(const QTreeWidgetItem* item) {
    const QTreeWidgetItem* above = item->parent();
    return QStringList{item->data(0, kRoleFeatureId).toString(), item->data(0, kRoleBodyId).toString(), item->data(0, kRoleDatum).toString(),
                       item->data(0, kRoleFolder).toString(), above ? above->data(0, kRoleFeatureId).toString() : QString()};
}

QTreeWidgetItem* Add(QTreeWidgetItem* parent, const QString& text, const QString& icon) {
    auto* item = new QTreeWidgetItem(parent, {text});
    item->setIcon(0, MakeCadIcon(icon, 16));
    item->setFlags(item->flags() & ~Qt::ItemIsDragEnabled);
    return item;
}

/// Only features and the End of Part marker can be dragged.
QTreeWidgetItem* Dragging(QTreeWidgetItem* item, bool on) {
    item->setFlags(on ? item->flags() | Qt::ItemIsDragEnabled : item->flags() & ~Qt::ItemIsDragEnabled);
    return item;
}

void Trait(QTreeWidgetItem* item, int more) {
    item->setData(0, kRoleTraits, item->data(0, kRoleTraits).toInt() | more);
}

void AsDatum(QTreeWidgetItem* item, const std::string& id, bool shown) {
    item->setData(0, kRoleDatum, QString::fromStdString(id));
    if (!shown) {
        item->setForeground(0, CurrentTheme().faintText);
        item->setToolTip(0, DesktopWorkspace::tr("Hidden. Right-click to show it."));
    }
}

bool IsRelation(const document::FeatureNode& f) {
    return f.type == FeatureType::Constraint;
}

/// The parts that a relationship is about.
std::vector<std::string> PartsOf(const document::FeatureNode& f) {
    std::vector<std::string> parts = f.toolBodyIds;
    parts.push_back(f.targetBodyId);
    parts.push_back(f.toolBodyId);
    std::erase(parts, std::string());
    std::sort(parts.begin(), parts.end());
    parts.erase(std::unique(parts.begin(), parts.end()), parts.end());
    return parts;
}

} // namespace

BrowserTree::BrowserTree(DesktopWorkspace& workspace) : workspace_(workspace) {}

void BrowserTree::Fill() {
    Remember();
    const QSignalBlocker quiet(workspace_.modelBrowser_);
    workspace_.modelBrowser_->clear();
    AddRoot();
    if (workspace_.presentation_) {
        AddViews();
    }
    AddBodies();
    AddConfigurations();
    if (!workspace_.presentation_) {
        workspace_.AddRepresentationRows(root_);
    }
    workspace_.commands_->clouds.AddPointCloudRows(root_);
    AddAnnotations();
    if (workspace_.presentation_) {
        Finish(); // The steps belong to the file of the model.
        return;
    }
    AddOrigin();
    FindConsumedSketches();
    const auto components = std::any_of(features_.begin(), features_.end(), [](const auto& f) { return f.type == FeatureType::Component; });
    motion_ = components ? workspace_.session_.GetAssemblyState() : document::AssemblyState{};
    if (byParts_) {
        AddRelationships();
    }
    AddFeatures();
#ifdef SPARK3D_HAS_SIMULATION
    workspace_.simulation_->AddToBrowser(root_, Add);
#endif
    Finish();
}

void BrowserTree::Remember() {
    wasOpen_ = workspace_.OpenRows();
    workspace_.browserRows_.reset();
    // The same rows stay selected.
    for (const auto* item : workspace_.modelBrowser_->selectedItems()) {
        wasSelected_.push_back(KeyOf(item));
    }
    wasCurrent_ = workspace_.modelBrowser_->currentItem() ? KeyOf(workspace_.modelBrowser_->currentItem()) : QStringList();
}

void BrowserTree::AddRoot() {
    root_ = Dragging(new QTreeWidgetItem(workspace_.modelBrowser_, {workspace_.surroundings_ ? DesktopWorkspace::tr("%1 in %2").arg(workspace_.documentName_, workspace_.surroundings_->assembly) : workspace_.documentName_}), false);
    features_ = workspace_.session_.ListFeatures();
    const bool isAssembly = workspace_.IsAssembly();
    byParts_ = isAssembly && !workspace_.presentation_ && workspace_.browserMode_->currentIndex() == 0;
    workspace_.browserMode_->setVisible(isAssembly && !workspace_.presentation_ && !workspace_.drawingShown_);
    notes_ = document::ReadBrowserNotes(workspace_.session_);
    root_->setIcon(0, MakeCadIcon(workspace_.presentation_ ? QStringLiteral("new-presentation") : isAssembly ? QStringLiteral("assembly") : QStringLiteral("part"), 16));
    root_->setData(0, kRoleGroup, QStringLiteral("root"));
}

void BrowserTree::AddViews() {
    const auto views = workspace_.PresentedViews();
    auto* group = Add(root_, DesktopWorkspace::tr("Views (%1)").arg(views.views.size()), QStringLiteral("presentation"));
    group->setData(0, kRoleGroup, QStringLiteral("views"));
    for (const auto& view : views.views) {
        auto* item = Add(group, QString::fromStdString(view.name), QStringLiteral("save-view"));
        item->setData(0, kRoleView, view.id);
        item->setFlags(item->flags() | Qt::ItemIsEditable);
        item->setToolTip(0, DesktopWorkspace::tr("Double-click to show this view"));
        if (view.id == workspace_.presentation_->shown) {
            QFont bold = workspace_.modelBrowser_->font();
            bold.setBold(true);
            item->setFont(0, bold);
        }
    }
}

QTreeWidgetItem* BrowserTree::AddBody(QTreeWidgetItem* parent, const document::BodySummary& body) {
    const auto placed = document::ComponentOfBody(features_, body.id);
    const QString name = workspace_.NameOfPart(body.id);
    QString label = name;
    const auto owner = std::find_if(features_.begin(), features_.end(), [&](const auto& f) {
        return f.type >= FeatureType::GearPair && f.type != FeatureType::Component && !f.outputBodyId.empty() &&
               (body.id == f.outputBodyId || body.id.rfind(f.outputBodyId + ".", 0) == 0);
    });
    if (!placed.component && owner != features_.end() && body.name != owner->name) { // A standard part has a name of its own.
        label = DesktopWorkspace::tr("%1 (%2)").arg(label, QString::fromStdString(body.name));
    }
    if (const auto own = bodyMaterials_.find(body.id); own != bodyMaterials_.end()) {
        label = DesktopWorkspace::tr("%1: %2").arg(label, QString::fromStdString(own->second));
    }
    auto* item = Add(parent, label, QStringLiteral("part"));
    item->setData(0, kRoleBodyId, QString::fromStdString(body.id));
    item->setData(0, kRoleSuffix, label.mid(name.size()));
    if (!placed.component && !workspace_.presentation_) {
        item->setFlags(item->flags() | Qt::ItemIsEditable);
    }
    item->setToolTip(0, DesktopWorkspace::tr("%1 faces, %2 edges").arg(body.faceCount).arg(body.edgeCount));
    workspace_.MarkHiddenBody(item);
    return item;
}

void BrowserTree::AddBodies() {
    bodies_ = workspace_.session_.ListBodies();
    bodyMaterials_ = document::BodyMaterials(workspace_.session_);
    const auto modeled = std::count_if(bodies_.begin(), bodies_.end(), [&](const auto& body) {
        return !document::ComponentOfBody(features_, body.id).component;
    });
    if (!byParts_ || modeled > 0) {
        auto* bodiesRoot = Add(root_, DesktopWorkspace::tr("Solid Bodies (%1)").arg(byParts_ ? modeled : static_cast<std::ptrdiff_t>(bodies_.size())),
                               QStringLiteral("solid-bodies"));
        bodiesRoot->setData(0, kRoleGroup, QStringLiteral("bodies"));
        for (const auto& body : bodies_) {
            if (!byParts_ || !document::ComponentOfBody(features_, body.id).component) {
                AddBody(bodiesRoot, body);
            }
        }
    }
}

void BrowserTree::AddConfigurations() {
    if (const auto table = workspace_.session_.Configurations(); !table.rows.empty()) {
        auto* group = Add(root_, DesktopWorkspace::tr("Configurations: %1").arg(QString::fromStdString(table.active)), QStringLiteral("configurations"));
        group->setData(0, kRoleGroup, QStringLiteral("configurations"));
        for (const auto& row : table.rows) {
            auto* item = Add(group, QString::fromStdString(row.name), QStringLiteral("part"));
            item->setData(0, kRoleConfiguration, QString::fromStdString(row.name));
            item->setToolTip(0, DesktopWorkspace::tr("Double-click to show this one"));
            if (row.name == table.active) {
                QFont bold = workspace_.modelBrowser_->font();
                bold.setBold(true);
                item->setFont(0, bold);
            }
        }
    }
}

void BrowserTree::AddAnnotations() {
    if (const auto rows = workspace_.commands_->annotations.AnnotationRows(); !rows.empty()) {
        auto* group = Add(root_, DesktopWorkspace::tr("Annotations (%1)").arg(rows.size()), QStringLiteral("annotations"));
        group->setData(0, kRoleGroup, QStringLiteral("annotations"));
        for (const auto& row : rows) {
            auto* item = Add(group, row.text.isEmpty() ? row.kind : DesktopWorkspace::tr("%1: %2").arg(row.kind, row.text), row.icon);
            item->setData(0, kRoleAnnotation, row.id);
            item->setToolTip(0, DesktopWorkspace::tr("Double-click to edit"));
            if (row.lost) {
                item->setIcon(0, WithWarning(item->icon(0)));
                item->setForeground(0, CurrentTheme().error);
                item->setToolTip(0, DesktopWorkspace::tr("The face or edge that this is about is gone. Double-click to pick another one."));
            } else if (row.hidden) {
                item->setForeground(0, CurrentTheme().faintText);
                item->setToolTip(0, DesktopWorkspace::tr("Hidden. Right-click to show it again."));
            } else if (row.otherView) {
                item->setForeground(0, CurrentTheme().faintText);
                item->setToolTip(0, DesktopWorkspace::tr("The design view that is shown leaves it out. Right-click to add it."));
            }
        }
    }
}

void BrowserTree::AddOrigin() {
    auto* origin = Add(root_, DesktopWorkspace::tr("Origin"), QStringLiteral("origin"));
    origin->setData(0, kRoleGroup, QStringLiteral("origin"));
    Trait(origin, kRowOrigin);
    datums_ = document::ListDatums(workspace_.session_);
    if (std::none_of(datums_.begin(), datums_.end(), [this](const auto& d) { return d.id == workspace_.selectedDatum_; })) {
        workspace_.selectedDatum_.clear();
    }
    originRows_ = {
        {"origin/yz", {DesktopWorkspace::tr("YZ Plane"), "plane-yz"}}, {"origin/xz", {DesktopWorkspace::tr("XZ Plane"), "plane-xz"}},
        {"origin/xy", {DesktopWorkspace::tr("XY Plane"), "plane-xy"}}, {"origin/x", {DesktopWorkspace::tr("X Axis"), "work-axis"}},
        {"origin/y", {DesktopWorkspace::tr("Y Axis"), "work-axis"}},   {"origin/z", {DesktopWorkspace::tr("Z Axis"), "work-axis"}},
        {"origin/center", {DesktopWorkspace::tr("Center Point"), "work-point"}}};
    for (const auto& datum : datums_) {
        if (const auto row = originRows_.find(datum.id); row != originRows_.end()) {
            AsDatum(Add(origin, row->second.first, QString::fromLatin1(row->second.second)), datum.id, datum.shown);
        }
    }
}

void BrowserTree::FindConsumedSketches() {
    for (const auto& f : features_) {
        if (document::IsAnySketch(f.type)) {
            continue;
        }
        std::vector<std::string> used = f.referenceFeatureIds;
        used.push_back(f.referenceFeatureId);
        for (const auto& id : used) {
            const auto sketch = std::find_if(features_.begin(), features_.end(), [&](const auto& s) { return s.id == id; });
            if (sketch != features_.end() && document::IsAnySketch(sketch->type)) {
                consumedBy_.emplace(id, f.id);
            }
        }
    }
}

QTreeWidgetItem* BrowserTree::AddFeature(QTreeWidgetItem* parent, const document::FeatureNode& f) {
    auto* item = Add(parent, QString::fromStdString(f.name.empty() ? f.id : f.name), IconOf(f));
    item->setData(0, kRoleFeatureId, QString::fromStdString(f.id));
    Dragging(item, true)->setFlags(item->flags() | Qt::ItemIsEditable);
    if (document::IsAnySketch(f.type)) {
        Trait(item, kRowSketch);
    } else if (document::IsWorkFeature(f.type)) {
        Trait(item, kRowWorkFeature);
    }
    item->setToolTip(0, f.type == FeatureType::Component
                            ? (f.component && generators::IsLibraryKey(f.componentFile)
                                   ? DesktopWorkspace::tr("%1\n%2\nDouble-click to change its size or place")
                                         .arg(QString::fromStdString(f.component->name), FreedomText(f, motion_))
                                   : DesktopWorkspace::tr("%1\n%2\nDouble-click to change its place")
                                         .arg(f.componentConfiguration.empty()
                                                  ? QString::fromStdString(f.componentFile)
                                                  : DesktopWorkspace::tr("%1, version %2").arg(QString::fromStdString(f.componentFile),
                                                                             QString::fromStdString(f.componentConfiguration)),
                                              FreedomText(f, motion_)))
                        : document::IsDerived(f)
                            ? DesktopWorkspace::tr("From %1\nRight-click to open that file").arg(QString::fromStdString(f.componentFile))
                            : DesktopWorkspace::tr("Double-click to edit, drag to move in the history"));
    if (document::IsWorkFeature(f.type)) {
        const auto datum = std::find_if(datums_.begin(), datums_.end(), [&](const auto& d) { return d.id == f.id; });
        if (datum != datums_.end()) {
            AsDatum(item, f.id, datum->shown);
        }
    }
    if (f.type == FeatureType::Component && !f.outputBodyId.empty()) {
        item->setData(0, kRoleBodyId, QString::fromStdString(f.outputBodyId));
        item->setData(0, kRoleIcon, IconOf(f));
        workspace_.MarkHiddenBody(item);
    }
    if (document::IsAnySketch(f.type) && document::IsSketchShown(notes_, features_, f.id) != !document::IsSketchUsed(features_, f.id)) {
        // Someone chose this. Otherwise a sketch hides once a feature uses it.
        item->setToolTip(0, document::IsSketchShown(notes_, features_, f.id) ? DesktopWorkspace::tr("Stays visible. Right-click to change it.")
                                                                          : DesktopWorkspace::tr("Hidden. Right-click to show it."));
    }
    if (!f.error.empty()) {
        Trait(item, kRowProblem);
        item->setIcon(0, WithWarning(item->icon(0)));
        item->setForeground(0, CurrentTheme().error);
        item->setToolTip(0, DesktopWorkspace::tr("This feature no longer works: %1").arg(QString::fromStdString(f.error)));
    }
    if (f.rolledBack) {
        item->setForeground(0, CurrentTheme().faintText);
        item->setToolTip(0, DesktopWorkspace::tr("Not active, because it lies after the end of the part"));
    }
    if (f.notLoaded) {
        Trait(item, kRowSuppressed);
        item->setToolTip(0, DesktopWorkspace::tr("Not loaded, to keep a large assembly fast. Right-click to load it."));
        item->setForeground(0, CurrentTheme().faintText);
    } else if (f.suppressed) {
        Trait(item, kRowSuppressed);
        item->setToolTip(0, DesktopWorkspace::tr("Suppressed. Right-click to bring it back."));
        QFont font = workspace_.modelBrowser_->font();
        font.setStrikeOut(true);
        item->setFont(0, font);
        item->setForeground(0, CurrentTheme().faintText);
    }
    return item;
}

void BrowserTree::AddRelationships() {
    const auto count = std::count_if(features_.begin(), features_.end(), IsRelation);
    if (count > 0) {
        auto* group = Add(root_, DesktopWorkspace::tr("Relationships (%1)").arg(count), QStringLiteral("constrain"));
        group->setData(0, kRoleGroup, QStringLiteral("relationships"));
        for (const auto& f : features_) {
            if (IsRelation(f)) {
                auto* row = Dragging(AddFeature(group, f), false);
                if (!f.error.empty()) {
                    group->setIcon(0, WithWarning(MakeCadIcon(QStringLiteral("constrain"), 16)));
                    row->setToolTip(0, DesktopWorkspace::tr("This relationship no longer holds: %1\nDouble-click to pick its faces again.").arg(QString::fromStdString(f.error)));
                }
            }
        }
    }
}

void BrowserTree::AddChildren(QTreeWidgetItem* parent, const document::ComponentPart& part) {
    for (const auto& child : part.children) {
        const bool isGroup = child.part && !child.part->children.empty();
        auto* row = Add(parent, QString::fromStdString(child.name), isGroup ? QStringLiteral("assembly") : QStringLiteral("part"));
        row->setToolTip(0, DesktopWorkspace::tr("A part of %1. Open that file to change it.").arg(QString::fromStdString(part.name)));
        if (child.part) {
            AddChildren(row, *child.part);
        }
    }
}

void BrowserTree::AddBelowPart(QTreeWidgetItem* item, const document::FeatureNode& f) {
    item->setData(0, kRoleGroup, QStringLiteral("part/") + QString::fromStdString(f.id));
    if (f.component) {
        // Constraints and joints hold on to these too.
        auto* own = Add(item, DesktopWorkspace::tr("Origin"), QStringLiteral("origin"));
        own->setData(0, kRoleGroup, QStringLiteral("partOrigin/") + QString::fromStdString(f.id));
        const auto addDatum = [&](const QString& name, const QString& icon, const std::string& id) {
            auto* row = Add(own, name, icon);
            row->setData(0, kRolePartDatum, QString::fromStdString(document::PartDatumId(f.outputBodyId, id)));
            row->setToolTip(0, DesktopWorkspace::tr("Click it while Constrain, Joint or Assemble asks for a place"));
        };
        for (const auto& datum : datums_) {
            if (const auto row = originRows_.find(datum.id); row != originRows_.end()) {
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
        AddChildren(item, *f.component);
    }
    for (const auto& relation : features_) {
        const auto parts = IsRelation(relation) ? PartsOf(relation) : std::vector<std::string>();
        if (std::find(parts.begin(), parts.end(), f.outputBodyId) == parts.end()) {
            continue;
        }
        auto* row = Dragging(AddFeature(item, relation), false);
        row->setFlags(row->flags() & ~Qt::ItemIsEditable); // It is renamed where all of them are.
        QStringList others;
        for (const auto& part : parts) {
            if (part != f.outputBodyId) {
                others << workspace_.NameOfPart(part);
            }
        }
        if (!others.isEmpty()) {
            row->setText(0, DesktopWorkspace::tr("%1 (%2)").arg(row->text(0), others.join(QStringLiteral(", "))));
        }
        if (!relation.error.empty()) {
            item->setIcon(0, WithWarning(MakeCadIcon(IconOf(f), 16)));
            item->setToolTip(0, DesktopWorkspace::tr("%1 no longer holds: %2").arg(QString::fromStdString(relation.name), QString::fromStdString(relation.error)));
        }
    }
}

void BrowserTree::AddMarker() {
    auto* marker = Dragging(Add(root_, DesktopWorkspace::tr("End of Part"), QStringLiteral("end-of-part")), true);
    marker->setData(0, kRoleEndOfPart, true);
    marker->setForeground(0, CurrentTheme().error);
    marker->setToolTip(0, DesktopWorkspace::tr("Drag it up to roll the model back"));
}

void BrowserTree::AddFeatures() {
    bool markerShown = false;
    std::map<int, QTreeWidgetItem*> folders;
    for (const auto& f : features_) {
        if (f.rolledBack && !markerShown) {
            AddMarker();
            markerShown = true;
        }
        if (byParts_ && IsRelation(f)) {
            continue;
        }
        if (consumedBy_.contains(f.id) && !notes_.sharedSketches.contains(f.id)) {
            continue;
        }
        QTreeWidgetItem* parent = root_;
        if (const auto* folder = notes_.FolderOf(f.id)) {
            auto& row = folders[folder->id]; // At the place of the first thing in it
            if (!row) {
                row = Add(root_, QString::fromStdString(folder->name), QStringLiteral("folder"));
                row->setData(0, kRoleFolder, folder->id);
                row->setData(0, kRoleGroup, QStringLiteral("folder/%1").arg(folder->id));
                row->setFlags(row->flags() | Qt::ItemIsEditable);
                row->setToolTip(0, DesktopWorkspace::tr("A folder. Drag rows onto it, or out of it."));
            }
            parent = row;
        }
        auto* item = AddFeature(parent, f);
        for (const auto& sketch : features_) {
            if (const auto user = consumedBy_.find(sketch.id); user != consumedBy_.end() && user->second == f.id) {
                AddFeature(item, sketch);
                item->setData(0, kRoleGroup, QStringLiteral("feature/") + QString::fromStdString(f.id)); // Stays open
            }
        }
        if (!byParts_) {
            continue;
        }
        if (f.type == FeatureType::Component) {
            AddBelowPart(item, f);
        } else {
            for (const auto& body : bodies_) { // The copies of a pattern
                if (const auto placed = document::ComponentOfBody(features_, body.id); placed.pattern && placed.pattern->id == f.id) {
                    AddBody(item, body);
                }
            }
        }
    }
    if (!markerShown && !byParts_) {
        AddMarker();
    }
}

void BrowserTree::Finish() {
    for (QTreeWidgetItemIterator it(workspace_.modelBrowser_); *it; ++it) {
        if (const QString group = (*it)->data(0, kRoleGroup).toString(); !group.isEmpty()) {
            (*it)->setExpanded(wasOpen_[group]);
        }
        const QStringList key = KeyOf(*it);
        if (key.join(QString()).isEmpty()) {
            continue;
        }
        if (key == wasCurrent_) {
            workspace_.modelBrowser_->setCurrentItem(*it, 0, QItemSelectionModel::NoUpdate);
        }
        if (std::find(wasSelected_.begin(), wasSelected_.end(), key) != wasSelected_.end()) {
            (*it)->setSelected(true);
        }
    }
    const auto* search = workspace_.findChild<QLineEdit*>(QStringLiteral("browserSearch"));
    if (!search->text().isEmpty() || workspace_.browserFilter_ != 0) {
        workspace_.FilterBrowser(search->text());
    }
    workspace_.UpdateBodyCount(static_cast<int>(workspace_.session_.ListBodies().size()));
}

} // namespace spark3d::ui::desktop
