#include "render_page.hpp"

#include "picture_file.hpp"
#include "render_building.hpp"
#include "render_canvas.hpp"
#include "render_page_parts.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/decals.hpp"
#include "spark3d/render/shape_mesh.hpp"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;

namespace {

constexpr int kLivePasses = 512;
constexpr int kQuickPasses = 6;
constexpr double kQuickPixels = 36000.0;
constexpr int kSettleMs = 250;
constexpr int kPollMs = 30;
constexpr int kQuickPollMs = 5;
constexpr int kThumbnailDelayMs = 700;

} // namespace

RenderPage::RenderPage(const document::ICommandSession& session, QWidget* parent) : QWidget(parent), session_(session) {
    setObjectName(QStringLiteral("renderPage"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(0);

    auto* left = canvasColumn_ = new QVBoxLayout;
    left->setSpacing(0);
    canvas_ = new RenderCanvas(this);
    left->addWidget(canvas_, 1);
    progressLabel_ = new QLabel(this);
    progressLabel_->setObjectName(QStringLiteral("renderProgress"));
    progressLabel_->setContentsMargins(8, 3, 8, 3);
    left->addWidget(progressLabel_);
    row->addLayout(left, 1);

    auto* side = new QWidget(this);
    side->setObjectName(QStringLiteral("renderPanels"));
    side->setFixedWidth(kPanelWidth);
    auto* column = new QVBoxLayout(side);
    column->setContentsMargins(10, 8, 10, 8);
    panelTitle_ = new QLabel(side);
    panelTitle_->setObjectName(QStringLiteral("renderPanelTitle"));
    QFont bold = panelTitle_->font();
    bold.setBold(true);
    panelTitle_->setFont(bold);
    column->addWidget(panelTitle_);
    panels_ = new QStackedWidget(side);
    buildingInputs_ = new RenderBuildingInputs({[this](const QString& kind, const auto& edit) { Set(kind, edit); },
                                                [this](const viewport::CameraState& camera) { TakeCamera(camera); }}, this);
    for (auto* panel : {BuildMaterials(), BuildLighting(), BuildBackground(), BuildCamera(), BuildPicture()}) {
        // A panel that is higher than the window can be scrolled.
        auto* scroll = new QScrollArea(panels_);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setWidgetResizable(true);
        scroll->setWidget(panel);
        scroll->viewport()->setAutoFillBackground(false);
        panel->setAutoFillBackground(false);
        panels_->addWidget(scroll);
    }
    column->addWidget(panels_, 1);
    row->addWidget(side);

    poll_ = new QTimer(this);
    poll_->setInterval(kPollMs);
    connect(poll_, &QTimer::timeout, this, &RenderPage::Poll);
    settle_ = new QTimer(this);
    settle_->setSingleShot(true);
    settle_->setInterval(kSettleMs);
    connect(settle_, &QTimer::timeout, this, [this]() { Restart(false, false); });
    connect(canvas_, &RenderCanvas::CameraChanged, this, [this]() {
        // Lights that follow the camera change the scene, too.
        Restart(settings_.lightsFollowCamera, true);
        settle_->start();
        const bool wasFilling = std::exchange(filling_, true);
        viewAngle_->setValue(canvas_->Camera().viewAngle);
        parallel_->setChecked(canvas_->Camera().parallelProjection);
        filling_ = wasFilling;
        if (byTouch_) {
            emit Changed(shell::RenderChange::State);
        }
    });
    connect(canvas_, &RenderCanvas::Resized, this, [this]() {
        Restart(false, true);
        settle_->start();
    });
    connect(canvas_, &RenderCanvas::Clicked, this, &RenderPage::OnClicked);
    connect(canvas_, &RenderCanvas::LampPicked, this, &RenderPage::SelectLamp);
    connect(canvas_, &RenderCanvas::LampDragged, this, [this](int lamp, const kernel::Vec3& position) {
        SelectLamp(lamp);
        SetLamp(QLatin1String(kLampDrag), [&position](RenderLamp& l) { l.position = position; });
    });
    connect(canvas_, &RenderCanvas::LampAimed, this, [this](int lamp, double x, double y, const kernel::Vec3& aside) {
        SelectLamp(lamp);
        kernel::Vec3 target = aside;
        if (prepared_ && x >= 0.0 && x <= 1.0 && y >= 0.0 && y <= 1.0) {
            const QRectF place = canvas_->PictureRect();
            if (const auto hit = render::PickInPicture(*prepared_, CurrentCamera(), place.width() / place.height(), x, y)) {
                target = {hit->point.x, hit->point.y, hit->point.z};
            }
        }
        SetLamp(QLatin1String(kLampDrag), [&target](RenderLamp& l) { l.target = target; });
    });
    connect(canvas_, &RenderCanvas::Redrawn, this, [this]() { emit Changed(shell::RenderChange::Look); });
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
        // A tablet that shows another app must not use up its battery here.
        if (byTouch_ && active_ && (state == Qt::ApplicationHidden || state == Qt::ApplicationSuspended)) {
            SetActive(false);
            paused_ = true;
        } else if (byTouch_ && paused_ && state == Qt::ApplicationActive) {
            SetActive(true);
        }
    });

    ShowPanel(Panel::Materials);
    ShowSettings();
}

RenderPage::~RenderPage() {
    stopThumbnails_ = true;
    if (thumbnails_.joinable()) {
        thumbnails_.join();
    }
    WaitForSnapshot();
    if (writing_.valid()) {
        writing_.wait();
    }
}

void RenderPage::ShowPanel(Panel panel) {
    const std::array<QString, 5> titles{tr("Materials"), tr("Lighting"), tr("Background"), tr("Camera"), tr("Picture")};
    panels_->setCurrentIndex(static_cast<int>(panel));
    panelTitle_->setText(titles[static_cast<std::size_t>(panel)]);
    ShowLampMarks();
}

void RenderPage::ShowProgress(const QString& text) {
    if (progressLabel_->text() != text) {
        progressLabel_->setText(text);
        emit Changed(shell::RenderChange::Progress);
    }
}

void RenderPage::SyncDocument(const std::string& appearanceId) {
    ShowUnit();
    std::vector<Body> bodies;
    bool changed = appearanceId != appearance_;
    appearance_ = appearanceId;
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    const auto features = session_.ListFeatures();
    for (const auto& summary : session_.ListBodies()) {
        const auto shape = session_.GetBodyShape(summary.id);
        if (!shape) {
            continue;
        }
        Body body{summary.id, nameOf_ ? nameOf_(summary.id) : QString::fromStdString(summary.name), shape.value, summary.bounds, nullptr, {}, {}, {}, nullptr};
        for (const auto& face : session_.ListFaces(summary.id)) {
            if (face.currentIndex >= 0) {
                const auto index = static_cast<std::size_t>(face.currentIndex);
                body.faces.resize(std::max(body.faces.size(), index + 1));
                body.faces[index] = face.id;
            }
        }
        if (const auto placed = document::ComponentOfBody(features, summary.id); placed.component && placed.component->component) {
            body.parts = PartsWithin(*placed.component->component, body.faces);
            body.kind = KindOf(*placed.component->component);
        } else {
            // Imported files have equal parts, too. Only their names and sizes tell.
            body.kind = QStringLiteral("%1\n%2\n%3\n%4").arg(QString::fromStdString(summary.name)).arg(summary.faceCount).arg(summary.edgeCount)
                            .arg(summary.volume, 0, 'g', 6).toStdString();
        }
        const auto old = std::find_if(bodies_.begin(), bodies_.end(), [&](const Body& b) { return b.id == body.id; });
        if (old != bodies_.end() && old->shape.Impl() == body.shape.Impl()) {
            body.mesh = old->mesh;
        } else {
            changed = true;
            auto mesh = render::MeshOfShape(body.id, body.shape);
            if (!mesh) {
                emit Refused(tr("%1 is missing in the picture. %2.").arg(body.name, QString::fromStdString(mesh.error)));
                continue;
            }
            body.mesh = std::move(mesh.value);
        }
        bodies.push_back(std::move(body));
    }
    if (building_) {
        const auto old = FindBody(kBuildingBody);
        changed = changed || !old || old->building != building_;
        bodies.push_back({kBuildingBody, tr("Building"), {}, building_->bounds, building_->mesh, building_->faces, building_->parts, {}, building_});
    }
    if (building_.get() != buildingInputs_->Building()) {
        buildingInputs_->SetBuilding(building_);
    }
    QGuiApplication::restoreOverrideCursor();
    changed = SyncDecals() || changed || bodies.size() != bodies_.size();
    bodies_ = std::move(bodies);
    std::erase_if(selected_, [this](const RenderTarget& target) {
        const auto* body = FindBody(target.body);
        const auto isPart = [&target](const RenderPart& part) { return part.path == target.part; };
        return !body || (!target.part.empty() && std::none_of(body->parts.begin(), body->parts.end(), isPart)) ||
               (!target.face.empty() && IndexOf(body->faces, target.face) < 0);
    });
    FillPartList();
    ShowSettings();
    if (changed) {
        Restart(true, false);
    }
}

bool RenderPage::SyncDecals() {
    std::vector<Print> prints;
    DecalImages images;
    for (const auto& decal : document::DecalsOf(session_)) {
        Print print{decal.picture, {decal.place, static_cast<float>(decal.opacity), decal.faces, nullptr}, decal.bodyId};
        for (const auto* known : {&prints, &prints_}) {
            const auto same = std::find_if(known->begin(), known->end(), [&](const Print& each) { return each.file == decal.picture; });
            if (!print.decal.picture && same != known->end()) {
                print.decal.picture = same->decal.picture;
            }
        }
        if (!print.decal.picture) {
            const auto image = images.Of(decal.picture);
            if (!image) {
                continue;
            }
            print.decal.picture = std::make_shared<const render::Picture>(render::Picture{image->width, image->height, image->rgba});
        }
        prints.push_back(std::move(print));
    }
    const bool same = std::equal(prints.begin(), prints.end(), prints_.begin(), prints_.end(), [](const Print& a, const Print& b) {
        return a.file == b.file && a.bodyId == b.bodyId && a.decal.place == b.decal.place && a.decal.opacity == b.decal.opacity && a.decal.faces == b.decal.faces;
    });
    prints_ = std::move(prints);
    return !same;
}

kernel::BoundingBox RenderPage::Bounds() const {
    if (bodies_.empty()) {
        return {{-10.0, -10.0, 0.0}, {10.0, 10.0, 10.0}};
    }
    kernel::BoundingBox all = bodies_.front().bounds;
    for (const auto& body : bodies_) {
        all.min = {std::min(all.min.x, body.bounds.min.x), std::min(all.min.y, body.bounds.min.y), std::min(all.min.z, body.bounds.min.z)};
        all.max = {std::max(all.max.x, body.bounds.max.x), std::max(all.max.y, body.bounds.max.y), std::max(all.max.z, body.bounds.max.z)};
    }
    return all;
}

void RenderPage::TakeCamera(const viewport::CameraState& camera) {
    framed_ = true;
    canvas_->SetCamera(camera);
}

void RenderPage::ShowCorner() {
    viewport::CameraState camera = canvas_->Camera();
    for (std::size_t i = 0; i < 3; ++i) {
        camera.position[i] = camera.focalPoint[i] + (i == 1 ? -1.0 : 1.0);
    }
    camera.viewUp = {0.0, 0.0, 1.0};
    framed_ = true;
    canvas_->SetCamera(camera);
    FitAll();
}

void RenderPage::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    if (paused_) {
        paused_ = false;
        SetActive(true);
    }
}

void RenderPage::hideEvent(QHideEvent* event) {
    QWidget::hideEvent(event);
    if (active_ && !byTouch_) { // Another mode or a minimized window. The processor has better things to do.
        SetActive(false);
        paused_ = true;
    }
}

void RenderPage::FitAll() {
    canvas_->Fit(Bounds());
}

std::shared_ptr<const render::PreparedScene> RenderPage::Prepare() {
    const RenderSettings& s = settings_;
    render::Scene scene;
    std::map<std::string, render::Material> known;
    const auto materialOf = [&](const std::string& id) -> const render::Material& {
        const auto found = known.find(id);
        return found != known.end() ? found->second : known.emplace(id, MaterialOf(id)).first->second;
    };
    for (const auto& body : bodies_) {
        const auto own = s.bodyMaterials.find(body.id);
        render::Object object{body.mesh, materialOf(own == s.bodyMaterials.end() ? s.material : own->second), {}};
        const std::string& around = own == s.bodyMaterials.end() ? s.material : own->second;
        const bool isAsInModel = around.empty() || around == kModelMaterial;
        std::vector<const std::string*> ofFace(body.faces.size(), nullptr);
        for (const auto& part : body.parts) { // The inner ones come later and win.
            if (const auto material = s.partMaterials.find({body.id, part.path}); material != s.partMaterials.end()) {
                std::fill(ofFace.begin() + part.firstFace, ofFace.begin() + part.endFace, &material->second);
            }
        }
        for (std::size_t i = 0; i < body.faces.size(); ++i) {
            if (const auto face = s.faceMaterials.find({body.id, body.faces[i]}); face != s.faceMaterials.end()) {
                ofFace[i] = &face->second;
            }
            if (body.building && (ofFace[i] ? *ofFace[i] == kModelMaterial : isAsInModel)) {
                object.faceMaterials.emplace_back(static_cast<int>(i), body.building->looks[static_cast<std::size_t>(body.building->lookOf[i])]);
            } else if (ofFace[i]) {
                object.faceMaterials.emplace_back(static_cast<int>(i), materialOf(*ofFace[i]));
            }
        }
        for (const auto& print : prints_) {
            if (print.bodyId == body.id) {
                object.decals.push_back(print.decal);
            }
        }
        scene.objects.push_back(std::move(object));
    }
    scene.lighting = s.lighting;
    if (s.lighting == render::Lighting::Photo) {
        if (photoFile_ != s.photo || !photo_) {
            auto photo = LoadSurroundings(s.photo);
            photoFile_ = s.photo;
            photo_ = photo ? photo.value : nullptr;
            if (!photo) {
                emit Refused(tr("The surroundings %1 are missing. %2.").arg(QFileInfo(s.photo).fileName(), QString::fromStdString(photo.error)));
            }
        }
        scene.photo = photo_;
        if (!photo_) {
            scene.lighting = render::Lighting::SoftStudio;
        }
    }
    scene.lightTurn = static_cast<float>(s.lightTurn + (s.lightsFollowCamera ? TurnOf(canvas_->Camera()) : 0.0));
    scene.lightStrength = static_cast<float>(std::exp2(s.brightness));
    scene.sunHeight = static_cast<float>(s.sunHeight);
    for (const auto& lamp : s.lamps) {
        if (lamp.on) {
            scene.lamps.push_back(ToLamp(lamp));
        }
    }
    scene.ground = s.ground;
    if (const auto* material = render::FindMaterial(s.groundMaterial)) {
        scene.groundMaterial = *material;
    }
    const auto box = Bounds();
    scene.groundHeight = static_cast<float>(box.min.z);
    scene.backdrop = s.backdrop;
    scene.backdropTop = ToLinear(s.backdropTop);
    scene.backdropBottom = ToLinear(s.backdropBottom);
    const double size = std::hypot(box.max.x - box.min.x, box.max.y - box.min.y, box.max.z - box.min.z);
    scene.edgeRadius = static_cast<float>(s.edgeRadius >= 0.0 ? s.edgeRadius : std::clamp(0.003 * size, 0.02, 1.0));
    if (building_) {
        PlaceSurroundings(*building_, s, scene);
    }
    return prepared_ ? std::make_shared<render::PreparedScene>(std::move(scene), *prepared_)
                     : std::make_shared<render::PreparedScene>(std::move(scene));
}

render::Camera RenderPage::CurrentCamera() const {
    render::Camera camera = ToCamera(canvas_->Camera());
    camera.aperture = static_cast<float>(settings_.aperture);
    return camera;
}

// --- The picture ---

void RenderPage::SetActive(bool active) {
    active_ = active;
    paused_ = false;
    if (active) {
        poll_->start();
        Restart(true, false);
        if (materials_->count() == 0) {
            FillMaterialList();
        }
        QTimer::singleShot(kThumbnailDelayMs, this, [this]() {
            if (active_) {
                StartThumbnails();
            }
        });
    } else {
        settle_->stop();
        WaitForSnapshot();
        renderer_.Stop();
        if (!IsSaving()) {
            poll_->stop();
        }
    }
}

void RenderPage::WaitForSnapshot() {
    if (snapshot_.valid()) {
        snapshot_.wait();
        snapshot_ = {};
    }
}

void RenderPage::Restart(bool sceneChanged, bool quick) {
    if (sceneChanged && !active_) {
        return; // SetActive prepares the scene.
    }
    if (!active_ || IsSaving()) {
        return;
    }
    if (!framed_ && !bodies_.empty()) {
        framed_ = true;
        FitAll(); // Comes back here.
        return;
    }
    if (quick && quick_ && passesShown_ == 0 && renderer_.PassesWanted() > 0) {
        // While the camera keeps moving, each picture gets the time to appear. Poll goes on from there.
        waiting_ = true;
        waitingForScene_ = waitingForScene_ || sceneChanged;
        return;
    }
    sceneChanged = sceneChanged || waitingForScene_;
    waiting_ = false;
    waitingForScene_ = false;
    WaitForSnapshot();
    renderer_.Stop();
    const QRectF place = canvas_->PictureRect();
    double width = place.width() * canvas_->devicePixelRatioF();
    double height = place.height() * canvas_->devicePixelRatioF();
    if (width < 2.0 || height < 2.0) {
        return;
    }
    if (sceneChanged || !prepared_) {
        prepared_ = Prepare();
    }
    if (quick) {
        const double scale = std::min(1.0, std::sqrt(kQuickPixels / (width * height)));
        width *= scale;
        height *= scale;
    }
    quick_ = quick;
    poll_->setInterval(quick ? kQuickPollMs : kPollMs);
    nextSnapshot_ = 1;
    passesShown_ = 0;
    canvas_->ShowMark({});
    renderer_.Start(prepared_, CurrentCamera(), {static_cast<int>(width), static_cast<int>(height)}, quick ? kQuickPasses : kLivePasses);
}

void RenderPage::Poll() {
    if (IsSaving()) {
        FinishSaving();
        return;
    }
    if (snapshot_.valid() && snapshot_.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
        const Finished finished = snapshot_.get();
        if (!finished.image.isNull()) {
            canvas_->ShowPicture(finished.image);
            if (passesShown_ == 0 && !quick_) {
                MarkSelection();
            }
            passesShown_ = finished.passes;
            // Every new picture costs time, so they come less and less often.
            nextSnapshot_ = std::max(nextSnapshot_, std::min(finished.passes + finished.passes / 2 + 1, renderer_.PassesWanted()));
            if (waiting_) {
                Restart(false, true);
                return;
            }
        }
    }
    const int done = renderer_.PassesDone();
    if (!snapshot_.valid() && done > 0 && done >= nextSnapshot_ && done > passesShown_) {
        const bool transparent = settings_.backdrop == render::Backdrop::Transparent;
        snapshot_ = std::async(std::launch::async, [this, done, transparent, tone = settings_.tone]() {
            return Finished{ToImage(renderer_.Snapshot(tone), transparent), done};
        });
    }
    if (!quick_) {
        ShowProgress(bodies_.empty() ? tr("There is no body to show yet.")
                                : done >= renderer_.PassesWanted() ? tr("Ready")
                                                                   : tr("Getting clearer: pass %1 of %2").arg(done).arg(renderer_.PassesWanted()));
    }
}

} // namespace spark3d::ui::desktop
