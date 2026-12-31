#pragma once

#include "render_settings.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <QObject>
#include <QString>

#include <functional>
#include <memory>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QFormLayout;
class QLabel;
class QSlider;
class QSpinBox;

namespace spark3d::bim {
struct EyePlace;
}

namespace spark3d::ui::desktop {

struct RenderBuilding;

/// The inputs in the panels of the Render tab that only a building has: the sun by place and time, the trees, and
/// places to look from. They are hidden while the document has no building.
class RenderBuildingInputs final : public QObject {
    Q_OBJECT

public:
    struct Host {
        /// Changes the settings, as one step for undo with others of the same kind that follow quickly.
        std::function<void(const QString& kind, const std::function<void(RenderSettings&)>&)> change;
        std::function<void(const viewport::CameraState&)> look;
    };
    RenderBuildingInputs(Host host, QObject* parent);

    void AddSun(QFormLayout& form);
    void AddTrees(QFormLayout& form);
    void AddPlaces(QFormLayout& form);

    /// Null when the document has none.
    void SetBuilding(std::shared_ptr<const RenderBuilding> building);
    [[nodiscard]] const RenderBuilding* Building() const { return building_.get(); }
    void ShowSettings(const RenderSettings& settings);

private:
    /// What the sun does at the chosen moment, in words
    [[nodiscard]] QString SunText(const RenderSettings& settings) const;
    [[nodiscard]] QString NameOf(const bim::EyePlace& place) const;
    void Change(const char* kind, const std::function<void(RenderSettings&)>& edit);

    Host host_;
    std::shared_ptr<const RenderBuilding> building_;
    bool isFilling_ = false;

    QFormLayout* sunForm_ = nullptr;
    QCheckBox* byPlace_ = nullptr;
    QComboBox* month_ = nullptr;
    QSpinBox* day_ = nullptr;
    QSlider* time_ = nullptr;
    QDoubleSpinBox* zone_ = nullptr;
    QLabel* sunText_ = nullptr;
    QFormLayout* treeForm_ = nullptr;
    QSpinBox* trees_ = nullptr;
    QFormLayout* placeForm_ = nullptr;
    QComboBox* places_ = nullptr;
};

} // namespace spark3d::ui::desktop
