#include "render_page.hpp"

#include "file_dialogs.hpp"
#include "picked_file.hpp"
#include "picture_file.hpp"
#include "render_building.hpp"
#include "render_canvas.hpp"
#include "value_box.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/decals.hpp"
#include "spark3d/render/shape_mesh.hpp"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImageWriter>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <tuple>
#include <utility>

namespace spark3d::ui::desktop {

namespace {

constexpr int kLivePasses = 512;
constexpr int kQuickPasses = 6;
constexpr double kQuickPixels = 36000.0;
constexpr int kSettleMs = 250;
constexpr int kPollMs = 30;
constexpr int kQuickPollMs = 5;
constexpr int kThumbnail = 44;
constexpr int kTouchThumbnail = 64;
constexpr int kThumbnailDelayMs = 700;
constexpr int kPanelWidth = 290;
constexpr int kPartListHeight = 120;
constexpr std::size_t kMostUndo = 100;
constexpr const char* kLampDrag = "lampDrag";
constexpr auto kOneChange = std::chrono::milliseconds(1200);
constexpr int kIdRole = Qt::UserRole;
constexpr int kBodyRole = Qt::UserRole; // Of a row in the list of parts. Empty for all parts
constexpr int kPartRole = Qt::UserRole + 1;
constexpr const char* kMixed = "*"; // No material has this ID

struct PictureSize {
    const char* name;
    int width;
    int height;
};
constexpr std::array<PictureSize, 7> kSizes{{{QT_TRANSLATE_NOOP("spark3d::ui::desktop::RenderPage", "Full HD (1920 × 1080)"), 1920, 1080},
                                             {QT_TRANSLATE_NOOP("spark3d::ui::desktop::RenderPage", "4K (3840 × 2160)"), 3840, 2160},
                                             {QT_TRANSLATE_NOOP("spark3d::ui::desktop::RenderPage", "Photo 3:2 (2400 × 1600)"), 2400, 1600},
                                             {QT_TRANSLATE_NOOP("spark3d::ui::desktop::RenderPage", "Square (1600 × 1600)"), 1600, 1600},
                                             {QT_TRANSLATE_NOOP("spark3d::ui::desktop::RenderPage", "Upright (1080 × 1920)"), 1080, 1920},
                                             {QT_TRANSLATE_NOOP("spark3d::ui::desktop::RenderPage", "A4 across, 300 dpi (3508 × 2480)"), 3508, 2480},
                                             {QT_TRANSLATE_NOOP("spark3d::ui::desktop::RenderPage", "A4 upright, 300 dpi (2480 × 3508)"), 2480, 3508}}};
constexpr std::array<int, 4> kPasses{32, 128, 512, 2048};
constexpr std::array<double, 7> kApertures{0.0, 1.4, 2.8, 5.6, 8.0, 16.0, 32.0};

QImage ToImage(const render::Picture& picture, bool transparent) {
    if (picture.rgba.empty()) {
        return {};
    }
    const QImage view(picture.rgba.data(), picture.width, picture.height, 4 * picture.width, QImage::Format_RGBA8888);
    return view.convertToFormat(transparent ? QImage::Format_ARGB32 : QImage::Format_RGB32);
}

QSlider* MakeSlider(QWidget* parent, const char* name, int least, int most) {
    auto* slider = new QSlider(Qt::Horizontal, parent);
    slider->setObjectName(QLatin1String(name));
    slider->setRange(least, most);
    return slider;
}

int IndexOf(const std::vector<std::string>& ids, const std::string& id) {
    const auto found = std::find(ids.begin(), ids.end(), id);
    return found == ids.end() ? -1 : static_cast<int>(found - ids.begin());
}

/// A form in its own page.
QFormLayout* MakeForm(QWidget* page) {
    auto* form = new QFormLayout(page);
    form->setContentsMargins(0, 0, 0, 0);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    return form;
}

QLabel* MakeNote(QWidget* parent, const QString& text) {
    auto* note = new QLabel(text, parent);
    note->setTextFormat(Qt::RichText); // For the links
    note->setWordWrap(true);
    note->setOpenExternalLinks(true);
    return note;
}

void Choose(QComboBox* box, const QVariant& data) {
    box->setCurrentIndex(std::max(0, box->findData(data)));
}

RenderTarget TargetOf(const QTreeWidgetItem& item) {
    return {item.data(0, kBodyRole).toString().toStdString(), item.data(0, kPartRole).toString().toStdString()};
}

/// Pictures of balls made of each material. They are the same in every document.
std::map<QString, QImage>& Thumbnails() {
    static std::map<QString, QImage> pictures;
    return pictures;
}

/// A ball for the thumbnails.
std::shared_ptr<const render::Mesh> Ball() {
    auto mesh = std::make_shared<render::Mesh>();
    constexpr int kAround = 48;
    constexpr int kDown = 24;
    constexpr float kPi = 3.14159265F;
    for (int j = 0; j <= kDown; ++j) {
        for (int i = 0; i <= kAround; ++i) {
            const float phi = 2.0F * kPi * static_cast<float>(i) / static_cast<float>(kAround);
            const float theta = kPi * static_cast<float>(j) / static_cast<float>(kDown);
            const render::Vec3f n{std::sin(theta) * std::cos(phi), std::sin(theta) * std::sin(phi), std::cos(theta)};
            mesh->positions.push_back(n * 10.0F);
            mesh->normals.push_back(n);
        }
    }
    for (int j = 0; j < kDown; ++j) {
        for (int i = 0; i < kAround; ++i) {
            const auto a = static_cast<std::uint32_t>(j * (kAround + 1) + i);
            const auto b = a + static_cast<std::uint32_t>(kAround) + 1U;
            mesh->triangles.push_back({a, b, a + 1U});
            mesh->triangles.push_back({a + 1U, b, b + 1U});
        }
    }
    return mesh;
}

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

// --- The panels ---

QWidget* RenderPage::BuildMaterials() {
    auto* page = new QWidget(this);
    auto* column = new QVBoxLayout(page);
    column->setContentsMargins(0, 0, 0, 0);
    selectionLabel_ = new QLabel(page);
    selectionLabel_->setObjectName(QStringLiteral("renderSelection"));
    selectionLabel_->setWordWrap(true);
    column->addWidget(selectionLabel_);
    parts_ = new QTreeWidget(page);
    parts_->setObjectName(QStringLiteral("renderParts"));
    parts_->setAccessibleName(tr("Part"));
    parts_->setHeaderLabels({tr("Part"), tr("Material")});
    parts_->header()->setStretchLastSection(true);
    parts_->setColumnWidth(0, kPanelWidth / 2);
    parts_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    parts_->setUniformRowHeights(true);
    parts_->setIndentation(14);
    parts_->setMinimumHeight(kPartListHeight);
    parts_->setToolTip(tr("Hold Ctrl or Shift to select several parts"));
    column->addWidget(parts_, 2);
    copies_ = new QPushButton(tr("Select All Copies"), page);
    copies_->setObjectName(QStringLiteral("renderCopies"));
    copies_->setToolTip(tr("Also selects the other copies of the selected parts"));
    column->addWidget(copies_);
    several_ = new QCheckBox(tr("Select several parts"), page);
    several_->setObjectName(QStringLiteral("renderSeveral"));
    several_->setToolTip(tr("Each click in the picture adds a part or takes it away, as with Ctrl"));
    column->addWidget(several_);
    singleFaces_ = new QCheckBox(tr("Select single faces"), page);
    singleFaces_->setObjectName(QStringLiteral("renderSingleFaces"));
    column->addWidget(singleFaces_);
    search_ = new QLineEdit(page);
    search_->setObjectName(QStringLiteral("renderMaterialSearch"));
    search_->setPlaceholderText(tr("Search materials"));
    search_->setClearButtonEnabled(true);
    column->addWidget(search_);
    group_ = new QComboBox(page);
    group_->setObjectName(QStringLiteral("renderMaterialGroup"));
    group_->setAccessibleName(tr("Group"));
    group_->addItem(tr("All groups"));
    for (const auto& material : render::MaterialLibrary()) {
        const QString name = QString::fromStdString(material.group);
        if (group_->findText(name) < 0) {
            group_->addItem(name);
        }
    }
    column->addWidget(group_);
    materials_ = new QListWidget(page);
    materials_->setObjectName(QStringLiteral("renderMaterials"));
    materials_->setIconSize({kThumbnail, kThumbnail});
    materials_->setUniformItemSizes(true);
    materials_->setMinimumHeight(kPartListHeight);
    column->addWidget(materials_, 3);

    auto* folder = new QPushButton(tr("Add Material Folder..."), page);
    folder->setObjectName(QStringLiteral("renderAddFolder"));
    folder->setHidden(!kCoreCanOpenPickedFiles); // Tablets only let a program read single files.
    column->addWidget(folder);
    auto* form = new QFormLayout;
    pictureWidth_ = new ValueBox({}, page);
    pictureWidth_->setObjectName(QStringLiteral("renderPictureWidth"));
    pictureWidth_->setRange(1.0, 100000.0);
    form->addRow(tr("Picture width:"), pictureWidth_);
    column->addLayout(form);
    column->addWidget(MakeNote(page, tr("Free material folders: <a href=\"https://ambientcg.com\">ambientCG</a>, "
                                        "<a href=\"https://polyhaven.com/textures\">Poly Haven</a>")));

    connect(search_, &QLineEdit::textChanged, this, [this]() { FillMaterialList(); });
    connect(group_, &QComboBox::currentIndexChanged, this, [this]() { FillMaterialList(); });
    connect(materials_, &QListWidget::itemClicked, this, [this](const QListWidgetItem* item) {
        ApplyMaterial(item->data(kIdRole).toString().toStdString());
    });
    connect(parts_, &QTreeWidget::itemSelectionChanged, this, &RenderPage::OnPartListClicked);
    connect(copies_, &QPushButton::clicked, this, &RenderPage::SelectCopies);
    connect(singleFaces_, &QCheckBox::toggled, this, [this]() {
        std::set<RenderTarget> whole;
        for (const auto& target : selected_) {
            const auto* body = FindBody(target.body);
            whole.insert(body && !target.face.empty() ? PartWithFace(*body, IndexOf(body->faces, target.face)) : target);
        }
        Select(std::move(whole));
    });
    connect(folder, &QPushButton::clicked, this, [this]() {
        const QString chosen = files::ExistingDirectory(this, tr("Folder with Pictures of a Material"));
        if (!chosen.isEmpty()) {
            UseMaterialFolder(chosen);
        }
    });
    connect(pictureWidth_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        const std::string id = MaterialOfSelection();
        if (id.starts_with(kFolderMaterial)) {
            Set(QStringLiteral("pictureWidth"), [&](RenderSettings& s) { s.folderSizes[id] = value; });
        }
    });
    return page;
}

QWidget* RenderPage::BuildLighting() {
    auto* page = new QWidget(this);
    auto* form = MakeForm(page);
    lighting_ = new QComboBox(page);
    lighting_->setObjectName(QStringLiteral("renderLighting"));
    for (const auto& [name, setup] : {std::pair{tr("Soft studio"), render::Lighting::SoftStudio},
                                      std::pair{tr("Light tent"), render::Lighting::ProductTent},
                                      std::pair{tr("Dark studio"), render::Lighting::DarkStudio},
                                      std::pair{tr("Warm room"), render::Lighting::WarmRoom},
                                      std::pair{tr("Sun and sky"), render::Lighting::SunAndSky},
                                      std::pair{tr("Overcast"), render::Lighting::Overcast},
                                      std::pair{tr("Photo of surroundings"), render::Lighting::Photo},
                                      std::pair{tr("Only your own lamps"), render::Lighting::Dark}}) {
        lighting_->addItem(name, static_cast<int>(setup));
    }
    form->addRow(tr("Light:"), lighting_);
    photoLabel_ = new QLabel(page);
    photoLabel_->setObjectName(QStringLiteral("renderPhotoName"));
    photoLabel_->setWordWrap(true);
    form->addRow(tr("Photo:"), photoLabel_);
    auto* open = new QPushButton(tr("Open Surroundings..."), page);
    open->setObjectName(QStringLiteral("renderOpenPhoto"));
    connect(open, &QPushButton::clicked, this, &RenderPage::OpenPhoto);
    form->addRow(open);
    turn_ = MakeSlider(page, "renderLightTurn", -180, 180);
    form->addRow(tr("Turn:"), turn_);
    brightness_ = MakeSlider(page, "renderBrightness", -30, 30);
    form->addRow(tr("Brightness:"), brightness_);
    sunHeight_ = MakeSlider(page, "renderSunHeight", 2, 90);
    form->addRow(tr("Sun height:"), sunHeight_);
    buildingInputs_->AddSun(*form);
    follow_ = new QCheckBox(tr("Lights follow the camera"), page);
    follow_->setObjectName(QStringLiteral("renderLightsFollow"));
    form->addRow(follow_);
    form->addRow(MakeNote(page, tr("Free photos of surroundings, as HDR files: <a href=\"https://polyhaven.com/hdris\">Poly Haven</a>, "
                                   "<a href=\"https://ambientcg.com\">ambientCG</a>")));

    lamps_ = new QComboBox(page);
    lamps_->setObjectName(QStringLiteral("renderLamp"));
    form->addRow(tr("Lamp:"), lamps_);
    const auto button = [page](const QString& text, const char* name) {
        auto* made = new QPushButton(text, page);
        made->setObjectName(QLatin1String(name));
        return made;
    };
    auto* addPoint = button(tr("Add Lamp"), "renderAddLamp");
    addPoint->setToolTip(tr("Adds a lamp that shines to all sides"));
    auto* addSpot = button(tr("Add Spot"), "renderAddSpot");
    addSpot->setToolTip(tr("Adds a lamp with a beam"));
    deleteLamp_ = button(tr("Delete"), "renderDeleteLamp");
    auto* buttons = new QHBoxLayout;
    for (auto* each : {addPoint, addSpot, deleteLamp_}) {
        buttons->addWidget(each);
    }
    form->addRow(buttons);
    lampOn_ = new QCheckBox(tr("Lamp is on"), page);
    lampOn_->setObjectName(QStringLiteral("renderLampOn"));
    form->addRow(lampOn_);
    lampBrightness_ = MakeSlider(page, "renderLampBrightness", -50, 50);
    form->addRow(tr("Lamp brightness:"), lampBrightness_);
    lampColor_ = button({}, "renderLampColor");
    form->addRow(tr("Lamp color:"), lampColor_);
    const auto number = [page](const char* name, double least, double most, const QString& unit) {
        auto* box = new QDoubleSpinBox(page);
        box->setObjectName(QLatin1String(name));
        box->setRange(least, most);
        box->setDecimals(1);
        box->setSuffix(unit);
        box->setKeyboardTracking(false);
        return box;
    };
    lampSize_ = new ValueBox({}, page);
    lampSize_->setObjectName(QStringLiteral("renderLampSize"));
    lampSize_->setRange(0.1, 10000.0);
    lampSize_->setKeyboardTracking(false);
    lampSize_->setToolTip(tr("Large lamps make soft shadows"));
    form->addRow(tr("Lamp diameter:"), lampSize_);
    lampBeam_ = number("renderLampBeam", 0.0, 170.0, tr("°"));
    lampBeam_->setDecimals(0);
    lampBeam_->setSpecialValueText(tr("To all sides"));
    form->addRow(tr("Beam:"), lampBeam_);
    const std::array<const char*, 3> placeNames{"renderLampX", "renderLampY", "renderLampZ"};
    const std::array<const char*, 3> targetNames{"renderLampTargetX", "renderLampTargetY", "renderLampTargetZ"};
    const std::array<QString, 3> axes{QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")};
    const auto place = [&](std::array<QDoubleSpinBox*, 3>& boxes, const std::array<const char*, 3>& names, const QString& title,
                           const QString& spoken, kernel::Vec3 RenderLamp::*member) {
        auto* line = new QHBoxLayout;
        line->setSpacing(3);
        for (std::size_t i = 0; i < 3; ++i) {
            boxes[i] = number(names[i], -1.0e6, 1.0e6, {});
            boxes[i]->setButtonSymbols(QAbstractSpinBox::NoButtons);
            boxes[i]->setMinimumWidth(40);
            boxes[i]->setAccessibleName(spoken.arg(axes[i]));
            boxes[i]->setToolTip(tr("%1 in millimeters").arg(axes[i]));
            line->addWidget(boxes[i], 1);
            connect(boxes[i], &QDoubleSpinBox::valueChanged, this, [this, i, member](double value) {
                SetLamp(QStringLiteral("lampPlace"), [&](RenderLamp& lamp) {
                    auto& point = lamp.*member;
                    (i == 0 ? point.x : i == 1 ? point.y : point.z) = value;
                });
            });
        }
        form->addRow(title, line);
    };
    place(lampPlace_, placeNames, tr("Place:"), tr("Lamp %1"), &RenderLamp::position);
    place(lampTarget_, targetNames, tr("Shines at:"), tr("Shines at %1"), &RenderLamp::target);
    form->addRow(MakeNote(page, tr("Drag a lamp or the ring that it shines at in the picture.")));

    connect(lamps_, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (!filling_) {
            SelectLamp(index - 1);
        }
    });
    connect(addPoint, &QPushButton::clicked, this, [this]() { AddLamp(false); });
    connect(addSpot, &QPushButton::clicked, this, [this]() { AddLamp(true); });
    connect(deleteLamp_, &QPushButton::clicked, this, &RenderPage::DeleteLamp);
    connect(lampOn_, &QCheckBox::toggled, this, [this](bool on) { SetLamp({}, [on](RenderLamp& lamp) { lamp.on = on; }); });
    connect(lampBrightness_, &QSlider::valueChanged, this,
            [this](int value) { SetLamp(QStringLiteral("lampBrightness"), [value](RenderLamp& lamp) { lamp.brightness = 0.1 * value; }); });
    connect(lampColor_, &QPushButton::clicked, this, [this]() {
        if (lamp_ < 0) {
            return;
        }
        const QColor chosen = QColorDialog::getColor(settings_.lamps[static_cast<std::size_t>(lamp_)].color, this, tr("Lamp Color"));
        if (chosen.isValid()) {
            SetLamp({}, [&chosen](RenderLamp& lamp) { lamp.color = chosen; });
        }
    });
    connect(lampSize_, &QDoubleSpinBox::valueChanged, this,
            [this](double value) { SetLamp(QStringLiteral("lampSize"), [value](RenderLamp& lamp) { lamp.size = value; }); });
    connect(lampBeam_, &QDoubleSpinBox::valueChanged, this,
            [this](double value) { SetLamp(QStringLiteral("lampBeam"), [value](RenderLamp& lamp) { lamp.beam = value; }); });

    connect(lighting_, &QComboBox::currentIndexChanged, this, [this]() {
        if (filling_) {
            return;
        }
        const auto chosen = static_cast<render::Lighting>(lighting_->currentData().toInt());
        if (chosen == render::Lighting::Photo && settings_.photo.isEmpty()) {
            OpenPhoto();
            ShowSettings(); // Goes back when no file was chosen.
            return;
        }
        Set(QStringLiteral("lighting"), [chosen](RenderSettings& s) {
            s.lighting = chosen;
            // A studio is built around the camera. The sun and a photo stay where they are.
            s.lightsFollowCamera = chosen != render::Lighting::Photo && chosen != render::Lighting::SunAndSky;
            // A bright background would not fit a dark room.
            const RenderSettings usual;
            const QColor night(0x14, 0x16, 0x1a);
            const bool dark = chosen == render::Lighting::Dark;
            for (auto [color, day] : {std::pair{&s.backdropTop, usual.backdropTop}, std::pair{&s.backdropBottom, usual.backdropBottom}}) {
                if (*color == (dark ? day : night)) {
                    *color = dark ? night : day;
                }
            }
        });
        if (chosen == render::Lighting::Dark && settings_.lamps.empty()) {
            AddLamp(false); // Without a lamp the picture would be black.
        }
    });
    connect(turn_, &QSlider::valueChanged, this,
            [this](int value) { Set(QStringLiteral("turn"), [value](RenderSettings& s) { s.lightTurn = value; }); });
    connect(brightness_, &QSlider::valueChanged, this,
            [this](int value) { Set(QStringLiteral("brightness"), [value](RenderSettings& s) { s.brightness = 0.1 * value; }); });
    connect(sunHeight_, &QSlider::valueChanged, this,
            [this](int value) { Set(QStringLiteral("sunHeight"), [value](RenderSettings& s) { s.sunHeight = value; }); });
    connect(follow_, &QCheckBox::toggled, this,
            [this](bool on) { Set(QStringLiteral("follow"), [on](RenderSettings& s) { s.lightsFollowCamera = on; }); });
    return page;
}

QWidget* RenderPage::BuildBackground() {
    auto* page = new QWidget(this);
    auto* form = MakeForm(page);
    ground_ = new QComboBox(page);
    ground_->setObjectName(QStringLiteral("renderGround"));
    ground_->addItem(tr("Floor"), static_cast<int>(render::Ground::Surface));
    ground_->addItem(tr("Shadow only"), static_cast<int>(render::Ground::Shadow));
    ground_->addItem(tr("None"), static_cast<int>(render::Ground::None));
    form->addRow(tr("Ground:"), ground_);
    groundMaterial_ = new QComboBox(page);
    groundMaterial_->setObjectName(QStringLiteral("renderGroundMaterial"));
    for (const auto& material : render::MaterialLibrary()) {
        if (material.transmission <= 0.0F) {
            groundMaterial_->addItem(QString::fromStdString(material.name), QString::fromStdString(material.id));
        }
    }
    form->addRow(tr("Floor material:"), groundMaterial_);
    buildingInputs_->AddTrees(*form);
    backdrop_ = new QComboBox(page);
    backdrop_->setObjectName(QStringLiteral("renderBackdrop"));
    backdrop_->addItem(tr("Colors"), static_cast<int>(render::Backdrop::Color));
    backdrop_->addItem(tr("Surroundings"), static_cast<int>(render::Backdrop::Surroundings));
    backdrop_->addItem(tr("Transparent"), static_cast<int>(render::Backdrop::Transparent));
    form->addRow(tr("Background:"), backdrop_);
    const auto color = [this, page](const char* name, QColor RenderSettings::*member) {
        auto* button = new QPushButton(page);
        button->setObjectName(QLatin1String(name));
        connect(button, &QPushButton::clicked, this, [this, member]() {
            const QColor chosen = QColorDialog::getColor(settings_.*member, this, tr("Background Color"));
            if (chosen.isValid()) {
                Set(QString(), [&](RenderSettings& s) { s.*member = chosen; });
            }
        });
        return button;
    };
    topColor_ = color("renderTopColor", &RenderSettings::backdropTop);
    form->addRow(tr("Top color:"), topColor_);
    bottomColor_ = color("renderBottomColor", &RenderSettings::backdropBottom);
    form->addRow(tr("Bottom color:"), bottomColor_);

    connect(ground_, &QComboBox::currentIndexChanged, this, [this]() {
        Set(QStringLiteral("ground"), [this](RenderSettings& s) { s.ground = static_cast<render::Ground>(ground_->currentData().toInt()); });
    });
    connect(groundMaterial_, &QComboBox::currentIndexChanged, this, [this]() {
        Set(QStringLiteral("groundMaterial"), [this](RenderSettings& s) { s.groundMaterial = groundMaterial_->currentData().toString().toStdString(); });
    });
    connect(backdrop_, &QComboBox::currentIndexChanged, this, [this]() {
        Set(QStringLiteral("backdrop"), [this](RenderSettings& s) {
            s.backdrop = static_cast<render::Backdrop>(backdrop_->currentData().toInt());
            // A building stands on the ground, with the surroundings behind it.
            const bool isGround = building_ && s.backdrop == render::Backdrop::Surroundings;
            if (s.backdrop != render::Backdrop::Color && s.ground == render::Ground::Surface && !isGround) {
                s.ground = render::Ground::Shadow; // A floor would hide most of it.
            }
        });
    });
    return page;
}

QWidget* RenderPage::BuildCamera() {
    auto* page = new QWidget(this);
    auto* form = MakeForm(page);
    buildingInputs_->AddPlaces(*form);
    viewAngle_ = new QDoubleSpinBox(page);
    viewAngle_->setObjectName(QStringLiteral("renderViewAngle"));
    viewAngle_->setRange(5.0, 100.0);
    viewAngle_->setDecimals(0);
    viewAngle_->setSuffix(tr("°"));
    form->addRow(tr("View angle:"), viewAngle_);
    parallel_ = new QCheckBox(tr("Without perspective"), page);
    parallel_->setObjectName(QStringLiteral("renderParallel"));
    form->addRow(parallel_);
    aperture_ = new QComboBox(page);
    aperture_->setObjectName(QStringLiteral("renderAperture"));
    for (const double number : kApertures) {
        aperture_->addItem(number == 0.0 ? tr("Off, all sharp") : tr("f/%1").arg(number), number);
    }
    form->addRow(tr("Depth blur:"), aperture_);
    exposure_ = MakeSlider(page, "renderExposure", -30, 30);
    form->addRow(tr("Exposure:"), exposure_);
    automatic_ = new QCheckBox(tr("Automatic brightness"), page);
    automatic_->setObjectName(QStringLiteral("renderAutomatic"));
    automatic_->setToolTip(tr("Makes dark rooms and bright places as light as the eye sees them. Exposure is added to it"));
    form->addRow(automatic_);
    connect(automatic_, &QCheckBox::toggled, this,
            [this](bool on) { Set(QStringLiteral("automatic"), [on](RenderSettings& s) { s.tone.automatic = on; }); });
    tone_ = new QComboBox(page);
    tone_->setObjectName(QStringLiteral("renderTone"));
    tone_->addItem(tr("Natural colors"), static_cast<int>(render::Tone::Natural));
    tone_->addItem(tr("Film, more contrast"), static_cast<int>(render::Tone::Film));
    tone_->addItem(tr("Unchanged"), static_cast<int>(render::Tone::Straight));
    form->addRow(tr("Colors:"), tone_);
    edges_ = new ValueBox({}, page);
    edges_->setObjectName(QStringLiteral("renderEdgeRadius"));
    edges_->setRange(-0.05, 100.0);
    edges_->setSpecialValueText(tr("Automatic"));
    form->addRow(tr("Round edges:"), edges_);
    form->addRow(MakeNote(page, tr("The camera focuses on the point that it turns around. Real edges are never perfectly sharp, "
                                   "so slightly rounded ones look real. The model does not change.")));

    connect(viewAngle_, &QDoubleSpinBox::valueChanged, this, [this](double value) {
        if (!filling_) {
            // The model keeps its size in the picture.
            auto camera = canvas_->Camera();
            const double factor = std::tan(0.5 * camera.viewAngle * std::numbers::pi / 180.0) / std::tan(0.5 * value * std::numbers::pi / 180.0);
            for (std::size_t i = 0; i < 3; ++i) {
                camera.position[i] = camera.focalPoint[i] + factor * (camera.position[i] - camera.focalPoint[i]);
            }
            camera.viewAngle = value;
            canvas_->SetCamera(camera);
        }
    });
    connect(parallel_, &QCheckBox::toggled, this, [this](bool on) {
        if (!filling_) {
            auto camera = canvas_->Camera();
            const double distance = std::hypot(camera.position[0] - camera.focalPoint[0], camera.position[1] - camera.focalPoint[1],
                                               camera.position[2] - camera.focalPoint[2]);
            camera.parallelScale = distance * std::tan(0.5 * camera.viewAngle * std::numbers::pi / 180.0);
            camera.parallelProjection = on;
            canvas_->SetCamera(camera);
        }
    });
    connect(aperture_, &QComboBox::currentIndexChanged, this,
            [this]() { Set(QStringLiteral("aperture"), [this](RenderSettings& s) { s.aperture = aperture_->currentData().toDouble(); }); });
    connect(exposure_, &QSlider::valueChanged, this, [this](int value) {
        Set(QStringLiteral("exposure"), [value](RenderSettings& s) { s.tone.exposure = 0.1F * static_cast<float>(value); });
    });
    connect(tone_, &QComboBox::currentIndexChanged, this, [this]() {
        Set(QStringLiteral("tone"), [this](RenderSettings& s) { s.tone.tone = static_cast<render::Tone>(tone_->currentData().toInt()); });
    });
    connect(edges_, &QDoubleSpinBox::valueChanged, this,
            [this](double value) { Set(QStringLiteral("edges"), [value](RenderSettings& s) { s.edgeRadius = value < -0.001 ? -1.0 : value; }); });
    return page;
}

QWidget* RenderPage::BuildPicture() {
    auto* page = new QWidget(this);
    auto* form = MakeForm(page);
    size_ = new QComboBox(page);
    size_->setObjectName(QStringLiteral("renderSize"));
    for (const auto& size : kSizes) {
        size_->addItem(tr(size.name), QSize(size.width, size.height));
    }
    size_->addItem(tr("Own size"));
    form->addRow(tr("Size:"), size_);
    const auto pixels = [page](const char* name) {
        auto* box = new QSpinBox(page);
        box->setObjectName(QLatin1String(name));
        box->setRange(16, 16384);
        box->setSuffix(QStringLiteral(" px"));
        box->setKeyboardTracking(false);
        return box;
    };
    width_ = pixels("renderWidth");
    form->addRow(tr("Width:"), width_);
    height_ = pixels("renderHeight");
    form->addRow(tr("Height:"), height_);
    quality_ = new QComboBox(page);
    quality_->setObjectName(QStringLiteral("renderQuality"));
    const std::array<QString, 4> names{tr("Draft"), tr("Good"), tr("High"), tr("Best, slow")};
    for (std::size_t i = 0; i < kPasses.size(); ++i) {
        quality_->addItem(tr("%1 (%2 passes)").arg(names[i]).arg(kPasses[i]), kPasses[i]);
    }
    form->addRow(tr("Quality:"), quality_);
    smooth_ = new QCheckBox(tr("Remove grain"), page);
    smooth_->setObjectName(QStringLiteral("renderSmooth"));
    form->addRow(smooth_);
    save_ = new QPushButton(tr("Save Picture..."), page);
    save_->setObjectName(QStringLiteral("renderSave"));
    form->addRow(save_);
    saveProgress_ = new QProgressBar(page);
    saveProgress_->setObjectName(QStringLiteral("renderSaveProgress"));
    saveProgress_->hide();
    form->addRow(saveProgress_);
    cancel_ = new QPushButton(tr("Cancel"), page);
    cancel_->setObjectName(QStringLiteral("renderCancel"));
    cancel_->hide();
    form->addRow(cancel_);

    connect(size_, &QComboBox::currentIndexChanged, this, [this]() {
        const QSize size = size_->currentData().toSize();
        if (size.isValid() && !size.isEmpty()) {
            Set(QStringLiteral("size"), [size](RenderSettings& s) {
                s.width = size.width();
                s.height = size.height();
            });
        }
    });
    connect(width_, &QSpinBox::valueChanged, this, [this](int value) { Set(QStringLiteral("width"), [value](RenderSettings& s) { s.width = value; }); });
    connect(height_, &QSpinBox::valueChanged, this, [this](int value) { Set(QStringLiteral("height"), [value](RenderSettings& s) { s.height = value; }); });
    connect(quality_, &QComboBox::currentIndexChanged, this,
            [this]() { Set(QStringLiteral("quality"), [this](RenderSettings& s) { s.passes = quality_->currentData().toInt(); }); });
    connect(smooth_, &QCheckBox::toggled, this,
            [this](bool on) { Set(QStringLiteral("smooth"), [on](RenderSettings& s) { s.tone.smooth = on; }); });
    connect(save_, &QPushButton::clicked, this, [this]() {
        if (bodies_.empty()) {
            emit Refused(tr("There is no body to render yet."));
            return;
        }
        const bool transparent = settings_.backdrop == render::Backdrop::Transparent;
        files::Dialog dialog(this, tr("Save Picture"), QString(),
                             transparent ? tr("PNG picture (*.png)") : tr("PNG picture (*.png);;JPG picture (*.jpg)"));
        dialog.setAcceptMode(QFileDialog::AcceptSave);
        dialog.SetEnding(QStringLiteral("png"));
        connect(&dialog, &QFileDialog::filterSelected, &dialog, [&dialog](const QString& filter) {
            dialog.SetEnding(filter.contains(QLatin1String("*.jpg")) ? QStringLiteral("jpg") : QStringLiteral("png"));
        });
        if (!kCoreCanOpenPickedFiles) { // The file needs its ending from the suggested name there.
            dialog.selectFile(tr("Picture") + QStringLiteral(".png"));
        }
        if (dialog.exec() == QDialog::Accepted && !dialog.selectedFiles().isEmpty()) {
            SavePicture(dialog.selectedFiles().front());
        }
    });
    connect(cancel_, &QPushButton::clicked, this, &RenderPage::CancelSaving);
    return page;
}

void RenderPage::ShowPanel(Panel panel) {
    const std::array<QString, 5> titles{tr("Materials"), tr("Lighting"), tr("Background"), tr("Camera"), tr("Picture")};
    panels_->setCurrentIndex(static_cast<int>(panel));
    panelTitle_->setText(titles[static_cast<std::size_t>(panel)]);
    ShowLampMarks();
}

void RenderPage::FillMaterialList() {
    const bool wasFilling = std::exchange(filling_, true);
    materials_->clear();
    const QString wanted = search_->text().trimmed();
    const std::string current = MaterialOfSelection();
    const auto add = [&](const QString& id, const QString& name) {
        auto* item = new QListWidgetItem(name, materials_);
        item->setData(kIdRole, id);
        item->setSizeHint({0, kThumbnail + 6});
        QPixmap empty(kThumbnail, kThumbnail);
        empty.fill(Qt::transparent);
        const auto picture = Thumbnails().find(id);
        item->setIcon(picture == Thumbnails().end() ? QIcon(empty) : QIcon(QPixmap::fromImage(picture->second)));
        if (id.toStdString() == current) {
            materials_->setCurrentItem(item);
        }
    };
    if (wanted.isEmpty() && group_->currentIndex() == 0) {
        add({}, tr("As in the model"));
        for (const auto& [id, material] : folders_) {
            add(QString::fromStdString(id), QString::fromStdString(material.name));
        }
    }
    for (const auto& material : render::MaterialLibrary()) {
        const QString name = QString::fromStdString(material.name);
        const QString group = QString::fromStdString(material.group);
        if ((group_->currentIndex() == 0 || group == group_->currentText()) &&
            (wanted.isEmpty() || name.contains(wanted, Qt::CaseInsensitive) || group.contains(wanted, Qt::CaseInsensitive))) {
            add(QString::fromStdString(material.id), name);
        }
    }
    filling_ = wasFilling;
    emit Changed(shell::RenderChange::Materials);
}

void RenderPage::ShowProgress(const QString& text) {
    if (progressLabel_->text() != text) {
        progressLabel_->setText(text);
        emit Changed(shell::RenderChange::Progress);
    }
}

void RenderPage::ShowSettings() {
    filling_ = true;
    const auto& s = settings_;
    Choose(lighting_, static_cast<int>(s.lighting));
    photoLabel_->setText(s.photo.isEmpty() ? tr("None") : QFileInfo(s.photo).fileName());
    turn_->setValue(static_cast<int>(std::lround(s.lightTurn)));
    brightness_->setValue(static_cast<int>(std::lround(10.0 * s.brightness)));
    sunHeight_->setValue(static_cast<int>(std::lround(s.sunHeight)));
    const bool sunIsPlaced = s.sun.isByPlace && building_ && building_->site && s.lighting == render::Lighting::SunAndSky;
    sunHeight_->setEnabled(s.lighting == render::Lighting::SunAndSky && !sunIsPlaced);
    buildingInputs_->ShowSettings(s);
    follow_->setChecked(s.lightsFollowCamera);
    const bool dark = s.lighting == render::Lighting::Dark;
    for (QWidget* input : {static_cast<QWidget*>(turn_), static_cast<QWidget*>(brightness_), static_cast<QWidget*>(follow_)}) {
        input->setEnabled(!dark && (!sunIsPlaced || input == brightness_));
    }
    lamp_ = std::min(lamp_, static_cast<int>(s.lamps.size()) - 1);
    lamps_->clear();
    lamps_->addItem(s.lamps.empty() ? tr("None") : tr("Select a lamp"));
    for (std::size_t i = 0; i < s.lamps.size(); ++i) {
        lamps_->addItem((s.lamps[i].beam > 0.0 ? tr("Spot %1") : tr("Lamp %1")).arg(i + 1));
    }
    lamps_->setCurrentIndex(lamp_ + 1);
    const RenderLamp lamp = lamp_ < 0 ? RenderLamp{} : s.lamps[static_cast<std::size_t>(lamp_)];
    lampOn_->setChecked(lamp.on);
    lampBrightness_->setValue(static_cast<int>(std::lround(10.0 * lamp.brightness)));
    lampSize_->setValue(lamp.size);
    lampBeam_->setValue(lamp.beam);
    const auto show = [](const std::array<QDoubleSpinBox*, 3>& boxes, const kernel::Vec3& point) {
        boxes[0]->setValue(point.x);
        boxes[1]->setValue(point.y);
        boxes[2]->setValue(point.z);
    };
    show(lampPlace_, lamp.position);
    show(lampTarget_, lamp.target);
    for (QWidget* input : {static_cast<QWidget*>(deleteLamp_), static_cast<QWidget*>(lampOn_), static_cast<QWidget*>(lampBrightness_),
                           static_cast<QWidget*>(lampColor_), static_cast<QWidget*>(lampSize_), static_cast<QWidget*>(lampBeam_)}) {
        input->setEnabled(lamp_ >= 0);
    }
    for (std::size_t i = 0; i < 3; ++i) {
        lampPlace_[i]->setEnabled(lamp_ >= 0);
        lampTarget_[i]->setEnabled(lamp_ >= 0);
    }
    ShowLampMarks();
    Choose(ground_, static_cast<int>(s.ground));
    Choose(groundMaterial_, QString::fromStdString(s.groundMaterial));
    groundMaterial_->setEnabled(s.ground == render::Ground::Surface);
    Choose(backdrop_, static_cast<int>(s.backdrop));
    for (const auto& [button, color] : {std::pair{topColor_, s.backdropTop}, std::pair{bottomColor_, s.backdropBottom}, std::pair{lampColor_, lamp.color}}) {
        QPixmap patch(32, 14);
        patch.fill(color);
        button->setIcon(QIcon(patch));
        button->setIconSize(patch.size());
        button->setText(color.name());
        if (button != lampColor_) {
            button->setEnabled(s.backdrop == render::Backdrop::Color);
        }
    }
    viewAngle_->setValue(canvas_->Camera().viewAngle);
    parallel_->setChecked(canvas_->Camera().parallelProjection);
    Choose(aperture_, s.aperture);
    exposure_->setValue(static_cast<int>(std::lround(10.0F * s.tone.exposure)));
    automatic_->setChecked(s.tone.automatic);
    Choose(tone_, static_cast<int>(s.tone.tone));
    edges_->setValue(s.edgeRadius < 0.0 ? edges_->minimum() : s.edgeRadius);
    const auto known = std::find_if(kSizes.begin(), kSizes.end(), [&s](const PictureSize& size) { return size.width == s.width && size.height == s.height; });
    size_->setCurrentIndex(static_cast<int>(known - kSizes.begin()));
    width_->setValue(s.width);
    height_->setValue(s.height);
    Choose(quality_, s.passes);
    smooth_->setChecked(s.tone.smooth);
    canvas_->SetAspect(static_cast<double>(s.width) / s.height);

    selectionLabel_->setText(tr("Material of: %1").arg(NameOfSelection()));
    const std::string material = MaterialOfSelection();
    pictureWidth_->setEnabled(material.starts_with(kFolderMaterial));
    const auto size = s.folderSizes.find(material);
    pictureWidth_->setValue(size == s.folderSizes.end() ? 100.0 : size->second);
    int row = -1; // None for parts with different materials
    for (int i = 0; i < materials_->count(); ++i) {
        if (materials_->item(i)->data(kIdRole).toString().toStdString() == material) {
            row = i;
        }
    }
    materials_->setCurrentRow(row);
    ShowPartList();
    filling_ = false;
    emit Changed(shell::RenderChange::State);
}

template <typename Edit>
void RenderPage::Set(const QString& kind, const Edit& edit) {
    if (filling_) {
        return;
    }
    RenderSettings changed = settings_;
    edit(changed);
    Change(changed, kind);
}

// --- Lamps ---

template <typename Edit>
void RenderPage::SetLamp(const QString& kind, const Edit& edit) {
    if (lamp_ >= 0) {
        Set(kind, [&](RenderSettings& s) { edit(s.lamps[static_cast<std::size_t>(lamp_)]); });
    }
}

void RenderPage::AddLamp(bool spot) {
    if (settings_.lamps.size() >= kMostLamps) {
        emit Refused(tr("A picture can have %1 lamps.").arg(kMostLamps));
        return;
    }
    const auto box = Bounds();
    const kernel::Vec3 middle{0.5 * (box.min.x + box.max.x), 0.5 * (box.min.y + box.max.y), 0.5 * (box.min.z + box.max.z)};
    const double size = std::max(1.0, std::hypot(box.max.x - box.min.x, box.max.y - box.min.y, box.max.z - box.min.z));
    // Above the model and nearer to the camera, on the left and the right in turns.
    const double ahead = (TurnOf(canvas_->Camera()) + 90.0) * std::numbers::pi / 180.0;
    const double way = ahead + (settings_.lamps.size() % 2 == 0 ? 1.0 : -1.0) * 0.72 * std::numbers::pi;
    RenderLamp lamp;
    const auto round = [](double value) { return 0.1 * std::round(10.0 * value); };
    lamp.position = {round(middle.x + 0.9 * size * std::cos(way)), round(middle.y + 0.9 * size * std::sin(way)), round(middle.z + size)};
    lamp.target = {round(middle.x), round(middle.y), round(middle.z)};
    lamp.size = std::clamp(round(0.1 * size), 0.1, 10000.0);
    lamp.beam = spot ? 40.0 : 0.0;
    RenderSettings changed = settings_;
    changed.lamps.push_back(lamp);
    lamp_ = static_cast<int>(changed.lamps.size()) - 1;
    Change(changed, {});
}

void RenderPage::DeleteLamp() {
    if (lamp_ >= 0) {
        RenderSettings changed = settings_;
        changed.lamps.erase(changed.lamps.begin() + lamp_);
        lamp_ = -1;
        Change(changed, {});
    }
}

void RenderPage::SelectLamp(int lamp) {
    if (lamp != lamp_ && lamp < static_cast<int>(settings_.lamps.size())) {
        lamp_ = std::max(-1, lamp);
        ShowSettings();
    }
}

void RenderPage::ShowLampMarks() {
    std::vector<RenderCanvas::LampMark> marks;
    if (panels_->currentIndex() == static_cast<int>(Panel::Lighting)) {
        for (const auto& lamp : settings_.lamps) {
            marks.push_back({lamp.position, lamp.target, lamp.color, lamp.beam > 0.0, lamp.on, static_cast<int>(marks.size()) == lamp_});
        }
    }
    canvas_->ShowLamps(std::move(marks));
}

// --- Settings ---

void RenderPage::Reset(const RenderSettings& settings) {
    CancelSaving();
    settings_ = settings;
    undo_.clear();
    redo_.clear();
    lastKind_.clear();
    folders_.clear();
    missing_.clear();
    selected_.clear();
    lamp_ = -1;
    framed_ = false;
    ShowSettings();
    FillMaterialList();
    Restart(true, false);
}

void RenderPage::Change(const RenderSettings& settings, const QString& kind) {
    if (settings == settings_) {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (kind.isEmpty() || kind != lastKind_ || now - lastChange_ > kOneChange || undo_.empty()) {
        undo_.push_back(settings_);
        if (undo_.size() > kMostUndo) {
            undo_.erase(undo_.begin());
        }
    }
    lastKind_ = kind;
    lastChange_ = now;
    redo_.clear();
    RenderSettings before = std::exchange(settings_, settings);
    ShowSettings();
    // Another tone, size or quality needs no new light.
    before.tone = settings_.tone;
    before.width = settings_.width;
    before.height = settings_.height;
    before.passes = settings_.passes;
    if (before != settings_) {
        const bool drag = kind == QLatin1String(kLampDrag);
        Restart(true, drag);
        if (drag) {
            settle_->start();
        }
    } else {
        nextSnapshot_ = std::min(nextSnapshot_, std::max(1, renderer_.PassesDone()));
        passesShown_ = 0; // Shows the picture again, with the new tone
    }
    emit SettingsChanged();
}

bool RenderPage::Undo() {
    if (undo_.empty()) {
        return false;
    }
    redo_.push_back(settings_);
    settings_ = undo_.back();
    undo_.pop_back();
    lastKind_.clear();
    ShowSettings();
    Restart(true, false);
    emit SettingsChanged();
    return true;
}

bool RenderPage::Redo() {
    if (redo_.empty()) {
        return false;
    }
    undo_.push_back(settings_);
    settings_ = redo_.back();
    redo_.pop_back();
    lastKind_.clear();
    ShowSettings();
    Restart(true, false);
    emit SettingsChanged();
    return true;
}

void RenderPage::OpenPhoto() {
    const QString file = files::OpenFileName(this, tr("Open Surroundings"), QString(), tr("Photos of all directions (*.hdr)"));
    if (!file.isEmpty()) {
        UsePhoto(file);
    }
}

bool RenderPage::UsePhoto(const QString& file) {
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    auto photo = LoadSurroundings(file);
    QGuiApplication::restoreOverrideCursor();
    if (!photo) {
        emit Refused(tr("%1 cannot be used. %2.").arg(QFileInfo(file).fileName(), QString::fromStdString(photo.error)));
        return false;
    }
    photo_ = std::move(photo.value);
    photoFile_ = file;
    RenderSettings changed = settings_;
    changed.photo = file;
    changed.lighting = render::Lighting::Photo;
    changed.lightsFollowCamera = false;
    Change(changed, {});
    emit Message(tr("%1 lights the model now. To see it behind the model, set Background to Surroundings.").arg(QFileInfo(file).fileName()));
    return true;
}

bool RenderPage::UseMaterialFolder(const QString& folder) {
    QGuiApplication::setOverrideCursor(Qt::WaitCursor);
    auto material = LoadMaterialFolder(folder);
    QGuiApplication::restoreOverrideCursor();
    if (!material) {
        emit Refused(QString::fromStdString(material.error) + QLatin1Char('.'));
        return false;
    }
    const std::string id = material.value.id;
    folders_[id] = std::move(material.value);
    missing_.erase(id);
    search_->clear();
    group_->setCurrentIndex(0);
    ApplyMaterial(id);
    FillMaterialList();
    StartThumbnails();
    return true;
}

render::Material RenderPage::MaterialOf(const std::string& id) {
    if (id.empty()) {
        return MaterialOfAppearance(appearance_);
    }
    if (!id.starts_with(kFolderMaterial)) {
        const auto* known = render::FindMaterial(id);
        return known ? *known : MaterialOfAppearance(appearance_);
    }
    if (!folders_.contains(id) && !missing_.contains(id)) {
        auto loaded = LoadMaterialFolder(QString::fromStdString(id.substr(std::string_view(kFolderMaterial).size())));
        if (loaded) {
            folders_[id] = std::move(loaded.value);
            FillMaterialList();
        } else {
            missing_.insert(id);
            emit Refused(QString::fromStdString(loaded.error) + QLatin1Char('.'));
        }
    }
    const auto found = folders_.find(id);
    if (found == folders_.end()) {
        return MaterialOfAppearance(appearance_);
    }
    render::Material material = found->second;
    const auto size = settings_.folderSizes.find(id);
    material.imageSize = size == settings_.folderSizes.end() ? 100.0F : static_cast<float>(size->second);
    return material;
}

// --- The model ---

void RenderPage::ShowUnit() {
    const auto unit = document::UnitOf(session_);
    for (auto [box, decimals, step] : {std::tuple{pictureWidth_, 1, 1.0}, {lampSize_, 1, 1.0}, {edges_, 2, 0.05}}) {
        const QSignalBlocker quiet(box); // Fewer digits must not change the picture.
        box->setDecimals(decimals);
        box->setSingleStep(step);
        box->ShowAsLength(unit);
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

void RenderPage::SavePicture(const QString& file) {
    if (IsSaving()) {
        return;
    }
    settle_->stop();
    WaitForSnapshot();
    renderer_.Stop();
    prepared_ = Prepare();
    saveFile_ = file;
    saver_ = std::make_unique<render::Renderer>();
    saver_->Start(prepared_, CurrentCamera(), {settings_.width, settings_.height}, settings_.passes);
    saveProgress_->setRange(0, settings_.passes);
    saveProgress_->setValue(0);
    saveProgress_->show();
    cancel_->show();
    save_->setEnabled(false);
    emit Changed(shell::RenderChange::State);
    ShowProgress(tr("Making the picture..."));
    poll_->start();
}

void RenderPage::FinishSaving() {
    if (const int done = saver_->PassesDone(); done != saveProgress_->value()) {
        saveProgress_->setValue(done);
        emit Changed(shell::RenderChange::Progress);
    }
    if (!writing_.valid()) {
        if (saver_->PassesDone() < saver_->PassesWanted() || saver_->IsRunning()) {
            return;
        }
        ShowProgress(tr("Saving the picture..."));
        writing_ = std::async(std::launch::async, [this, file = saveFile_, tone = settings_.tone,
                                                   transparent = settings_.backdrop == render::Backdrop::Transparent]() -> QString {
            const QImage picture = ToImage(saver_->Snapshot(tone), transparent);
            const auto written = WritePickedFile(file, [&picture](const std::filesystem::path& path) {
                QFile out(path);
                const QByteArray ending = QFileInfo(out).suffix().toLower().toLatin1();
                QImageWriter writer(&out, ending.isEmpty() ? QByteArrayLiteral("png") : ending);
                writer.setQuality(writer.format() == "png" ? -1 : 95);
                return writer.write(picture) ? kernel::Result<bool>::Success(true)
                                             : kernel::Result<bool>::Failure(writer.errorString().toStdString());
            });
            return written ? QString() : QString::fromStdString(written.error);
        });
        return;
    }
    if (writing_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    const QString error = writing_.get();
    const QString file = saveFile_;
    CancelSaving();
    if (error.isEmpty()) {
        emit Message(tr("Saved %1").arg(ShownFile(file)));
        emit Saved(file);
    } else {
        emit Refused(tr("The picture was not saved. %1.").arg(error));
    }
}

void RenderPage::CancelSaving() {
    if (!IsSaving()) {
        return;
    }
    if (writing_.valid()) {
        writing_.wait();
        writing_ = {};
    }
    saver_.reset();
    saveProgress_->hide();
    cancel_->hide();
    save_->setEnabled(true);
    emit Changed(shell::RenderChange::Progress);
    emit Changed(shell::RenderChange::State);
    if (active_) {
        Restart(true, false);
    } else {
        poll_->stop();
    }
}

// --- Selection ---

const RenderPage::Body* RenderPage::FindBody(const std::string& id) const {
    const auto body = std::find_if(bodies_.begin(), bodies_.end(), [&id](const Body& b) { return b.id == id; });
    return body == bodies_.end() ? nullptr : &*body;
}

RenderTarget RenderPage::PartWithFace(const Body& body, int face) {
    RenderTarget target{body.id};
    for (const auto& part : body.parts) { // The inner ones come later.
        if (face >= part.firstFace && face < part.endFace) {
            target.part = part.path;
        }
    }
    return target;
}

void RenderPage::OnClicked(double x, double y, bool add) {
    if (!prepared_) {
        return;
    }
    const QRectF place = canvas_->PictureRect();
    const auto hit = render::PickInPicture(*prepared_, CurrentCamera(), place.width() / place.height(), x, y);
    const auto* body = hit ? FindBody(hit->bodyId) : nullptr;
    if (!body) {
        if (!add) {
            Select({});
        }
        return;
    }
    RenderTarget target = PartWithFace(*body, hit->face);
    if (const auto index = static_cast<std::size_t>(std::max(0, hit->face)); singleFaces_->isChecked() && index < body->faces.size()) {
        target = {body->id, {}, body->faces[index]};
    }
    if (add || several_->isChecked()) {
        Toggle(target);
    } else {
        Select({target});
    }
}

void RenderPage::Toggle(const RenderTarget& target) {
    auto targets = selected_;
    if (targets.erase(target) == 0) {
        targets.insert(target);
    }
    Select(std::move(targets));
}

void RenderPage::Select(const std::string& bodyId, const std::string& faceId) {
    Select(bodyId.empty() ? std::set<RenderTarget>{} : std::set<RenderTarget>{{bodyId, {}, faceId}});
}

void RenderPage::Select(std::set<RenderTarget> targets) {
    selected_ = std::move(targets);
    ShowSettings();
    MarkSelection();
}

std::set<RenderTarget> RenderPage::CopiesOfSelection() const {
    std::set<std::string> kinds;
    const auto each = [this](const auto& use) {
        for (const auto& body : bodies_) {
            use(RenderTarget{body.id}, body.kind);
            for (const auto& part : body.parts) {
                use(RenderTarget{body.id, part.path}, part.kind);
            }
        }
    };
    each([&](const RenderTarget& target, const std::string& kind) {
        if (selected_.contains(target)) {
            kinds.insert(kind);
        }
    });
    std::set<RenderTarget> out;
    if (!kinds.empty()) {
        each([&](const RenderTarget& target, const std::string& kind) {
            if (kinds.contains(kind)) {
                out.insert(target);
            }
        });
    }
    return out;
}

void RenderPage::SelectCopies() {
    auto targets = selected_;
    targets.merge(CopiesOfSelection());
    Select(std::move(targets));
}

// --- The list of parts ---

void RenderPage::FillPartList() {
    const bool wasFilling = std::exchange(filling_, true);
    std::vector<std::pair<RenderTarget, QString>> rows{{{}, tr("All parts")}};
    std::vector<int> depths{0};
    for (const auto& body : bodies_) {
        rows.push_back({{body.id}, body.name});
        depths.push_back(0);
        for (const auto& part : body.parts) {
            rows.push_back({{body.id, part.path}, part.name});
            depths.push_back(part.depth + 1);
        }
    }
    const bool same = std::equal(rows.begin(), rows.end(), partItems_.begin(), partItems_.end(), [](const auto& row, const QTreeWidgetItem* item) {
        return row.first == TargetOf(*item) && row.second == item->text(0);
    });
    if (!same) {
        partItems_.clear();
        parts_->clear();
        std::vector<QTreeWidgetItem*> around; // The last row of each depth
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto depth = static_cast<std::size_t>(depths[i]);
            around.resize(std::min(around.size(), depth));
            auto* item = around.empty() ? new QTreeWidgetItem(parts_) : new QTreeWidgetItem(around.back());
            item->setText(0, rows[i].second);
            item->setToolTip(0, rows[i].second);
            item->setData(0, kBodyRole, QString::fromStdString(rows[i].first.body));
            item->setData(0, kPartRole, QString::fromStdString(rows[i].first.part));
            around.push_back(item);
            partItems_.push_back(item);
        }
    }
    // A single part needs no list.
    const bool several = rows.size() > 2;
    for (QWidget* input : {static_cast<QWidget*>(parts_), static_cast<QWidget*>(copies_), static_cast<QWidget*>(several_)}) {
        input->setVisible(several);
    }
    if (!several) {
        several_->setChecked(false);
    }
    filling_ = wasFilling;
}

void RenderPage::ShowPartList() {
    const bool wasFilling = std::exchange(filling_, true);
    QTreeWidgetItem* first = nullptr;
    for (auto* item : partItems_) {
        const RenderTarget target = TargetOf(*item);
        const QString material = NameOfMaterial(MaterialIdOf(settings_, target));
        if (item->text(1) != material) {
            item->setText(1, material);
            item->setToolTip(1, material);
        }
        const bool selected = target.body.empty() ? selected_.empty() : selected_.contains(target);
        if (item->isSelected() != selected) {
            item->setSelected(selected);
        }
        first = !first && selected ? item : first;
    }
    if (first && parts_->currentItem() && !parts_->currentItem()->isSelected()) {
        parts_->setCurrentItem(first, 0, QItemSelectionModel::NoUpdate);
        parts_->scrollToItem(first);
    }
    copies_->setEnabled(CopiesOfSelection().size() > selected_.size());
    filling_ = wasFilling;
}

void RenderPage::OnPartListClicked() {
    if (filling_) {
        return;
    }
    std::set<RenderTarget> targets;
    for (const auto* item : parts_->selectedItems()) {
        targets.insert(TargetOf(*item));
    }
    // "All parts" goes with nothing else. The row that was clicked last counts.
    const auto* current = parts_->currentItem();
    if (current && current->isSelected() && TargetOf(*current).body.empty()) {
        targets.clear();
    }
    targets.erase(RenderTarget{});
    Select(std::move(targets));
}

QString RenderPage::NameOfSelection() const {
    if (selected_.empty()) {
        return bodies_.size() > 1 ? tr("all parts. Select one in the list or the picture to change only that one")
                                  : tr("all bodies. Select one in the picture to change only that one");
    }
    if (selected_.size() > 1) {
        const bool faces = std::any_of(selected_.begin(), selected_.end(), [](const RenderTarget& t) { return !t.face.empty(); });
        return faces ? tr("%1 faces and parts").arg(selected_.size()) : tr("%1 parts").arg(selected_.size());
    }
    const auto& target = *selected_.begin();
    const auto* body = FindBody(target.body);
    if (!body) {
        return {};
    }
    const auto part = std::find_if(body->parts.begin(), body->parts.end(), [&](const RenderPart& p) { return p.path == target.part; });
    if (part != body->parts.end()) {
        return tr("%1 in %2").arg(part->name, body->name);
    }
    return target.face.empty() ? body->name : tr("one face of %1").arg(body->name);
}

std::string RenderPage::MaterialIdOf(const RenderSettings& settings, const RenderTarget& target) const {
    const auto usual = [](const std::string& id) { return id == kModelMaterial ? std::string() : id; };
    if (target.body.empty()) {
        return usual(settings.material);
    }
    std::string path = target.part;
    if (!target.face.empty()) {
        if (const auto face = settings.faceMaterials.find({target.body, target.face}); face != settings.faceMaterials.end()) {
            return usual(face->second);
        }
        const auto* body = FindBody(target.body);
        path = body ? PartWithFace(*body, IndexOf(body->faces, target.face)).part : std::string();
    }
    while (!path.empty()) {
        if (const auto part = settings.partMaterials.find({target.body, path}); part != settings.partMaterials.end()) {
            return usual(part->second);
        }
        const auto slash = path.rfind('/');
        path = slash == std::string::npos ? std::string() : path.substr(0, slash);
    }
    const auto body = settings.bodyMaterials.find(target.body);
    return usual(body == settings.bodyMaterials.end() ? settings.material : body->second);
}

std::string RenderPage::MaterialOfSelection() const {
    if (selected_.empty()) {
        return MaterialIdOf(settings_, {});
    }
    const std::string first = MaterialIdOf(settings_, *selected_.begin());
    const bool same = std::all_of(selected_.begin(), selected_.end(), [&](const RenderTarget& target) { return MaterialIdOf(settings_, target) == first; });
    return same ? first : kMixed;
}

QString RenderPage::NameOfMaterial(const std::string& id) const {
    if (id.starts_with(kFolderMaterial)) {
        return QFileInfo(QString::fromStdString(id.substr(std::string_view(kFolderMaterial).size()))).fileName();
    }
    const auto* known = id.empty() ? nullptr : render::FindMaterial(id);
    return known ? QString::fromStdString(known->name) : tr("As in the model");
}

void RenderPage::ApplyMaterial(const std::string& materialId) {
    RenderSettings changed = settings_;
    if (selected_.empty()) {
        changed.material = materialId;
        changed.bodyMaterials.clear();
        changed.partMaterials.clear();
        changed.faceMaterials.clear();
    }
    for (const auto& target : selected_) { // A part comes after what it is in.
        if (target.face.empty()) {
            const auto* body = FindBody(target.body);
            std::erase_if(changed.partMaterials, [&](const auto& entry) {
                return entry.first.first == target.body && (target.part.empty() || IsWithin(entry.first.second, target.part));
            });
            std::erase_if(changed.faceMaterials, [&](const auto& entry) {
                return entry.first.first == target.body &&
                       (target.part.empty() || (body && IsWithin(PartWithFace(*body, IndexOf(body->faces, entry.first.second)).part, target.part)));
            });
        }
        const auto set = [&](const std::string& id) {
            const auto put = [&id](auto& materials, const auto& key) {
                materials.erase(key);
                if (!id.empty()) {
                    materials[key] = id;
                }
            };
            if (!target.face.empty()) {
                put(changed.faceMaterials, std::pair(target.body, target.face));
            } else if (!target.part.empty()) {
                put(changed.partMaterials, std::pair(target.body, target.part));
            } else {
                put(changed.bodyMaterials, target.body);
            }
        };
        set(materialId);
        if (materialId.empty() && !MaterialIdOf(changed, target).empty()) {
            set(kModelMaterial); // Otherwise it would get the material of what is around it.
        }
    }
    Change(changed, {});
}

void RenderPage::MarkSelection() {
    if (selected_.empty() || !prepared_ || quick_) {
        canvas_->ShowMark({});
        return;
    }
    const QRectF place = canvas_->PictureRect();
    constexpr int kStep = 3;
    const int width = static_cast<int>(place.width()) / kStep;
    const int height = static_cast<int>(place.height()) / kStep;
    if (width < 3 || height < 3) {
        return;
    }
    // Which of the selected things each face belongs to, from 1
    std::map<std::string, std::vector<int>> wanted;
    int count = 0;
    for (const auto& target : selected_) {
        ++count;
        const auto* body = FindBody(target.body);
        if (!body) {
            continue;
        }
        auto& faces = wanted.try_emplace(body->id, body->faces.size(), 0).first->second;
        const auto fill = [&](int first, int end) { std::fill(faces.begin() + first, faces.begin() + end, count); };
        if (const int face = IndexOf(body->faces, target.face); face >= 0) {
            fill(face, face + 1);
        } else if (target.part.empty()) {
            fill(0, static_cast<int>(faces.size()));
        }
        for (const auto& part : body->parts) {
            if (part.path == target.part) {
                fill(part.firstFace, part.endFace);
            }
        }
    }
    std::vector<int> inside(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    const auto at = [width](int x, int y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x); };
    const auto camera = CurrentCamera();
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto hit = render::PickInPicture(*prepared_, camera, place.width() / place.height(), (x + 0.5) / width, (y + 0.5) / height);
            if (const auto body = hit ? wanted.find(hit->bodyId) : wanted.end(); body != wanted.end() && hit->face >= 0) {
                const auto face = static_cast<std::size_t>(hit->face);
                inside[at(x, y)] = face < body->second.size() ? body->second[face] : 0;
            }
        }
    }
    QImage mark(width, height, QImage::Format_ARGB32_Premultiplied);
    mark.fill(Qt::transparent);
    const QRgb color = qPremultiply(qRgba(0x1e, 0x88, 0xff, 230));
    for (int y = 1; y + 1 < height; ++y) {
        for (int x = 1; x + 1 < width; ++x) {
            const int own = inside[at(x, y)];
            if (own != 0 && (inside[at(x - 1, y)] != own || inside[at(x + 1, y)] != own || inside[at(x, y - 1)] != own || inside[at(x, y + 1)] != own)) {
                mark.setPixel(x, y, color);
            }
        }
    }
    canvas_->ShowMark(mark);
}

// --- Pictures of the materials ---

void RenderPage::StartThumbnails() {
    if (thumbnails_.joinable()) {
        stopThumbnails_ = true;
        thumbnails_.join();
        stopThumbnails_ = false;
    }
    std::vector<render::Material> wanted;
    for (const auto& [id, material] : folders_) {
        if (!Thumbnails().contains(QString::fromStdString(id))) {
            wanted.push_back(material);
            wanted.back().imageSize = 20.0F;
        }
    }
    for (const auto& material : render::MaterialLibrary()) {
        if (!Thumbnails().contains(QString::fromStdString(material.id))) {
            wanted.push_back(material);
        }
    }
    if (wanted.empty()) {
        return;
    }
    const int size = static_cast<int>((byTouch_ ? kTouchThumbnail : kThumbnail) * devicePixelRatioF());
    thumbnails_ = std::thread([this, wanted = std::move(wanted), size]() {
        const auto ball = Ball();
        std::shared_ptr<render::PreparedScene> earlier;
        for (const auto& material : wanted) {
            render::Scene scene;
            scene.objects.push_back({ball, material, {}});
            scene.ground = render::Ground::None;
            // Clear materials need something behind them.
            const bool clear = material.transmission > 0.0F;
            scene.backdrop = clear ? render::Backdrop::Surroundings : render::Backdrop::Transparent;
            auto prepared = earlier ? std::make_shared<render::PreparedScene>(std::move(scene), *earlier)
                                    : std::make_shared<render::PreparedScene>(std::move(scene));
            earlier = prepared;
            render::Camera camera;
            camera.position = {0.0F, -60.0F, 14.0F};
            camera.viewAngle = 20.0F;
            const auto picture = render::RenderPicture(prepared, camera, {size, size}, 24, {}, &stopThumbnails_);
            if (!picture || stopThumbnails_) {
                return;
            }
            const QImage image = ToImage(*picture, !clear);
            QMetaObject::invokeMethod(this, [this, id = QString::fromStdString(material.id), image]() { ShowThumbnail(id, image); },
                                      Qt::QueuedConnection);
        }
    });
}

void RenderPage::ShowThumbnail(const QString& id, const QImage& image) {
    Thumbnails()[id] = image;
    emit Changed(shell::RenderChange::Pictures);
    for (int i = 0; i < materials_->count(); ++i) {
        if (materials_->item(i)->data(kIdRole).toString() == id) {
            materials_->item(i)->setIcon(QIcon(QPixmap::fromImage(image)));
        }
    }
}

// --- For the tablet ---

void RenderPage::UseByTouch(bool on) {
    if (byTouch_ == on) {
        return;
    }
    byTouch_ = on;
    // PaintPage gives the canvas the size of the tablet's view, so no layout may change it.
    canvasColumn_->removeWidget(canvas_);
    if (!on) {
        canvasColumn_->insertWidget(0, canvas_, 1);
    }
    canvas_->SetByTouch(on);
    if (on && paused_) {
        SetActive(true);
    }
}

shell::HostRenderState RenderPage::State() const {
    shell::HostRenderState state;
    state.open = true;
    state.canUndo = !undo_.empty();
    state.canRedo = !redo_.empty();
    state.material = MaterialOfSelection();
    state.progress = progressLabel_->text().toStdString();
    if (saver_) {
        state.saving = static_cast<double>(saveProgress_->value()) / std::max(1, saveProgress_->maximum());
    }
    return state;
}

bool RenderPage::IsColor(const QWidget* input) const {
    return input == topColor_ || input == bottomColor_ || input == lampColor_;
}

QWidget* RenderPage::PageOf(Panel panel) const {
    const auto* scroll = qobject_cast<QScrollArea*>(panels_->widget(static_cast<int>(panel)));
    return scroll ? scroll->widget() : nullptr;
}

std::vector<shell::HostControl> RenderPage::Controls(Panel panel) const {
    using Kind = shell::HostControl::Kind;
    std::vector<shell::HostControl> out;
    const auto* page = PageOf(panel);
    const auto forms = page->findChildren<QFormLayout*>();
    for (auto* input : page->findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
        const bool putAway = input->testAttribute(Qt::WA_WState_ExplicitShowHide) && input->testAttribute(Qt::WA_WState_Hidden);
        if (input->objectName().isEmpty() || putAway) {
            continue; // Notes have no name.
        }
        shell::HostControl control;
        QString label = input->accessibleName();
        for (const auto* form : forms) {
            if (const auto* text = qobject_cast<QLabel*>(form->labelForField(input))) {
                label = text->text();
            }
        }
        if (const auto* box = qobject_cast<QComboBox*>(input)) {
            control.kind = Kind::Choice;
            control.value = box->currentIndex();
            control.text = box->currentText().toStdString();
            for (int i = 0; i < box->count(); ++i) {
                control.choices.push_back(box->itemText(i).toStdString());
            }
        } else if (input == parts_) {
            control.kind = Kind::Choice;
            for (std::size_t i = 0; i < partItems_.size(); ++i) {
                int depth = 0;
                for (const auto* around = partItems_[i]->parent(); around; around = around->parent()) {
                    ++depth;
                }
                control.choices.push_back((QString(4 * depth, QChar(0x00A0)) + partItems_[i]->text(0)).toStdString());
                if (control.text.empty() && partItems_[i]->isSelected()) {
                    control.value = static_cast<double>(i);
                    control.text = (selected_.size() > 1 ? tr("%1 parts").arg(selected_.size()) : partItems_[i]->text(0)).toStdString();
                }
            }
        } else if (const auto* number = qobject_cast<QDoubleSpinBox*>(input)) {
            control = {Kind::Number, {}, {}, number->text().toStdString(), number->value(), number->minimum(), number->maximum(),
                       number->suffix().trimmed().toStdString(), {}, true};
        } else if (const auto* count = qobject_cast<QSpinBox*>(input)) {
            control = {Kind::Number, {}, {}, count->text().toStdString(), static_cast<double>(count->value()),
                       static_cast<double>(count->minimum()), static_cast<double>(count->maximum()), count->suffix().trimmed().toStdString(), {}, true};
        } else if (const auto* slider = qobject_cast<QSlider*>(input)) {
            control = {Kind::Slider, {}, {}, {}, static_cast<double>(slider->value()), static_cast<double>(slider->minimum()),
                       static_cast<double>(slider->maximum()), {}, {}, true};
        } else if (const auto* check = qobject_cast<QCheckBox*>(input)) {
            control.kind = Kind::Switch;
            control.value = check->isChecked() ? 1.0 : 0.0;
            label = check->text();
        } else if (const auto* button = qobject_cast<QPushButton*>(input)) {
            const bool isColor = IsColor(input);
            control.kind = isColor ? Kind::Color : Kind::Button;
            (isColor ? control.text : control.label) = button->text().remove(QStringLiteral("...")).toStdString();
        } else if (const auto* text = qobject_cast<QLabel*>(input)) {
            control.text = text->text().toStdString();
        } else {
            continue; // The tablet has its own list of materials, search and progress bar.
        }
        control.id = input->objectName().toStdString();
        if (control.label.empty()) {
            control.label = label.remove(QLatin1Char(':')).toStdString();
        }
        control.usable = input->isEnabled();
        out.push_back(std::move(control));
    }
    return out;
}

void RenderPage::SetControl(const QString& name, double value) {
    auto* input = panels_->findChild<QWidget*>(name);
    if (!input || !input->isEnabled()) {
        return;
    }
    if (value >= 0.0 && input == lampColor_) {
        SetLamp({}, [&](RenderLamp& lamp) { lamp.color = QColor::fromRgb(static_cast<QRgb>(value)); });
    } else if (value >= 0.0 && IsColor(input)) {
        const QColor color = QColor::fromRgb(static_cast<QRgb>(value));
        Set(QString(), [&](RenderSettings& s) { (input == topColor_ ? s.backdropTop : s.backdropBottom) = color; });
    } else if (input == parts_) {
        if (value >= 0.0 && value < static_cast<double>(partItems_.size())) {
            const RenderTarget target = TargetOf(*partItems_[static_cast<std::size_t>(value)]);
            if (target.body.empty()) {
                Select({});
            } else if (several_->isChecked()) {
                Toggle(target);
            } else {
                Select({target});
            }
        }
    } else if (auto* box = qobject_cast<QComboBox*>(input)) {
        box->setCurrentIndex(static_cast<int>(value));
    } else if (auto* number = qobject_cast<QDoubleSpinBox*>(input)) {
        number->setValue(value);
    } else if (auto* count = qobject_cast<QSpinBox*>(input)) {
        count->setValue(static_cast<int>(std::lround(std::clamp(value, 0.0, 1.0e6))));
    } else if (auto* slider = qobject_cast<QSlider*>(input)) {
        slider->setValue(static_cast<int>(std::lround(value)));
    } else if (auto* check = qobject_cast<QCheckBox*>(input)) {
        check->setChecked(value != 0.0);
    } else if (auto* button = qobject_cast<QPushButton*>(input)) {
        button->click();
    }
}

std::vector<shell::HostMaterial> RenderPage::ListedMaterials() const {
    std::vector<shell::HostMaterial> out;
    for (int i = 0; i < materials_->count(); ++i) {
        const auto* item = materials_->item(i);
        out.push_back({item->data(kIdRole).toString().toStdString(), item->text().toStdString()});
    }
    return out;
}

void RenderPage::Search(const QString& text) {
    search_->setText(text);
}

QImage RenderPage::MaterialPicture(const QString& id) {
    const auto found = Thumbnails().find(id);
    return found == Thumbnails().end() ? QImage() : found->second;
}

} // namespace spark3d::ui::desktop
