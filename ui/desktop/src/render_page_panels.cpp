// The panels beside the picture, as they are built.
#include "render_page.hpp"

#include "file_dialogs.hpp"
#include "picked_file.hpp"
#include "render_building.hpp"
#include "render_canvas.hpp"
#include "render_page_parts.hpp"
#include "value_box.hpp"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <array>
#include <cmath>
#include <numbers>
#include <set>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;

namespace {

constexpr int kPartListHeight = 120;
constexpr std::array<int, 4> kPasses{32, 128, 512, 2048};
constexpr std::array<double, 7> kApertures{0.0, 1.4, 2.8, 5.6, 8.0, 16.0, 32.0};

QSlider* MakeSlider(QWidget* parent, const char* name, int least, int most) {
    auto* slider = new QSlider(Qt::Horizontal, parent);
    slider->setObjectName(QLatin1String(name));
    slider->setRange(least, most);
    return slider;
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

} // namespace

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

namespace {

QDoubleSpinBox* Number(const char* name, double least, double most, const QString& unit, QWidget* page) {
    auto* box = new QDoubleSpinBox(page);
    box->setObjectName(QLatin1String(name));
    box->setRange(least, most);
    box->setDecimals(1);
    box->setSuffix(unit);
    box->setKeyboardTracking(false);
    return box;
}

} // namespace

void RenderPage::AddLamps(QWidget* page, QFormLayout* form) {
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
    lampSize_ = new ValueBox({}, page);
    lampSize_->setObjectName(QStringLiteral("renderLampSize"));
    lampSize_->setRange(0.1, 10000.0);
    lampSize_->setKeyboardTracking(false);
    lampSize_->setToolTip(tr("Large lamps make soft shadows"));
    form->addRow(tr("Lamp diameter:"), lampSize_);
    lampBeam_ = Number("renderLampBeam", 0.0, 170.0, tr("°"), page);
    lampBeam_->setDecimals(0);
    lampBeam_->setSpecialValueText(tr("To all sides"));
    form->addRow(tr("Beam:"), lampBeam_);
    const std::array<const char*, 3> placeNames{"renderLampX", "renderLampY", "renderLampZ"};
    const std::array<const char*, 3> targetNames{"renderLampTargetX", "renderLampTargetY", "renderLampTargetZ"};
    const std::array<QString, 3> axes{QStringLiteral("X"), QStringLiteral("Y"), QStringLiteral("Z")};
    AddPlace(lampPlace_, placeNames, tr("Place:"), tr("Lamp %1"), &RenderLamp::position, axes, form, page);
    AddPlace(lampTarget_, targetNames, tr("Shines at:"), tr("Shines at %1"), &RenderLamp::target, axes, form, page);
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
}

void RenderPage::AddPlace(std::array<QDoubleSpinBox*, 3>& boxes, const std::array<const char*, 3>& names, const QString& title,
                          const QString& spoken, kernel::Vec3 RenderLamp::*member, const std::array<QString, 3>& axes,
                          QFormLayout* form, QWidget* page) {
    auto* line = new QHBoxLayout;
    line->setSpacing(3);
    for (std::size_t i = 0; i < 3; ++i) {
        boxes[i] = Number(names[i], -1.0e6, 1.0e6, {}, page);
        boxes[i]->setButtonSymbols(QAbstractSpinBox::NoButtons);
        boxes[i]->setMinimumWidth(40);
        boxes[i]->setAccessibleName(spoken.arg(axes[i]));
        boxes[i]->setToolTip(tr("%1 in millimeters").arg(axes[i]));
        line->addWidget(boxes[i], 1);
        connect(boxes[i], &QDoubleSpinBox::valueChanged, this, [this, i, member](double value) {
            SetLamp(QStringLiteral("lampPlace"), [&](RenderLamp& lamp) {
                auto& point = lamp.*member;
                (i == 0 ? point.x : i == 1 ? point.y
                                           : point.z) = value;
            });
        });
    }
    form->addRow(title, line);
}

QWidget* RenderPage::ConnectLighting(QWidget* page) {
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

    AddLamps(page, form);

    return ConnectLighting(page);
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

} // namespace spark3d::ui::desktop
