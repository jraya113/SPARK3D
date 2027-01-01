// What a right-click in the model browser offers, and what it does to names, folders, sketches and colors.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "browser_rows.hpp"
#include "file_path.hpp"
#include "own_files.hpp"
#include "parameter_dialog.hpp"
#include "show_in_folder.hpp"
#include "workspace_commands.hpp"
#ifdef SPARK3D_HAS_SIMULATION
#include "simulation.hpp"
#endif
#include "spark3d/document/representations.hpp"
#include "spark3d/document/browser_notes.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/linked_file.hpp"
#include "spark3d/document/sketch_data.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/package/linked_file.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"

#include <QColorDialog>
#include <QDir>
#include <QFileInfo>
#include <QMenu>
#include <QToolButton>
#include <QTreeWidget>

#include <algorithm>
#include <optional>

namespace spark3d::ui::desktop {

using document::FeatureNode;
using document::FeatureType;

namespace {

constexpr int kNewFolder = -1;

viewport::SelectionInfo WholeBody(const std::string& id) {
    return {viewport::SelectionKind::Body, id, {}, -1, id};
}

QAction* AddSwitch(QMenu& menu, const QString& text, bool on, const QObject* context, const std::function<void()>& run) {
    auto* action = menu.addAction(text, context, run);
    action->setCheckable(true);
    action->setChecked(on);
    return action;
}

} // namespace

QToolButton* DesktopWorkspace::MakeBrowserFilter(QWidget* parent) {
    auto* button = new QToolButton(parent);
    button->setObjectName(QStringLiteral("browserFilter"));
    button->setIcon(MakeCadIcon(QStringLiteral("browser-filter"), 16));
    button->setToolTip(tr("Filter: leaves rows out of the list"));
    button->setPopupMode(QToolButton::InstantPopup);
    button->setAutoRaise(true);
    button->setCheckable(true);
    auto* menu = new QMenu(button);
    const std::vector<std::pair<QString, int>> choices{{tr("Hide Origin"), kRowOrigin},
                                                       {tr("Hide Sketches"), kRowSketch},
                                                       {tr("Hide Work Features"), kRowWorkFeature},
                                                       {tr("Hide Suppressed"), kRowSuppressed},
                                                       {tr("Show Only Problems"), kRowProblem}};
    for (const auto& [text, bit] : choices) {
        auto* action = menu->addAction(text);
        action->setCheckable(true);
        action->setData(bit);
        connect(action, &QAction::toggled, this, [this, button, mask = bit](bool on) {
            browserFilter_ = on ? browserFilter_ | mask : browserFilter_ & ~mask;
            button->setChecked(browserFilter_ != 0);
            RefreshBrowser();
        });
    }
    menu->addSeparator();
    menu->addAction(tr("Show Everything"), this, [menu]() {
        for (auto* action : menu->actions()) {
            action->setChecked(false);
        }
    });
    connect(button, &QToolButton::clicked, this, [this, button]() { button->setChecked(browserFilter_ != 0); });
    connect(menu, &QMenu::aboutToHide, this, [this, button]() { button->setChecked(browserFilter_ != 0); });
    button->setMenu(menu);
    return button;
}

bool DesktopWorkspace::ChangeBrowserNotes(const std::function<void(document::BrowserNotes&)>& change, const QString& success) {
    auto notes = document::ReadBrowserNotes(session_);
    const auto before = notes;
    change(notes);
    return notes == before || Report(document::StoreBrowserNotes(session_, notes), success);
}

void DesktopWorkspace::RenameBody(const std::string& body, const QString& name) {
    const QString usual = UsualNameOf(body);
    ChangeBrowserNotes([&](auto& notes) {
        if (name.isEmpty() || name == usual) {
            notes.bodyNames.erase(body); // Back to the usual name
        } else {
            notes.bodyNames[body] = name.toStdString();
        }
    }, tr("Renamed to %1.").arg(name.isEmpty() ? usual : name));
    RefreshBrowser();
}

void DesktopWorkspace::RenameFolder(int folder, const QString& name) {
    if (!name.isEmpty()) {
        ChangeBrowserNotes([&](auto& notes) {
            for (auto& each : notes.folders) {
                if (each.id == folder) {
                    each.name = name.toStdString();
                }
            }
        }, tr("Renamed to %1.").arg(name));
    }
    RefreshBrowser();
}

std::vector<std::string> DesktopWorkspace::ChosenFeatures(const QTreeWidgetItem* row) const {
    std::vector<std::string> out;
    const auto take = [&](const QTreeWidgetItem* item) {
        const std::string id = item->data(0, kRoleFeatureId).toString().toStdString();
        if (!id.empty() && std::find(out.begin(), out.end(), id) == out.end()) {
            out.push_back(id);
        }
    };
    const auto selected = modelBrowser_->selectedItems();
    if (row && selected.contains(row)) {
        for (const auto* item : selected) {
            take(item);
        }
    } else if (row) {
        take(row);
    }
    return out;
}

void DesktopWorkspace::PutInFolder(const std::vector<std::string>& features, int folder) {
    if (folder >= 0) {
        ChangeBrowserNotes([&](auto& notes) { document::MoveToFolder(notes, features, folder); },
                           folder == 0 ? tr("Taken out of the folder.") : tr("Moved into the folder."));
        return;
    }
    int made = 0;
    const bool stored = ChangeBrowserNotes([&](auto& notes) {
        std::string name;
        for (int i = 1; name.empty() || std::any_of(notes.folders.begin(), notes.folders.end(), [&](const auto& f) { return f.name == name; }); ++i) {
            name = tr("Folder%1").arg(i).toStdString();
        }
        made = document::AddFolder(notes, name, features);
    }, tr("Made a folder. Type its name."));
    if (!stored) {
        return;
    }
    for (QTreeWidgetItemIterator it(modelBrowser_); *it; ++it) {
        if ((*it)->data(0, kRoleFolder).toInt() == made) {
            (*it)->setExpanded(true);
            modelBrowser_->setCurrentItem(*it);
            modelBrowser_->editItem(*it);
            return;
        }
    }
}

// --- Sketches ---

void DesktopWorkspace::ShareSketch(const std::string& sketch, bool shared) {
    ChangeBrowserNotes([&](auto& notes) {
        notes.sketchShown.erase(sketch);
        if (shared) {
            notes.sharedSketches.insert(sketch);
        } else {
            notes.sharedSketches.erase(sketch);
        }
    }, shared ? tr("The sketch stays visible, so that more features can use it.") : tr("Only the features that use the sketch have it now."));
}

void DesktopWorkspace::ShowSketch(const std::string& sketch, bool shown) {
    ChangeBrowserNotes([&](auto& notes) {
        notes.sketchShown.erase(sketch);
        if (document::IsSketchShown(notes, session_.ListFeatures(), sketch) != shown) {
            notes.sketchShown[sketch] = shown;
        }
    }, shown ? tr("The sketch is visible.") : tr("The sketch is hidden."));
}

void DesktopWorkspace::RedefineSketch(const std::string& sketch) {
    if (viewport_) {
        viewport_->ClearSelection();
    }
    OnSelectionChanged({});
    selectedDatum_.clear();
    AskForPlane(tr("Click the flat face or plane that the sketch moves to. Esc cancels."));
    redefineSketch_ = sketch;
}

// --- Colors ---

void DesktopWorkspace::ColorBodies(const std::vector<std::string>& bodies, const QColor& color) {
    const auto change = [&](auto& keeper) {
        for (const auto& body : bodies) {
            if (color.isValid()) {
                keeper.bodyColors[body] = {color.redF(), color.greenF(), color.blueF()};
            } else {
                keeper.bodyColors.erase(body);
            }
        }
    };
    const auto representations = document::ReadRepresentations(session_);
    const auto* view = representations.ActiveView();
    const bool isInView = view && std::any_of(bodies.begin(), bodies.end(), [&](const auto& body) { return view->bodyColors.contains(body); });
    if (color.isValid() || isInView) { // Otherwise the color comes from the document itself.
        if (ChangeActiveView(change)) {
            return;
        }
    }
    ChangeBrowserNotes(change, color.isValid() ? tr("Changed the color.") : tr("The color is that of the material again."));
}

void DesktopWorkspace::ChooseColor(const std::vector<std::string>& bodies) {
    const auto colors = ShownColors();
    const auto own = colors.find(bodies.front());
    const QColor start = own == colors.end()
                             ? QColor(Qt::gray)
                             : QColor::fromRgbF(static_cast<float>(own->second[0]), static_cast<float>(own->second[1]), static_cast<float>(own->second[2]));
    const QColor color = QColorDialog::getColor(start, this, tr("Color"));
    if (color.isValid()) {
        ColorBodies(bodies, color);
    }
}

// --- The menu ---

void DesktopWorkspace::AddBodyActions(QMenu& menu, const std::vector<std::string>& bodies) {
    const bool shown = !hiddenBodies_.contains(bodies.front());
    AddSwitch(menu, tr("Visibility"), shown, this, [this, bodies, shown]() {
        if (shown) {
            HideBodies(bodies);
            return;
        }
        auto hidden = hiddenBodies_;
        for (const auto& body : bodies) {
            hidden.erase(body);
        }
        SetHiddenBodies(std::move(hidden));
    });
    menu.addAction(tr("Isolate"), this, [this, bodies]() { IsolateBodies(bodies); });
    auto* all = menu.addAction(tr("Show All"), this, [this]() { ExecuteRegistryCommand(QStringLiteral("view.show_all")); });
    all->setEnabled(!hiddenBodies_.empty());
    menu.addSeparator();
}

void DesktopWorkspace::AddBodyDetails(QMenu& menu, const std::vector<std::string>& bodies) {
    const auto withBodies = [this, bodies](const QString& command) {
        return [this, bodies, command]() {
            std::vector<viewport::SelectionInfo> items;
            for (const auto& body : bodies) {
                items.push_back(WholeBody(body));
            }
            SelectItems(items);
            ExecuteRegistryCommand(command);
        };
    };
    const auto colors = ShownColors();
    menu.addAction(tr("Color..."), this, [this, bodies]() { ChooseColor(bodies); });
    if (std::any_of(bodies.begin(), bodies.end(), [&](const auto& body) { return colors.contains(body); })) {
        menu.addAction(tr("Clear Color"), this, [this, bodies]() { ColorBodies(bodies, {}); });
    }
    menu.addAction(tr("Measure"), this, withBodies(QStringLiteral("tools.measure")));
    menu.addAction(tr("Export..."), this, [this, bodies]() {
        ParameterDialog::RunCommand(this, [this, bodies]() { ExportBodies(tr("Export"), {}, bodies); });
    });
}

void DesktopWorkspace::AddSketchActions(QMenu& menu, const FeatureNode& sketch) {
    const auto notes = document::ReadBrowserNotes(session_);
    const std::string id = sketch.id;
    AddSwitch(menu, tr("Share Sketch"), notes.sharedSketches.contains(id), this,
              [this, id, on = !notes.sharedSketches.contains(id)]() { ShareSketch(id, on); });
    if (sketch.type == FeatureType::Sketch && !document::IsDerived(sketch)) {
        menu.addAction(tr("Redefine"), this, [this, id]() { ParameterDialog::RunCommand(this, [this, id]() { RedefineSketch(id); }); });
    }
    menu.addSeparator();
    const bool shown = document::IsSketchShown(notes, session_.ListFeatures(), id);
    AddSwitch(menu, tr("Visibility"), shown, this, [this, id, shown]() { ShowSketch(id, !shown); });
    if (sketch.type != FeatureType::Sketch) {
        return;
    }
    const bool sizes = notes.sketchDimensions.contains(id);
    AddSwitch(menu, tr("Dimension Visibility"), sizes, this, [this, id, sizes]() {
        ChangeBrowserNotes([&](auto& changed) {
            if (sizes) {
                changed.sketchDimensions.erase(id);
            } else {
                changed.sketchDimensions.insert(id);
            }
        }, sizes ? tr("The sizes of the sketch are hidden.") : tr("The sizes of the sketch are shown on the model."));
    })->setEnabled(sketch.sketch && std::any_of(sketch.sketch->constraints.begin(), sketch.sketch->constraints.end(),
                                                [](const auto& c) { return document::IsDimension(c.kind); }));
}

void DesktopWorkspace::AddPartActions(QMenu& menu, const FeatureNode& part) {
    // The commands of the ribbon work on the selected part.
    const std::string body = part.outputBodyId;
    const auto onPart = [this, body](void (DesktopWorkspace::*command)()) {
        return [this, body, command]() {
            ParameterDialog::RunCommand(this, [this, body, command]() {
                if (session_.GetBodyShape(body)) {
                    Select(WholeBody(body));
                }
                (this->*command)();
            });
        };
    };
    if (!generators::IsLibraryKey(part.componentFile)) {
        menu.addAction(tr("Open Part"), this, onPart(&DesktopWorkspace::OnOpenPart));
        menu.addAction(tr("Edit in Place"), this, onPart(&DesktopWorkspace::OnEditInPlace));
        AddLocationAction(menu, QString::fromStdString(part.componentFile));
    }
    menu.addAction(tr("Replace Part..."), this, onPart(&DesktopWorkspace::OnReplaceComponent));
    const auto grounded = part.parameters.find(document::param::kGrounded);
    const bool isGrounded = grounded != part.parameters.end() && grounded->second != 0.0;
    AddSwitch(menu, tr("Grounded"), isGrounded, this, [this, part, isGrounded]() {
        ParameterDialog::RunCommand(this, [this, part, isGrounded]() {
            FeatureNode changed = part;
            changed.parameters[document::param::kGrounded] = isGrounded ? 0.0 : 1.0;
            changed.formulas.erase(document::param::kGrounded);
            ChangeFeature(changed, isGrounded ? tr("%1 can move now, as far as its relationships let it.").arg(QString::fromStdString(part.name))
                                              : tr("%1 stays where it is.").arg(QString::fromStdString(part.name)));
        });
    });
    auto* relations = menu.addMenu(tr("Relationships"));
    for (const auto& f : session_.ListFeatures()) {
        const bool isOn = f.targetBodyId == body || f.toolBodyId == body ||
                          std::find(f.toolBodyIds.begin(), f.toolBodyIds.end(), body) != f.toolBodyIds.end();
        if (f.type != FeatureType::Constraint || !isOn) {
            continue;
        }
        const QString id = QString::fromStdString(f.id);
        const QString other = f.toolBodyIds.empty() ? NameOfPart(f.targetBodyId == body ? f.toolBodyId : f.targetBodyId) : tr("a set of parts");
        auto* action = relations->addAction(tr("%1 with %2").arg(QString::fromStdString(f.name), other), this, [this, id]() { EditFeature(id); });
        if (!f.error.empty()) {
            action->setIcon(MakeCadIcon(QStringLiteral("annotation-check"), 16));
            action->setText(tr("%1, broken").arg(action->text()));
        }
    }
    relations->setEnabled(!relations->isEmpty());
    menu.addSeparator();
}

void DesktopWorkspace::AddLocationAction(QMenu& menu, const QString& file) {
    auto* action = menu.addAction(tr("Open File Location"), this, [this, file]() {
        ParameterDialog::RunCommand(this, [this, file]() { OnOpenFileLocation(file); });
    });
    action->setObjectName(QStringLiteral("openLocationAction"));
    action->setEnabled(!file.isEmpty());
}

void DesktopWorkspace::OnOpenFileLocation(const QString& file) {
    const QString name = file.mid(file.lastIndexOf(QLatin1Char('/')) + 1);
    // On Windows, only looking at a file on a server signs in there. So the question comes before anything else.
    const std::string wanted = file.toStdString();
    const QString user = documentPath_.isEmpty() ? QDir::home().filePath(QStringLiteral("new")) : documentPath_;
    if (package::ServerOf(document::LinkedFile(ToPath(user), wanted)) != package::ServerOf(wanted)) {
        Refuse(tr("%1 is on another computer in the network that you did not want to use.").arg(name));
        return;
    }
    const QFileInfo info(PresentFile(file));
    if (!QFileInfo(info.absolutePath()).isDir()) {
        Refuse(tr("The folder of %1 is not there any more: %2").arg(name, QDir::toNativeSeparators(info.absolutePath())));
        return;
    }
    const bool isThere = info.isFile();
    if (!(openFolder_ ? openFolder_(file) : ShowInFolder(file))) {
        Refuse(tr("The folder could not be opened: %1").arg(QDir::toNativeSeparators(info.absolutePath())));
        return;
    }
    emit StatusMessage(isThere ? tr("Opened the folder of %1.").arg(name)
                               : tr("%1 is not there any more. This is the folder where it was.").arg(name));
}

void DesktopWorkspace::AddDocumentActions(QMenu& menu) {
    AddLocationAction(menu, documentPath_);
    menu.addAction(tr("Properties..."), this, [this]() { ParameterDialog::RunCommand(this, [this]() { ShowDocumentProperties(); }); });
    const auto command = [this](const QString& id) { return [this, id]() { ExecuteRegistryCommand(id); }; };
    const bool hasBodies = !session_.ListBodies().empty();
    menu.addAction(tr("Measure"), this, command(QStringLiteral("tools.measure")))->setEnabled(hasBodies);
    menu.addAction(tr("Export..."), this, command(QStringLiteral("file.export")))->setEnabled(hasBodies);
    if (IsAssembly() && !presentation_) {
        menu.addAction(tr("Update"), this, [this]() { ParameterDialog::RunCommand(this, [this]() { OnUpdateComponents(); }); });
    }
    menu.addSeparator();
    menu.addAction(tr("Expand All"), modelBrowser_, &QTreeWidget::expandAll);
    menu.addAction(tr("Collapse All"), this, [this]() {
        modelBrowser_->collapseAll();
        modelBrowser_->topLevelItem(0)->setExpanded(true);
    });
    menu.addSeparator();
}

namespace {

/// An action of a menu starts its command in this way, because a panel can be open.
auto RunLater(DesktopWorkspace* workspace, auto command) {
    return [workspace, command]() { ParameterDialog::RunCommand(workspace, command); };
}

} // namespace

void DesktopWorkspace::AddOriginActions(const std::string& datum, QMenu& menu, const QTreeWidgetItem* item) {
    if (!datum.empty()) {
        const auto datums = document::ListDatums(session_);
        const auto each = std::find_if(datums.begin(), datums.end(), [&](const auto& d) { return d.id == datum; });
        if (each != datums.end() && each->kind == document::DatumKind::Plane) {
            menu.addAction(tr("New Sketch"), this, RunLater(this, [this, datum]() {
                               SelectDatum(datum);
                               OnStartFaceSketch();
                           }));
        }
        auto* visible = menu.addAction(tr("Visibility"), this,
                                       RunLater(this, [this, datum]() { ShowDatums({datum}, !document::IsDatumShown(session_, datum)); }));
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
        menu.addAction(tr("Show Planes"), this, RunLater(this, [this, planes]() { ShowDatums(planes, true); }));
        menu.addAction(tr("Hide Planes"), this, RunLater(this, [this, planes]() { ShowDatums(planes, false); }));
        menu.addAction(tr("Show All"), this, RunLater(this, [this, all]() { ShowDatums(all, true); }));
        menu.addAction(tr("Hide All"), this, RunLater(this, [this, all]() { ShowDatums(all, false); }));
        menu.addSeparator();
    }
}

void DesktopWorkspace::AddFeatureActions(const std::optional<document::FeatureNode>& f, QMenu& menu, const QString& feature,
                                         const QTreeWidgetItem* item) {
    const bool isSketch = f->type == FeatureType::Sketch && !document::IsDerived(*f);
    menu.addAction(isSketch ? tr("Edit Sketch") : tr("Edit Feature"), this, [this, feature]() { EditFeature(feature); });
    if (!document::DrivenValuesOf(*f).empty()) {
        menu.addAction(tr("Drive..."), this, RunLater(this, [this, feature]() { DriveConstraint(feature); }))->setEnabled(!f->suppressed);
    }
    const std::string placed = item->data(0, kRoleBodyId).toString().toStdString();
    const bool hasBody = !placed.empty() && session_.GetBodyShape(placed);
    if (f->type == FeatureType::Component) {
        AddPartActions(menu, *f);
    } else if (isSketch || f->type == FeatureType::Sketch3D) {
        AddSketchActions(menu, *f);
    } else if (document::IsDerived(*f)) {
        menu.addAction(tr("Open Part"), this, RunLater(this, [this]() { OnOpenPart(); }));
        AddLocationAction(menu, QString::fromStdString(f->componentFile));
    }
    if (hasBody) {
        AddBodyActions(menu, {placed});
        AddBodyDetails(menu, {placed});
    }
    if ((item->flags() & Qt::ItemIsEditable) != 0) {
        menu.addAction(tr("Rename"), this, [this, item]() { modelBrowser_->editItem(const_cast<QTreeWidgetItem*>(item)); });
    }
    const auto chosen = ChosenFeatures(item);
    menu.addAction(tr("Add to New Folder"), this, [this, chosen]() { PutInFolder(chosen, kNewFolder); });
    if (item->parent() && item->parent()->data(0, kRoleFolder).toInt() != 0) {
        menu.addAction(tr("Take out of the Folder"), this, [this, chosen]() { PutInFolder(chosen, 0); });
    }
    menu.addSeparator();
    if (f->type == FeatureType::Component && (f->notLoaded || !f->suppressed)) {
        std::vector<std::string> parts;
        for (const auto& other : session_.ListFeatures()) {
            const bool isChosen = std::find(chosen.begin(), chosen.end(), other.id) != chosen.end();
            if (isChosen && other.type == FeatureType::Component && other.notLoaded == f->notLoaded && (other.notLoaded || !other.suppressed)) {
                parts.push_back(other.id);
            }
        }
        menu.addAction(f->notLoaded ? tr("Load Part") : tr("Unload Part"), this,
                       RunLater(this, [this, parts, load = f->notLoaded]() { SetPartsLoaded(parts, load); }))
            ->setObjectName(QStringLiteral("loadPartAction"));
    }
    auto* suppress = menu.addAction(tr("Suppress Feature"), this,
                                    RunLater(this, [this, feature]() { ToggleSuppressed(feature); }));
    suppress->setCheckable(true);
    suppress->setChecked(f->suppressed);
    menu.addAction(tr("Delete"), QKeySequence(Qt::Key_Delete), this,
                   RunLater(this, [this, feature]() { DeleteFeature(feature); }));
    menu.addSeparator();
    const auto features = session_.ListFeatures();
    const auto here = std::find_if(features.begin(), features.end(), [&](const auto& other) { return other.id == f->id; });
    const QString next = here + 1 == features.end() ? QString() : QString::fromStdString((here + 1)->id);
    menu.addAction(tr("Move End of Part Here"), this, RunLater(this, [this, next]() { MoveInHistory({}, next); }));
    if (hasBody) {
        menu.addAction(tr("Properties..."), this, RunLater(this, [this, placed]() { ShowBodyProperties(placed); }));
    }
    menu.addSeparator();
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
    QMenu menu(modelBrowser_);
    AddOriginActions(datum, menu, item);
    if (const int folder = item ? item->data(0, kRoleFolder).toInt() : 0; folder != 0) {
        menu.addAction(tr("Rename"), this, [this, item]() { modelBrowser_->editItem(const_cast<QTreeWidgetItem*>(item)); });
        menu.addAction(tr("Remove Folder"), this, [this, folder]() {
            ChangeBrowserNotes([folder](auto& notes) { std::erase_if(notes.folders, [folder](const auto& each) { return each.id == folder; }); },
                               tr("Removed the folder. What was in it stays."));
        });
        menu.addSeparator();
    }
    AddRepresentationActions(menu, item);
    commands_->clouds.AddPointCloudActions(menu, item);
    if (item && item == modelBrowser_->topLevelItem(0)) {
        AddDocumentActions(menu);
    }
    if (const auto f = session_.GetFeature(feature.toStdString())) {
        AddFeatureActions(f, menu, feature, item);
    } else if (item && item->data(0, kRoleEndOfPart).toBool()) {
        menu.addAction(tr("Move to the End"), this, RunLater(this, [this]() { MoveInHistory({}, {}); }));
        menu.addSeparator();
    } else if (item && item->data(0, kRoleConfiguration).isValid()) {
        const QString row = item->data(0, kRoleConfiguration).toString();
        menu.addAction(tr("Show in the Model"), this, RunLater(this, [this, row]() { ActivateConfiguration(row); }));
        menu.addAction(tr("Edit Table..."), this, RunLater(this, [this]() { OnShowConfigurations(); }));
        menu.addSeparator();
    } else if (const int view = item ? item->data(0, kRoleView).toInt() : 0; view != 0) {
        menu.addAction(tr("Show This View"), this, RunLater(this, [this, view]() { ShowView(view, true); }));
        menu.addAction(tr("Rename"), this, [this, item]() { modelBrowser_->editItem(const_cast<QTreeWidgetItem*>(item)); });
        menu.addAction(tr("Delete"), QKeySequence(Qt::Key_Delete), this, RunLater(this, [this, view]() { DeleteView(view); }));
        menu.addSeparator();
    } else if (const int annotation = item ? item->data(0, kRoleAnnotation).toInt() : 0; annotation != 0) {
        const auto rows = commands_->annotations.AnnotationRows();
        const bool isHidden = std::any_of(rows.begin(), rows.end(), [&](const auto& row) { return row.id == annotation && row.hidden; });
        menu.addAction(tr("Edit Annotation"), this, [this, annotation]() { commands_->annotations.OnAnnotationActivated(annotation); });
        menu.addAction(isHidden ? tr("Show") : tr("Hide"), this, RunLater(this, [this, annotation, isHidden]() {
                           commands_->annotations.HideAnnotation(annotation, !isHidden);
                       }));
        commands_->annotationViews.AddActions(menu, annotation);
        menu.addAction(tr("Delete"), QKeySequence(Qt::Key_Delete), this,
                       RunLater(this, [this, annotation]() { commands_->annotations.DeleteAnnotation(annotation); }));
        menu.addSeparator();
    } else if (const std::string body = item ? item->data(0, kRoleBodyId).toString().toStdString() : std::string(); !body.empty()) {
        // The row under the pointer, or all selected bodies when it is one of them.
        auto bodies = SelectedBodies();
        if (std::find(bodies.begin(), bodies.end(), body) == bodies.end()) {
            bodies = {body};
        }
        AddBodyActions(menu, bodies);
        if ((item->flags() & Qt::ItemIsEditable) != 0) {
            menu.addAction(tr("Rename"), this, [this, item]() { modelBrowser_->editItem(const_cast<QTreeWidgetItem*>(item)); });
        }
        if (!presentation_) {
            AddBodyDetails(menu, bodies);
            const auto features = session_.ListFeatures();
            if (!document::ComponentOfBody(features, body).component) {
                menu.addAction(tr("Material..."), this, RunLater(this, [this, bodies]() {
                                   std::vector<viewport::SelectionInfo> items;
                                   for (const auto& each : bodies) {
                                       items.push_back(WholeBody(each));
                                   }
                                   SelectItems(items);
                                   OnBodyMaterial();
                               }));
            }
        }
        menu.addAction(tr("Properties..."), this, RunLater(this, [this, body]() { ShowBodyProperties(body); }));
        menu.addSeparator();
    }
    menu.addAction(tr("Zoom All"), this, [this]() { ExecuteRegistryCommand(QStringLiteral("view.fit_all")); });
    menu.addAction(tr("Check the Model"), this, &DesktopWorkspace::OnValidate);
    menu.exec(modelBrowser_->viewport()->mapToGlobal(at));
}

} // namespace spark3d::ui::desktop
