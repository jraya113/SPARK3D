// The pictures of materials, and what the tablet sees and changes.
#include "render_page.hpp"

#include "render_canvas.hpp"
#include "render_page_parts.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace spark3d::ui::desktop {

using namespace detail;

namespace {

constexpr int kTouchThumbnail = 64;

/// A ball for the thumbnails.
std::shared_ptr<const render::Mesh> Ball() {
    auto mesh = std::make_shared<render::Mesh>();
    constexpr int kAround = 48;
    constexpr int kDown = 24;
    constexpr float kPi = std::numbers::pi_v<float>;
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
