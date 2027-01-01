// What the panels show and change, with Undo.
#include "render_page.hpp"

#include "file_dialogs.hpp"
#include "render_building.hpp"
#include "render_canvas.hpp"
#include "render_page_parts.hpp"
#include "value_box.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTimer>

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <tuple>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;

namespace {

constexpr std::size_t kMostUndo = 100;
constexpr auto kOneChange = std::chrono::milliseconds(1200);

void Choose(QComboBox* box, const QVariant& data) {
    box->setCurrentIndex(std::max(0, box->findData(data)));
}

} // namespace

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

} // namespace spark3d::ui::desktop
