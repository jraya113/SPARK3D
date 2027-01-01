// What a click in the 3D view can select, the lists for choosing something that lies behind, and the
// rules that select what belongs with an item.
#include "app_options.hpp"
#include "assemble_tool.hpp"
#include "edge_chain.hpp"
#include "move_tool.hpp"
#include "parameter_dialog.hpp"
#include "section_tool.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/related_parts.hpp"
#include "spark3d/kernel/related_items.hpp"
#include "spark3d/kernel/shape_placement.hpp"
#include "spark3d/ui/desktop/cad_icons.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QComboBox>
#include <QCursor>
#include <QGuiApplication>
#include <QLabel>
#include <QMenu>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>

#include <algorithm>
#include <iterator>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using document::FeatureType;
using viewport::SelectionFilter;
using viewport::SelectionInfo;
using viewport::SelectionKind;

namespace {

constexpr int kFeatures = -1;       // In the filter list. The 3D view itself knows no features.
constexpr int kMostListed = 20;     // In the menu of Select Other
constexpr int kOfferDistance = 60;  // Pixels. The offer goes away when the pointer goes farther.

SelectionInfo BodyItem(const std::string& id) {
    return {SelectionKind::Body, id, {}, -1, id};
}

bool Holds(const std::vector<SelectionInfo>& items, const SelectionInfo& item) {
    return std::find(items.begin(), items.end(), item) != items.end();
}

std::vector<SelectionInfo> FacesAt(const document::ICommandSession& session, const std::string& body, const std::vector<int>& indices) {
    std::vector<SelectionInfo> out;
    for (const auto& face : session.ListFaces(body)) {
        if (std::find(indices.begin(), indices.end(), face.currentIndex) != indices.end()) {
            out.push_back({SelectionKind::Face, body, face.id, face.currentIndex, face.id});
        }
    }
    return out;
}

std::vector<SelectionInfo> EdgesAt(const document::ICommandSession& session, const std::string& body, const std::vector<int>& indices) {
    std::vector<SelectionInfo> out;
    for (const auto& edge : session.ListEdges(body)) {
        if (std::find(indices.begin(), indices.end(), edge.currentIndex) != indices.end()) {
            out.push_back({SelectionKind::Edge, body, edge.id, edge.currentIndex, edge.id});
        }
    }
    return out;
}

/// All faces that a feature made.
std::vector<SelectionInfo> FacesOf(const document::ICommandSession& session, const std::string& body, const std::string& feature) {
    std::vector<SelectionInfo> out;
    for (const auto& face : session.ListFaces(body)) {
        if (document::MakerOf(session, body, face.id) == feature) {
            out.push_back({SelectionKind::Face, body, face.id, face.currentIndex, face.id});
        }
    }
    return out;
}

std::string SourceOf(const document::ICommandSession& session, const SelectionInfo& face) {
    return document::MakerOf(session, face.bodyId, face.subId);
}

} // namespace

// --- The selection filter ---

QComboBox* DesktopWorkspace::MakeFilterChoice(QWidget* parent) {
    filterChoice_ = new QComboBox(parent);
    filterChoice_->setObjectName(QStringLiteral("selectionFilter"));
    const auto add = [this](const QString& text, SelectionFilter filter) { filterChoice_->addItem(text, static_cast<int>(filter)); };
    add(tr("Everything"), SelectionFilter::Everything);
    add(tr("Faces and Edges"), SelectionFilter::FacesAndEdges);
    add(tr("Faces"), SelectionFilter::Faces);
    add(tr("Edges"), SelectionFilter::Edges);
    add(tr("Corner Points"), SelectionFilter::Vertices);
    add(tr("Sketches"), SelectionFilter::Sketches);
    filterChoice_->addItem(tr("Features"), kFeatures);
    add(tr("Bodies"), SelectionFilter::Bodies);
    filterChoice_->setToolTip(tr("What a click in the 3D view selects"));
    connect(filterChoice_, &QComboBox::currentIndexChanged, this, [this]() {
        if (viewport_ && !ParameterDialog::Current() && !choosingPlane_) {
            viewport_->SetSelectionFilter(ChosenFilter());
        }
    });
    return filterChoice_;
}

bool DesktopWorkspace::SelectsFeatures() const {
    return filterChoice_->currentData().toInt() == kFeatures && !ParameterDialog::Current() && !choosingPlane_ && !OnTablet();
}

SelectionFilter DesktopWorkspace::ChosenFilter() const {
    const int chosen = filterChoice_->currentData().toInt();
    return chosen == kFeatures ? SelectionFilter::Faces : static_cast<SelectionFilter>(chosen);
}

std::vector<SelectionInfo> DesktopWorkspace::WithWholeFeatures(const std::vector<SelectionInfo>& items) const {
    // A click with Ctrl on a selected feature takes out one of its faces, and then the others go too.
    std::set<std::pair<std::string, std::string>> dropped;
    for (const auto& before : wholeFeatures_) {
        if (!Holds(items, before)) {
            dropped.insert({before.bodyId, SourceOf(session_, before)});
        }
    }
    std::vector<SelectionInfo> out;
    for (const auto& item : items) {
        if (item.kind != SelectionKind::Face || Holds(out, item)) {
            continue;
        }
        const std::string feature = SourceOf(session_, item);
        if (Holds(wholeFeatures_, item) && dropped.contains({item.bodyId, feature})) {
            continue;
        }
        for (auto& face : FacesOf(session_, item.bodyId, feature)) {
            if (!Holds(out, face)) {
                out.push_back(std::move(face));
            }
        }
    }
    return out;
}

void DesktopWorkspace::UpdateBodyDrags() {
    if (viewport_ && !OnTablet()) {
        const bool alone = !ParameterDialog::Current() && !assembleTool_->IsRunning();
        const bool movesParts = HasComponents() && (Options().dragParts || moveTool_->IsRunning());
        viewport_->SetBodiesDraggable(formDrag_ != nullptr || (alone && (exploded_.on || movesParts)));
    }
}

// --- Several items at once ---

void DesktopWorkspace::SelectItems(const std::vector<SelectionInfo>& items) {
    pickedByMouse_ = false;
    if (viewport_) {
        viewport_->SetSelectedItems(items); // Reports back through SelectionChanged
        return;
    }
    selectedItems_ = items;
    ShowSelection(items.empty() ? SelectionInfo{} : items.back());
}

void DesktopWorkspace::SelectAlso(const std::vector<SelectionInfo>& items) {
    // What was selected last stays the last one, so that the next rule starts from it again.
    std::vector<SelectionInfo> all = selectedItems_;
    for (const auto& item : items) {
        if (!Holds(all, item)) {
            all.push_back(item);
        }
    }
    if (const auto last = std::find(all.begin(), all.end(), selection_); last != all.end()) {
        std::rotate(last, last + 1, all.end());
    }
    SelectItems(all);
}

QString DesktopWorkspace::ItemName(const SelectionInfo& item) const {
    const auto named = [this](const std::string& id) {
        const auto feature = session_.GetFeature(id);
        return QString::fromStdString(feature && !feature->name.empty() ? feature->name : id);
    };
    const auto withSize = [this, &item](const QString& text) {
        const QString size = viewport::ShortSize(session_, item);
        return size.isEmpty() ? text : tr("%1, %2").arg(text, size);
    };
    const auto features = session_.ListFeatures();
    const auto* component = document::ComponentOfBody(features, item.bodyId).component;
    const QString body = NameOfPart(item.bodyId);
    switch (item.kind) {
    case SelectionKind::None: return {};
    case SelectionKind::Body: return body;
    case SelectionKind::Sketch: return named(item.bodyId);
    case SelectionKind::Vertex: return tr("Corner point of %1").arg(body);
    case SelectionKind::Area: return tr("Profile");
    case SelectionKind::Datum: return QString::fromStdString(item.label);
    case SelectionKind::Face: {
        const std::string source = component ? std::string() : SourceOf(session_, item);
        return withSize(tr("Face of %1").arg(source.empty() ? body : named(source)));
    }
    case SelectionKind::Edge: return withSize(tr("Edge of %1").arg(body));
    }
    return {};
}

// --- Select Other ---

void DesktopWorkspace::ShowSelectOther(const QPoint& inView, const QPoint& globalPos) {
    if (!viewport_) {
        return;
    }
    auto items = viewport_->ItemsUnder(inView.x(), inView.y(), viewport_->CurrentSelectionFilter());
    if (items.empty()) {
        emit StatusMessage(tr("There is nothing to select here."));
        return;
    }
    if (items.size() > kMostListed) {
        items.resize(kMostListed);
    }
    if (!otherMenu_) {
        otherMenu_ = new QMenu(this);
        otherMenu_->setObjectName(QStringLiteral("selectOtherMenu"));
        connect(otherMenu_, &QMenu::aboutToHide, this, [this]() {
            if (viewport_) {
                viewport_->Preselect({});
            }
        });
    }
    otherMenu_->clear();
    for (const auto& item : items) {
        const char* icon = item.kind == SelectionKind::Edge     ? "select-edge"
                           : item.kind == SelectionKind::Vertex ? "work-point"
                           : item.kind == SelectionKind::Sketch ? "sketch"
                           : item.kind == SelectionKind::Body   ? "part"
                                                                : "select-face";
        auto* action = otherMenu_->addAction(MakeCadIcon(QString::fromLatin1(icon), 16), ItemName(item));
        connect(action, &QAction::hovered, this, [this, item]() { viewport_->Preselect(item); });
        connect(action, &QAction::triggered, this, [this, item]() {
            viewport_->Preselect({});
            viewport_->ClickItem(item);
        });
    }
    otherMenu_->popup(globalPos);
}

void DesktopWorkspace::WaitForPause(const QPoint& inView) {
    if (!pauseTimer_) {
        pauseTimer_ = new QTimer(this);
        pauseTimer_->setSingleShot(true);
        connect(pauseTimer_, &QTimer::timeout, this, &DesktopWorkspace::OfferSelectOther);
        otherButton_ = new QToolButton(viewportHost_);
        otherButton_->setObjectName(QStringLiteral("selectOtherButton"));
        otherButton_->setToolTip(tr("Select Other: lists everything under the pointer"));
        otherButton_->setFocusPolicy(Qt::NoFocus);
        otherButton_->setIcon(MakeCadIcon(QStringLiteral("select-other"), 18));
        otherButton_->setIconSize(QSize(18, 18));
        otherButton_->hide();
        connect(otherButton_, &QToolButton::clicked, this, [this]() {
            otherButton_->hide();
            ShowSelectOther(restedAt_, viewport_->mapToGlobal(restedAt_) + QPoint(12, 12));
        });
    }
    if (otherButton_->isVisible() && (inView - restedAt_).manhattanLength() < kOfferDistance) {
        return; // The pointer is on its way to the button.
    }
    otherButton_->hide();
    restedAt_ = inView;
    if (Options().selectOtherPause > 0) {
        pauseTimer_->start(Options().selectOtherPause);
    }
}

void DesktopWorkspace::StopPause() {
    if (pauseTimer_) {
        pauseTimer_->stop();
        otherButton_->hide();
    }
}

void DesktopWorkspace::OfferSelectOther() {
    if (!viewport_ || inSketch_ || IsToolRunning() || viewport_->CurrentNavigationTool() != viewport::NavigationTool::None ||
        viewport_->ItemsUnder(restedAt_.x(), restedAt_.y(), viewport_->CurrentSelectionFilter()).size() < 2) {
        return;
    }
    const QPoint at = viewport_->mapTo(viewportHost_, restedAt_) + QPoint(16, -34);
    otherButton_->adjustSize();
    otherButton_->move(std::clamp(at.x(), 0, std::max(0, viewportHost_->width() - otherButton_->width())),
                       std::clamp(at.y(), 0, std::max(0, viewportHost_->height() - otherButton_->height())));
    otherButton_->show();
    otherButton_->raise();
}

// --- A double-click ---

void DesktopWorkspace::OnItemActivated(const SelectionInfo& item) {
    if (ParameterDialog::Current() || inSketch_ || choosingPlane_ || IsToolRunning()) {
        return;
    }
    miniToolbar_->hide();
    StopPause();
    const auto features = session_.ListFeatures();
    QString feature;
    if (item.kind == SelectionKind::Sketch) {
        feature = QString::fromStdString(item.bodyId);
    } else if (document::ComponentOfBody(features, item.bodyId).component) {
        QTimer::singleShot(0, this, [this]() { ExecuteRegistryCommand(QStringLiteral("asm.open_part")); });
        return;
    } else if (item.kind == SelectionKind::Edge) {
        auto* chain = findChild<EdgeChain*>();
        chain = chain ? chain : new EdgeChain(session_, this);
        SelectItems(chain->Next(item, QGuiApplication::keyboardModifiers().testFlag(Qt::ShiftModifier)));
        return;
    } else {
        feature = FeatureOfSelection();
    }
    if (feature.isEmpty()) {
        emit StatusMessage(tr("This has no values to edit."));
        return;
    }
    // The panel must not open while the view still handles the click.
    QTimer::singleShot(0, this, [this, feature]() { EditFeature(feature); });
}

// --- Rules ---

QAction* DesktopWorkspace::Add(const char* name, const QString& text, std::function<void()> run, const QMenu& menu) {
    auto* action = menu.addAction(text);
    action->setObjectName(QString::fromLatin1(name));
    connect(action, &QAction::triggered, this, std::move(run));
    return action;
}

void DesktopWorkspace::AddMenuCommands(const ParameterDialog* panel, QMenu& menu) {
    if (!panel) {
        menu.addSeparator();
        Add("select.bodies", tr("By Size, Position or Relationship..."), [this]() { ExecuteRegistryCommand(QStringLiteral("select.bodies")); }, menu);
        Add("select.all", tr("All Bodies"), [this]() {
            std::vector<SelectionInfo> all;
            for (const auto& body : session_.ListBodies()) {
                if (!hiddenBodies_.contains(body.id)) {
                    all.push_back(BodyItem(body.id));
                }
            }
            SelectItems(all); }, menu);
    } else if (menu.isEmpty()) {
        Add("select.nothing", tr("Select an item first"), []() {}, menu)->setEnabled(false);
    }
}

void DesktopWorkspace::FillSelectMenu(QMenu& menu) {
    menu.clear();
    const auto* panel = ParameterDialog::Current();
    const auto* field = panel ? panel->ActiveField() : nullptr;
    const auto fits = [&](SelectionKind kind) { return !panel || (field && field->many && field->Takes(kind)); };
    /// Adds what `rule` finds for each selected item of this kind.
    const auto addRule = [&](const char* name, const QString& text, SelectionKind of, auto rule) {
        Add(name, text, [this, of, rule]() {
            std::vector<SelectionInfo> found;
            for (const auto& item : selectedItems_) {
                if (item.kind == of) {
                    const auto more = rule(item);
                    found.insert(found.end(), more.begin(), more.end());
                }
            }
            SelectAlso(found); }, menu);
    };
    /// A rule of the kernel, which knows faces and edges by their number.
    const auto addShapeRule = [&](const char* name, const QString& text, bool faces, std::vector<int> (*rule)(const kernel::Shape&, int)) {
        addRule(name, text, faces ? SelectionKind::Face : SelectionKind::Edge, [this, faces, rule](const SelectionInfo& item) {
            const auto shape = session_.GetBodyShape(item.bodyId);
            const auto index = faces ? session_.ResolveFaceIndex(item.bodyId, item.subId) : session_.ResolveEdgeIndex(item.bodyId, item.subId);
            const auto found = shape && index ? rule(shape.value, *index) : std::vector<int>{};
            return faces ? FacesAt(session_, item.bodyId, found) : EdgesAt(session_, item.bodyId, found);
        });
    };

    if (selection_.kind == SelectionKind::Face && fits(SelectionKind::Face)) {
        addShapeRule("select.tangentFaces", tr("Tangent Faces"), true, kernel::TangentFaces);
        addShapeRule("select.pocket", tr("Whole Pocket, Hole or Boss"), true, kernel::PocketFaces);
        addShapeRule("select.neighbors", tr("Neighboring Faces"), true, kernel::NeighborFaces);
        addShapeRule("select.sameFaces", tr("Faces of the Same Size"), true, kernel::SameSizeFaces);
        addRule("select.featureFaces", tr("All Faces of the Feature"), SelectionKind::Face, [this](const SelectionInfo& item) {
            return FacesOf(session_, item.bodyId, SourceOf(session_, item));
        });
        const auto faces = SelectedIds();
        if (faces.size() > 1) {
            Add(
                "select.region", tr("Region up to the Other Selected Faces"), [this]() { SelectRegion(); }, menu)
                ->setToolTip(tr("Starts at the face selected last"));
        }
        if (!panel) {
            Add("select.faceEdges", tr("Edges of the Face"), [this]() {
                std::vector<SelectionInfo> edges;
                for (const auto& item : selectedItems_) {
                    const auto shape = session_.GetBodyShape(item.bodyId);
                    const auto index = session_.ResolveFaceIndex(item.bodyId, item.subId);
                    if (item.kind == SelectionKind::Face && shape && index) {
                        for (auto& edge : EdgesAt(session_, item.bodyId, kernel::EdgesOfFace(shape.value, *index))) {
                            if (!Holds(edges, edge)) {
                                edges.push_back(std::move(edge));
                            }
                        }
                    }
                }
                SelectItems(edges); }, menu);
        }
    } else if (selection_.kind == SelectionKind::Edge && fits(SelectionKind::Edge)) {
        addShapeRule("select.tangentEdges", tr("Tangent Edges"), false, kernel::TangentEdges);
        const auto shape = session_.GetBodyShape(selection_.bodyId);
        const auto index = session_.ResolveEdgeIndex(selection_.bodyId, selection_.subId);
        const auto loops = shape && index ? kernel::EdgeLoops(shape.value, *index) : std::vector<std::vector<int>>{};
        for (std::size_t i = 0; i < loops.size(); ++i) {
            const auto loop = EdgesAt(session_, selection_.bodyId, loops[i]);
            auto* action = Add(
                i == 0 ? "select.loop" : "select.otherLoop", i == 0 ? tr("Loop of Edges") : tr("Loop of Edges on the Other Side"),
                [this, loop]() { SelectAlso(loop); }, menu);
            action->setVisible(loop.size() > 1);
        }
        addShapeRule("select.sameEdges", tr("Edges of the Same Size"), false, kernel::SameSizeEdges);
    } else if (selection_.kind == SelectionKind::Body && fits(SelectionKind::Body)) {
        using BodyRule = std::vector<std::string> (*)(const document::ICommandSession&, std::string_view);
        const auto addBodyRule = [&](const char* name, const QString& text, BodyRule rule) {
            addRule(name, text, SelectionKind::Body, [this, rule](const SelectionInfo& item) {
                std::vector<SelectionInfo> bodies;
                for (const auto& id : rule(session_, item.bodyId)) {
                    bodies.push_back(BodyItem(id));
                }
                return bodies;
            });
        };
        addBodyRule("select.sameShape", tr("Bodies of the Same Shape"), document::SameShapeBodies);
        addBodyRule("select.sameVolume", tr("Bodies of the Same Volume"), document::SameVolumeBodies);
        const auto features = session_.ListFeatures();
        if (document::ComponentOfBody(features, selection_.bodyId).component) {
            addBodyRule("select.samePart", tr("Every Place of This Part"), document::SamePartBodies);
            addBodyRule("select.joined", tr("Parts Joined to This One"), document::JoinedBodies);
        }
    }
    AddMenuCommands(panel, menu);
}

void DesktopWorkspace::SelectRegion() {
    const auto shape = session_.GetBodyShape(selection_.bodyId);
    const auto start = session_.ResolveFaceIndex(selection_.bodyId, selection_.subId);
    std::vector<int> boundary;
    for (const auto& id : SelectedIds()) {
        if (const auto index = session_.ResolveFaceIndex(selection_.bodyId, id); index && id != selection_.subId) {
            boundary.push_back(*index);
        }
    }
    if (shape && start) {
        SelectAlso(FacesAt(session_, selection_.bodyId, kernel::RegionFaces(shape.value, *start, boundary)));
    }
}

void DesktopWorkspace::OnSelectMore() {
    if (!moreMenu_) {
        moreMenu_ = new QMenu(this);
        moreMenu_->setObjectName(QStringLiteral("selectMoreMenu"));
        moreMenu_->setToolTipsVisible(true);
    }
    FillSelectMenu(*moreMenu_);
    moreMenu_->popup(QCursor::pos());
}

void DesktopWorkspace::OnSelectBodies() {
    if (!RequireBodies()) {
        return;
    }
    enum Rule { Size, Near, Joined, SamePart, SameShape, SameVolume };
    ParameterDialog panel(tr("Select Bodies"), this);
    PickField wanted;
    wanted.kinds = {SelectionKind::Body};
    wanted.request = tr("Select the body to start from");
    if (selection_.kind == SelectionKind::Body || selection_.kind == SelectionKind::Face || selection_.kind == SelectionKind::Edge) {
        wanted.items = {BodyItem(selection_.bodyId)};
    }
    auto* from = panel.AddPickField(QStringLiteral("body"), tr("Body:"), wanted);
    auto* rule = panel.AddChoice(QStringLiteral("rule"), tr("Select:"),
                                 {tr("By size"), tr("Near the body"), tr("Joined to the body"), tr("The same part"), tr("The same shape"),
                                  tr("The same volume")});
    double largest = 0.0;
    for (const auto& body : session_.ListBodies()) {
        largest = std::max({largest, body.bounds.SizeX(), body.bounds.SizeY(), body.bounds.SizeZ()});
    }
    auto* shortest = panel.AddLength(QStringLiteral("shortest"), tr("Longest side from:"), 0.0, 0.0, 1.0e6);
    auto* longest = panel.AddLength(QStringLiteral("longest"), tr("to:"), largest, 0.0, 1.0e6);
    auto* distance = panel.AddLength(QStringLiteral("distance"), tr("Distance up to:"), 0.0, 0.0, 1.0e6);
    panel.SetSection(ParameterDialog::Section::Output);
    auto* note = panel.AddNote(QStringLiteral("found"));
    std::vector<std::string> found;
    const auto look = [&]() {
        const int chosen = rule->currentIndex();
        panel.SetShown(from->button, chosen != Size);
        panel.SetShown(shortest, chosen == Size);
        panel.SetShown(longest, chosen == Size);
        panel.SetShown(distance, chosen == Near);
        const std::string body = from->BodyId();
        found = chosen == Size         ? document::BodiesBySize(session_, shortest->value(), longest->value())
                : body.empty()         ? std::vector<std::string>{}
                : chosen == Near       ? document::BodiesNear(session_, body, distance->value())
                : chosen == Joined     ? document::JoinedBodies(session_, body)
                : chosen == SamePart   ? document::SamePartBodies(session_, body)
                : chosen == SameShape  ? document::SameShapeBodies(session_, body)
                                       : document::SameVolumeBodies(session_, body);
        std::erase_if(found, [this](const auto& id) { return hiddenBodies_.contains(id); });
        note->setText(found.size() == 1 ? tr("1 body fits.") : tr("%1 bodies fit.").arg(found.size()));
    };
    connect(&panel, &ParameterDialog::ValueChanged, note, look);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
    look();
    const bool accepted = panel.Run();
    ResetPicking();
    if (accepted) {
        std::vector<SelectionInfo> items;
        for (const auto& id : found) {
            items.push_back(BodyItem(id));
        }
        SelectItems(items);
        if (items.empty()) {
            emit StatusMessage(tr("No body fits."));
        }
    }
}

bool DesktopWorkspace::RunSelectCommand(const std::string& id) {
    if (id == "select.other") {
        if (viewport_) {
            const QPoint at = viewport_->mapFromGlobal(QCursor::pos());
            ShowSelectOther(menuAt_.value_or(at), viewport_->mapToGlobal(menuAt_.value_or(at)));
        }
    } else if (id == "select.more") {
        OnSelectMore();
    } else {
        return false;
    }
    return true;
}

} // namespace spark3d::ui::desktop
