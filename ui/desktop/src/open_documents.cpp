#ifdef SPARK3D_HAS_ASSISTANT
#include "assistant_files.hpp"
#endif
#include "disk_changes.hpp"
#include "document_address.hpp"
#include "document_window.hpp"
#include "drawing_canvas.hpp"
#include "drawing_file_models.hpp"
#include "drawing_panel.hpp"
#include "file_contents.hpp"
#include "file_path.hpp"
#include "material_catalog.hpp"
#include "own_files.hpp"
#include "part_parameter_controller.hpp"
#include "part_parameter_host.hpp"
#include "parameter_dialog.hpp"
#include "picked_file.hpp"
#include "recovery_store.hpp"
#include "render_settings.hpp"
#include "rocket_panel.hpp"
#include "section_tool.hpp"
#include "stale_documents.hpp"
#ifdef SPARK3D_HAS_SIMULATION
#include "simulation.hpp"
#endif

#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <QAction>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QStyle>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QWheelEvent>

#include <algorithm>
#include <iterator>
#include <set>
#include <utility>

// Several documents can be open, each with a tab at the bottom of the window. The workspace and the
// session only hold the one that is shown. The others are set aside whole, with their undo steps.
namespace spark3d::ui::desktop {

namespace {

/// The tabs in a row that scrolls to the shown one when they do not fit into the window.
class TabStrip final : public QScrollArea {
public:
    TabStrip(QToolBar* tabs, QWidget* parent) : QScrollArea(parent) {
        setObjectName(QStringLiteral("documentTabStrip"));
        setFrameShape(QFrame::NoFrame);
        setFocusPolicy(Qt::NoFocus);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        setWidget(tabs);
    }
    void Follow(QWidget* tab) {
        shown_ = tab;
        Later();
    }
    [[nodiscard]] QSize sizeHint() const override { return widget()->sizeHint(); }
    [[nodiscard]] QSize minimumSizeHint() const override { return {0, widget()->sizeHint().height()}; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (watched == widget() && event->type() == QEvent::LayoutRequest) {
            Later(); // A tab came, went or has another text.
        }
        return QScrollArea::eventFilter(watched, event);
    }
    void resizeEvent(QResizeEvent* event) override {
        QScrollArea::resizeEvent(event);
        Later();
    }
    void wheelEvent(QWheelEvent* event) override {
        const QPoint by = event->angleDelta();
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - (by.y() != 0 ? by.y() : by.x()));
        event->accept();
    }

private:
    void Later() {
        if (!std::exchange(isWaiting_, true)) {
            QMetaObject::invokeMethod(this, [this]() { Arrange(); }, Qt::QueuedConnection);
        }
    }
    void Arrange() {
        isWaiting_ = false;
        widget()->resize(widget()->sizeHint());
        widget()->layout()->activate();
        updateGeometry();
        if (shown_) {
            const int left = shown_->mapTo(widget(), QPoint()).x();
            auto* bar = horizontalScrollBar();
            if (left < bar->value() || shown_->width() >= viewport()->width()) {
                bar->setValue(left);
            } else if (const int right = left + shown_->width(); right > bar->value() + viewport()->width()) {
                bar->setValue(right - viewport()->width());
            }
        }
    }

    QPointer<QWidget> shown_;
    bool isWaiting_ = false;
};

} // namespace

struct DesktopWorkspace::OpenDocument {
    QToolButton* tab = nullptr;
    QToolButton* close = nullptr;
    QAction* place = nullptr; // Of the tab in the toolbar, with its cross
    bool isModified = false;      // While it is set aside
    bool hasOldParts = false;     // Files of its parts can have changed since it was set aside

    // Exchanged with the members of the workspace that have the same names. Empty while it is shown.
    std::unique_ptr<document::SetAsideDocument> content;
    std::optional<std::map<QString, bool>> openRows; // Of the model browser
    ExplodedView exploded;
    QString savedExploded;
    std::optional<Presentation> presentation;
    bool isRecovered = false;
    bool isReplaceable = true;
    QString recoveryKey;
    QStringList returnTo;
    std::shared_ptr<const Surroundings> surroundings;
    DocumentView documentView;
    DocumentView savedDocumentView;
    std::optional<ViewCenter> viewLock;
    std::string lastSketchId;
    int selectedAnnotation = 0;
#ifdef SPARK3D_HAS_SIMULATION
    Simulation::Content simulation;
#endif
    std::string unusedSimulation;
    drawing::DrawingEditor drawing;
    std::uint64_t savedDrawingId = 0;
    bool drawingStarted = false;
    std::optional<DrawingCanvas::Look> sheetLook; // For the time that another document is shown
    std::shared_ptr<DrawingFile> drawingFile;
    std::optional<electronics::Device> device;
    std::string boardRecord;
    std::string circuitSetup;
    std::string savedCircuitSetup;
    std::string wiring;
    std::string savedWiring;
    std::string aircraftData;
    std::string savedAircraftData;
    std::shared_ptr<const RenderSettings> render = std::make_shared<const RenderSettings>();
    std::shared_ptr<const RenderSettings> savedRender = render;
    std::string rocketSetup;
    std::string savedRocketSetup;
    materials::Material material = *materials::Find("Generic");
    std::optional<materials::Material> documentMaterial;
    std::vector<materials::Material> materialsInFile;
    bool showsCenterOfMass = false;
    std::set<std::string> hiddenBodies;
    std::pair<int, std::set<std::string>> takenView;
    std::set<int> openEnvironments;
    bool isAssembly = false;
    bool partColors = false;
    QString appearanceId = QStringLiteral("default");
    materials::Material savedMaterial = material;
    QString savedAppearanceId = appearanceId;
    QString path;
    QString name;
    QString sheetPath;
    QString savedSheetPath;
    QByteArray sheetContent;
    std::set<std::string> sheetNames;
    std::uint64_t savedContentId = 0;
    viewport::ObjectVisibility objectVisibility;
    std::optional<viewport::CameraState> camera;
    std::optional<viewport::SectionView> section;
    DocumentPicture picture; // For the time that another document is worked on
};

DocumentPicture DesktopWorkspace::PictureOfAside(const OpenDocument& document) { return document.picture; }

std::pair<QToolButton*, QToolButton*> DesktopWorkspace::ButtonsOf(const OpenDocument& document) { return {document.tab, document.close}; }

void DesktopWorkspace::BuildDocumentTabs() {
    auto* bar = new QToolBar(tr("Document Tabs"), this);
    bar->setObjectName(QStringLiteral("documentBar"));
    bar->setMovable(false);
    bar->setFloatable(false);
    documentTabs_ = new QToolBar(bar);
    documentTabs_->setObjectName(QStringLiteral("documentTabs"));
    homeTab_ = new QToolButton(bar);
    homeTab_->setObjectName(QStringLiteral("homeTab"));
    homeTab_->setText(tr("Home"));
    homeTab_->setCheckable(true);
    homeTab_->setFocusPolicy(Qt::NoFocus);
    bar->addWidget(homeTab_);
    connect(homeTab_, &QToolButton::clicked, this, [this]() { ShowHome(true); });
    modelControls_.push_back(homeTab_);
    // Lists all documents, because the tabs of many do not fit into the window.
    auto* all = new QToolButton(bar);
    all->setObjectName(QStringLiteral("documentList"));
    all->setText(tr("Open"));
    all->setToolTip(tr("Shows a list of all open documents"));
    all->setPopupMode(QToolButton::InstantPopup);
    all->setFocusPolicy(Qt::NoFocus);
    auto* list = new QMenu(all);
    all->setMenu(list);
    bar->addWidget(all);
    tabStrip_ = new TabStrip(documentTabs_, bar);
    bar->addWidget(tabStrip_);
    modelControls_.push_back(all);
    connect(list, &QMenu::aboutToShow, this, [this, list]() {
        list->clear();
        for (const auto& document : documents_) {
            QString name = document->tab->text();
            auto* entry = list->addAction(document->tab->icon(), name.replace(QLatin1Char('&'), QStringLiteral("&&")));
            entry->setCheckable(true);
            entry->setChecked(document == shown_);
            const std::weak_ptr<OpenDocument> weak = document;
            connect(entry, &QAction::triggered, this, [this, weak]() {
                ParameterDialog::RunCommand(this, [this, weak]() {
                    if (const auto wanted = weak.lock()) {
                        ShowDocument(wanted);
                    }
                });
            });
        }
    });
    BuildReturnButton();
    const auto partsOfShown = [this]() {
        std::set<std::shared_ptr<const document::ComponentPart>> parts;
        for (const auto& f : session_.ListFeatures()) {
            if (f.component && !f.notLoaded) {
                parts.insert(f.component);
            }
        }
        return StaleDocuments::Parts(parts.begin(), parts.end());
    };
    auto* stale = new StaleDocuments(components_, partsOfShown, *findChild<QToolButton*>(QStringLiteral("localUpdateButton")), this);
    new DiskChanges(this);
    PartParameterHost::Build(*this);
    connect(this, &DesktopWorkspace::DocumentMutated, stale, &StaleDocuments::CheckSoon);
    AddDocumentTab();
    shown_ = documents_.front();
    recoveryKey_ = NextRecoveryKey();
    MarkShownTab();
    addToolBar(Qt::BottomToolBarArea, bar);

    const auto step = [this](const QKeySequence& keys, std::size_t by) {
        auto* shortcut = new QShortcut(keys, this);
        connect(shortcut, &QShortcut::activated, this, [this, by]() {
            ParameterDialog::RunCommand(this, [this, by]() {
                const auto at = std::find(documents_.begin(), documents_.end(), shown_) - documents_.begin();
                ShowDocument(documents_[(static_cast<std::size_t>(at) + documents_.size() + by) % documents_.size()]);
            });
        });
    };
    constexpr auto kBack = static_cast<std::size_t>(-1);
    step(QKeySequence(Qt::CTRL | Qt::Key_PageDown), 1);
    step(QKeySequence(Qt::CTRL | Qt::Key_Tab), 1);
    step(QKeySequence(Qt::CTRL | Qt::Key_PageUp), kBack);
    step(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Tab), kBack);
}

QString DesktopWorkspace::NextRecoveryKey() {
    return QStringLiteral("document-%1").arg(++recoveryCounter_);
}

std::shared_ptr<DesktopWorkspace::OpenDocument> DesktopWorkspace::AddDocumentTab() {
    auto document = std::make_shared<OpenDocument>();
    document->recoveryKey = NextRecoveryKey();
    document->tab = new QToolButton(documentTabs_);
    document->tab->setIconSize(QSize(16, 16));
    document->tab->setProperty("closable", true); // Leaves room for the cross.
    document->tab->setCheckable(true);
    document->close = new QToolButton(document->tab);
    document->close->setFixedSize(18, 18);
    auto* inside = new QHBoxLayout(document->tab);
    inside->setContentsMargins(0, 0, 6, 0);
    inside->addWidget(document->close, 0, Qt::AlignRight | Qt::AlignVCenter);
    document->close->setObjectName(QStringLiteral("closeDocumentTab"));
    document->close->setText(QStringLiteral("×"));
    document->close->setToolTip(tr("Close this document"));
    for (auto* button : {document->tab, document->close}) {
        button->setFocusPolicy(Qt::NoFocus);
    }
    document->place = documentTabs_->addWidget(document->tab);
    const std::weak_ptr<OpenDocument> weak = document;
    connect(document->tab, &QToolButton::clicked, this, [this, weak]() {
        MarkShownTab(); // The click has checked the button, but the document can still refuse.
        ParameterDialog::RunCommand(this, [this, weak]() {
            if (const auto wanted = weak.lock()) {
                ShowDocument(wanted);
            }
        });
    });
    connect(document->close, &QToolButton::clicked, this, [this, weak]() {
        ParameterDialog::RunCommand(this, [this, weak]() {
            if (const auto wanted = weak.lock(); wanted && ShowDocument(wanted)) {
                // The click is not over yet, and this deletes the button.
                QMetaObject::invokeMethod(this, [this]() { OnCloseDocument(); }, Qt::QueuedConnection);
            }
        });
    });
    documents_.push_back(document);
    return document;
}

void DesktopWorkspace::MarkShownTab() {
    for (const auto& document : documents_) {
        const bool isShown = document == shown_;
        document->tab->setObjectName(isShown ? QStringLiteral("documentTab") : QStringLiteral("otherDocumentTab"));
        document->tab->setChecked(isShown && !homeTab_->isChecked());
    }
    activeDocTab_ = shown_->tab;
    if (auto* stale = findChild<StaleDocuments*>()) {
        stale->Show(shown_->tab);
    }
    static_cast<TabStrip*>(tabStrip_)->Follow(shown_->tab);
}

void DesktopWorkspace::SetShownTabVisible(bool visible) {
    shown_->place->setVisible(visible);
}

void DesktopWorkspace::RemoveDocumentTab(const std::shared_ptr<OpenDocument>& document) {
    documentTabs_->removeAction(document->place);
    document->place->deleteLater(); // With its buttons
    std::erase(documents_, document);
}

void DesktopWorkspace::ExchangeDocument(OpenDocument& with) {
    using std::swap;
    with.content = session_.Exchange(std::move(with.content));
    browserRows_ = std::exchange(with.openRows, OpenRows());
    swap(exploded_, with.exploded);
    swap(savedExploded_, with.savedExploded);
    swap(presentation_, with.presentation);
    swap(isRecovered_, with.isRecovered);
    swap(isReplaceable_, with.isReplaceable);
    swap(recoveryKey_, with.recoveryKey);
    swap(returnTo_, with.returnTo);
    swap(surroundings_, with.surroundings);
    swap(documentView_, with.documentView);
    swap(savedDocumentView_, with.savedDocumentView);
    swap(viewLock_, with.viewLock);
    swap(lastSketchId_, with.lastSketchId);
    swap(selectedAnnotation_, with.selectedAnnotation);
#ifdef SPARK3D_HAS_SIMULATION
    simulation_->Exchange(with.simulation);
#endif
    swap(unusedSimulation_, with.unusedSimulation);
    swap(drawing_, with.drawing);
    swap(savedDrawingId_, with.savedDrawingId);
    swap(drawingStarted_, with.drawingStarted);
    swap(drawingFile_, with.drawingFile);
    swap(device_, with.device);
    swap(boardRecord_, with.boardRecord);
    swap(circuitSetup_, with.circuitSetup);
    swap(savedCircuitSetup_, with.savedCircuitSetup);
    swap(wiring_, with.wiring);
    swap(savedWiring_, with.savedWiring);
    swap(aircraftData_, with.aircraftData);
    swap(savedAircraftData_, with.savedAircraftData);
    swap(render_, with.render);
    swap(savedRender_, with.savedRender);
    swap(savedRocketSetup_, with.savedRocketSetup);
    with.rocketSetup = std::exchange(rocketSetupToShow_, std::move(with.rocketSetup));
    swap(activeMaterial_, with.material);
    swap(documentMaterial_, with.documentMaterial);
    swap(materialsInFile_, with.materialsInFile);
    swap(showsCenterOfMass_, with.showsCenterOfMass);
    swap(hiddenBodies_, with.hiddenBodies);
    swap(takenView_, with.takenView);
    swap(openEnvironments_, with.openEnvironments);
    swap(isAssembly_, with.isAssembly);
    swap(partColors_, with.partColors);
    swap(activeAppearanceId_, with.appearanceId);
    swap(savedMaterial_, with.savedMaterial);
    swap(savedAppearanceId_, with.savedAppearanceId);
    swap(documentPath_, with.path);
    swap(documentName_, with.name);
    swap(sheetPath_, with.sheetPath);
    swap(savedSheetPath_, with.savedSheetPath);
    swap(sheetContent_, with.sheetContent);
    swap(sheetNames_, with.sheetNames);
    swap(savedContentId_, with.savedContentId);
    swap(objectVisibility_, with.objectVisibility);
    shownRelations_ = Relations::None; // The parts are others.
    relationParts_.clear();
}

void DesktopWorkspace::ExchangeForDrawing(OpenDocument& with) {
    using std::swap;
    with.content = session_.Exchange(std::move(with.content));
    swap(drawing_, with.drawing);
    swap(exploded_, with.exploded);
    swap(presentation_, with.presentation);
    swap(activeMaterial_, with.material);
    swap(documentMaterial_, with.documentMaterial);
    swap(materialsInFile_, with.materialsInFile);
    swap(partColors_, with.partColors);
    swap(drawingFile_, with.drawingFile);
    swap(documentName_, with.name);
}

void DesktopWorkspace::WithDocument(OpenDocument& other, const std::function<void()>& use) {
    if (&other == shown_.get()) {
        use();
        return;
    }
    // Everything comes back, also after an error in `use`.
    struct Exchanged {
        DesktopWorkspace& workspace;
        OpenDocument& with;
        // Kept for the document on the screen, because they take a while to work out.
        std::shared_ptr<const drawing::Model> model;
        std::uint64_t modelId;
        bool hasPartColors;
        QString exploded;
        std::shared_ptr<AnnotationModel> annotations;
        Exchanged(DesktopWorkspace& owner, OpenDocument& document)
            : workspace(owner),
              with(document),
              model(owner.drawingModel_),
              modelId(owner.drawingModelId_),
              hasPartColors(owner.drawingHasPartColors_),
              exploded(owner.drawingExploded_),
              annotations(owner.annotations_) {
            workspace.ExchangeForDrawing(with);
            ++workspace.withDocument_;
        }
        ~Exchanged() {
            --workspace.withDocument_;
            workspace.ExchangeForDrawing(with);
            workspace.drawingModel_ = std::move(model);
            workspace.drawingModelId_ = modelId;
            workspace.drawingHasPartColors_ = hasPartColors;
            workspace.drawingExploded_ = exploded;
            workspace.annotations_ = std::move(annotations);
        }
        Exchanged(const Exchanged&) = delete;
        Exchanged& operator=(const Exchanged&) = delete;
    };
    const Exchanged exchanged(*this, other);
    use();
}

std::vector<std::pair<QString, std::shared_ptr<DesktopWorkspace::OpenDocument>>> DesktopWorkspace::OpenDocuments() const {
    std::vector<std::pair<QString, std::shared_ptr<OpenDocument>>> all{{documentName_, shown_}};
    for (const auto& document : documents_) {
        if (document != shown_) {
            all.emplace_back(document->name, document);
        }
    }
    return all;
}

#ifdef SPARK3D_HAS_ASSISTANT
std::vector<DesktopWorkspace::AssistantFiles::Entry> DesktopWorkspace::AssistantFiles::Documents(const DesktopWorkspace& workspace) {
    std::vector<Entry> all;
    for (const auto& document : workspace.documents_) {
        if (document == workspace.shown_) {
            all.push_back({document, workspace.documentName_, workspace.documentPath_, workspace.KindOfFile(), workspace.IsModified(), true});
            continue;
        }
        using package::OwnFile;
        all.push_back({document, document->name, document->path,
                       document->presentation  ? OwnFile::Presentation
                       : document->drawingFile ? OwnFile::Drawing
                       : document->isAssembly  ? OwnFile::Assembly
                                               : OwnFile::Part,
                       document->isModified, false});
    }
    return all;
}
#endif

QString DesktopWorkspace::WithDocumentIn(const QString& file, const std::function<void()>& use) {
    const PickedFile picked(file);
    if (!picked.Error().isEmpty()) {
        return picked.Error();
    }
    OpenDocument other;
    kernel::Result<document::DocumentState> state;
    if (OwnFileOf(picked.ReadablePath()) == package::OwnFile::Drawing) {
        state = LoadDrawingFile(picked.ReadablePath());
        other.drawingFile = std::make_shared<DrawingFile>();
    } else if (OwnFileOf(picked.ReadablePath()) == package::OwnFile::Presentation) {
        other.presentation = Presentation{};
        state = PresentedState(picked.ReadablePath(), *other.presentation);
    } else {
        state = document::LoadDocument(ToPath(picked.ReadablePath()), &components_);
    }
    if (!state) {
        return QString::fromStdString(state.error);
    }
    QString error;
    other.name = QFileInfo(file).completeBaseName();
    const auto& properties = state.value.properties;
    const auto property = [&properties](const char* name) {
        const auto it = properties.find(name);
        return it == properties.end() ? std::string() : it->second;
    };
    if (const auto text = property(kDrawingProperty); !text.empty()) {
        auto drawing = drawing::Parse(text);
        if (!drawing) {
            return QString::fromStdString(drawing.error);
        }
        other.drawing.Reset(std::move(drawing.value));
    }
    other.exploded = ExplodedView::FromText(QString::fromStdString(property(kExplodedProperty)));
    other.documentMaterial = MaterialInside(properties);
    other.materialsInFile = materials::ReadCsv(property(kMaterialDataKey));
    other.material = MaterialOf(properties).value_or(*materials::Find("Generic"));
    WithDocument(other, [&]() {
        if (const auto loaded = session_.LoadState(state.value); !loaded.ok) {
            error = QString::fromStdString(loaded.error);
            return;
        }
        use();
    });
    return error;
}

bool DesktopWorkspace::LeaveDocument() {
    if (auto* panel = ParameterDialog::Current()) {
        panel->reject();
    }
    FinishTools();
    session_.EndFeatureEdit(); // The command that opened the panel only goes on after this.
    return OnFinishSketch();
}

void DesktopWorkspace::SetDocumentAside() {
    findChild<StaleDocuments*>()->Check(); // Its tab goes by the parts that it has now.
    shown_->isModified = IsModified();
    if (shown_->isModified && recoveryTimer_->isActive()) {
        SaveForRecovery(); // It does not change from here on, so this copy stays right.
    }
    if (const QString file = drawingFile_ || presentation_ ? QString() : documentPath_; !file.isEmpty()) {
        findChild<PartParameterController*>()->TabLeft(recoveryKey_, file, shown_->isModified, ContentText(), [&]() { return WholeState(file, nullptr); });
    }
    Select({});
    LeaveExplodedView();
    if (viewport_) {
        shown_->camera = viewport_->CaptureCameraState();
        shown_->section = viewport_->CurrentSectionView();
        viewport_->SetSection(std::nullopt);
    }
    rocketSetupToShow_ = rocketPanel_->SetupText();
    if (drawingCanvas_) {
        shown_->sheetLook = drawingCanvas_->CurrentLook();
    }
    ExchangeDocument(*shown_);
}

void DesktopWorkspace::TakeDocument(const std::shared_ptr<OpenDocument>& next) {
    ExchangeDocument(*next);
    next->openRows.reset();
    if (drawingCanvas_) {
        drawingCanvas_->ShowLook(next->sheetLook);
    }
    shown_ = next;
    MarkShownTab();
    rocketPanel_->SetSetupText(std::exchange(rocketSetupToShow_, {}));
    ResetRender(RenderSettings(*render_));
    ChangeDocumentView(DocumentView(documentView_));
    WatchSheet();
    ShowMaterial();
    if (viewport_) {
        viewport_->SetSectionView(std::exchange(next->section, std::nullopt));
    }
    ShowViewLook();
}

bool DesktopWorkspace::ShowDocument(const std::shared_ptr<OpenDocument>& next) {
    if (next == shown_) {
        ShowHome(false);
        if (pdmShown_) {
            LeaveDrawing(); // Shows the model
        }
        return true;
    }
    if (!LeaveDocument()) {
        MarkShownTab();
        return false;
    }
    shown_->picture = PictureOfShown();
    SetDocumentAside();
    TakeDocument(next);
    ShowTakenDocument();
    if (pdmShown_) {
        LeaveDrawing();
    }
    if (std::exchange(next->hasOldParts, false)) {
        UpdateParts();
    } else {
        TellChangedParts();
    }
    return true;
}

bool DesktopWorkspace::WithDocument(const std::shared_ptr<OpenDocument>& document, const std::function<bool()>& action) {
    if (document == shown_) {
        return action();
    }
    if (!LeaveDocument()) {
        return false;
    }
    const auto before = shown_;
    const bool atHome = homeTab_->isChecked();
    const bool isVaultAtHome = atHome && pdmShown_;
    SetDocumentAside();
    TakeDocument(document);
    const bool done = action();
    const QString reason = errorLabel_->text();
    SetDocumentAside();
    TakeDocument(before);
    ShowTakenDocument();
    ShowHome(atHome);
    if (isVaultAtHome) {
        GoToTab(pdmTabIndex_);
    }
    if (!done && !reason.isEmpty()) {
        Refuse(reason);
    }
    return done;
}

void DesktopWorkspace::UpdatePartsOfAll() {
    for (const auto& document : documents_) {
        document->hasOldParts = document != shown_;
    }
    UpdateParts();
}

void DesktopWorkspace::UpdateParts() {
    if (presentation_) {
        UpdateFromChangedModel();
        return;
    }
    const auto features = session_.ListFeatures();
    if (std::any_of(features.begin(), features.end(), [](const auto& f) { return f.component != nullptr; })) {
        OnUpdateComponents(); // Also what is derived from a file
    }
}

void DesktopWorkspace::TellChangedParts() {
    FileContents(*this).TakeRevision(); // Saving another document of the file can have raised it.
    constexpr qsizetype kMostNamed = 3;
    QStringList changed;
    for (const auto& f : session_.ListFeatures()) {
        if (f.component && !f.notLoaded && components_.HasChanged(*f.component)) {
            const QString name = QString::fromStdString(f.component->name);
            if (!changed.contains(name)) {
                changed << name;
            }
        }
    }
    if (changed.isEmpty()) {
        return;
    }
    if (!FileContents(*this).UpdateOwn()) {
        return; // What belongs together in one file fits together at once.
    }
    const qsizetype more = changed.size() - kMostNamed;
    const QString names = changed.mid(0, kMostNamed).join(QStringLiteral(", ")) + (more > 0 ? tr(" and %1 more").arg(more) : QString());
    Refuse(tr("Changed since this assembly read them: %1. Click Local Update to take over the changes.").arg(names));
}

std::vector<QString> DesktopWorkspace::OpenFiles(bool onlyModified) const {
    std::vector<QString> files;
    for (const auto& document : documents_) {
        const bool isShown = document == shown_;
        const QString& path = isShown ? documentPath_ : document->path;
        if (!path.isEmpty() && (!onlyModified || (isShown ? IsModified() : document->isModified))) {
            files.push_back(path);
        }
    }
    return files;
}

void DesktopWorkspace::ShowTakenDocument() {
    ShowHome(false);
    ClearError();
    UpdateDocumentTitle();
    emit DocumentMutated();
    if (viewport_ && shown_->camera) {
        viewport_->RestoreCameraState(*shown_->camera);
    } else {
        GoHome(false);
    }
    if (!sheetPath_.isEmpty()) {
        UpdateFromChangedSheet(); // It can be another one by now.
    }
    UpdateFromChangedModel();
}

bool DesktopWorkspace::InNewTab(const std::function<bool()>& open, const QString& meanwhile) {
    if (byTouch_) {
        // A tablet has no tabs, and less memory.
        return ConfirmDiscard() && open();
    }
    if (!LeaveDocument()) {
        return false;
    }
    const auto show = [this]() {
        if (pdmShown_) {
            LeaveDrawing(); // Shows the new document
        }
        return true;
    };
    if (isReplaceable_ && !IsModified() && documentPath_.isEmpty()) {
        return open() && show(); // Nobody misses the empty document that the program started with.
    }
    const auto before = shown_;
    shown_->picture = PictureOfShown();
    SetDocumentAside();
    TakeDocument(AddDocumentTab());
    if (!meanwhile.isEmpty()) {
        documentName_ = meanwhile;
        MarkSaved(); // Nothing is in it yet.
    }
    if (open()) {
        ShowDocumentWindows();
        return show();
    }
    const QString reason = errorLabel_->text();
    const auto failed = shown_;
    ExchangeDocument(*failed);
    TakeDocument(before);
    RemoveDocumentTab(failed);
    ShowTakenDocument();
    if (!reason.isEmpty()) {
        Refuse(reason);
    }
    return false;
}

std::shared_ptr<DesktopWorkspace::OpenDocument> DesktopWorkspace::DocumentAt(const QString& file) const {
    const QString wanted = WholeAddress(PresentFile(file));
    for (const auto& document : documents_) {
        const QString& path = document == shown_ ? documentPath_ : document->path;
        if (!wanted.isEmpty() && !path.isEmpty() && WholeAddress(path) == wanted) {
            return document;
        }
    }
    return nullptr;
}

void DesktopWorkspace::MoveOpenFile(const QString& from, const QString& to) {
    // The file is no longer at the old place, so DocumentAt cannot find it.
    const QString old = QDir::cleanPath(from);
    const auto all = documents_;
    for (const auto& document : all) {
        const bool isShown = document == shown_;
        const QString path = QDir::cleanPath(isShown ? documentPath_ : document->path);
        const bool isMoved = path == old || path.startsWith(old + QLatin1Char('/'));
        if (!isMoved && !IsSameFile(isShown ? documentPath_ : document->path, from)) {
            continue; // Only documents of the same file can have links that nobody has changed yet.
        }
        WithDocument(document, [&]() {
            if (isMoved) {
                documentPath_ = to + path.mid(old.size());
                documentName_ = QFileInfo(documentPath_).completeBaseName();
            }
            FileContents(*this).TakeNewLinks(old, to);
            UpdateDocumentTitle();
            return true;
        });
    }
}

bool DesktopWorkspace::OpenInTab(const QString& address) {
    const QString file = IsInsideFile(address) ? address : LastingPlaceOf(address).file;
    if (const auto open = byTouch_ ? nullptr : DocumentAt(file)) {
        const bool shown = ShowDocument(open);
        if (shown) {
            emit StatusMessage(tr("%1 is already open.").arg(documentName_));
        }
        return shown;
    }
    return InNewTab([this, file = PresentFile(file)]() { return OpenFile(file); }, QFileInfo(file).completeBaseName());
}

void DesktopWorkspace::OnCloseDocument() {
    if (!ConfirmDiscard()) {
        return;
    }
    if (inSketch_) {
        ExitSketchMode();
    }
    FinishTools();
    ForgetRecovery();
    findChild<PartParameterController*>()->TabClosed(recoveryKey_, documentPath_);
    if (documents_.size() == 1) {
        ClearDocument(tr("Part%1"));
        isReplaceable_ = true; // The user did not ask for this one.
        ShowHome(true);
        return;
    }
    const auto closed = shown_;
    const auto at = static_cast<std::size_t>(std::find(documents_.begin(), documents_.end(), closed) - documents_.begin());
    const auto next = documents_[at + 1 < documents_.size() ? at + 1 : at - 1];
    Select({});
    LeaveExplodedView();
    if (viewport_) {
        viewport_->SetSection(std::nullopt);
    }
    ExchangeDocument(*closed);
    TakeDocument(next);
    RemoveDocumentTab(closed);
    ShowTakenDocument();
    PartParameterHost::DropUnused(*this);
    emit StatusMessage(tr("Closed the document. %1 is shown now.").arg(documentName_));
}

bool DesktopWorkspace::ConfirmDiscardAll() {
    const auto all = documents_; // Not while it changes
    std::vector<std::shared_ptr<OpenDocument>> order{shown_};
    std::copy_if(all.begin(), all.end(), std::back_inserter(order), [this](const auto& each) { return each != shown_ && each->isModified; });
    QStringList discarded;
    for (const auto& document : order) {
        if (document != shown_ && !ShowDocument(document)) {
            return false;
        }
        if (!ConfirmDiscard(false)) {
            return false;
        }
        discarded << recoveryKey_;
        if (inSketch_ && document != order.back()) {
            ExitSketchMode(); // Its changes are given up.
        }
    }
    for (const auto& key : discarded) {
        recovery_->Forget(key);
    }
    return true;
}

} // namespace spark3d::ui::desktop
