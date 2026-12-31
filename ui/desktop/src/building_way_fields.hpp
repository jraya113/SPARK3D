// How the panels of the Building tab ask where a new part goes
#pragma once

#include "building_clicks.hpp"
#include "building_fields.hpp"
#include "building_forms.hpp"
#include "building_type_fields.hpp"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

/// How the user says where a part goes: by clicks in the view, when there is one, by typed places, or along a sketch
class WayChoice {
public:
    WayChoice(ParameterDialog& panel, BuildingClicks& clicks, const QString& typed, const QStringList& sketches = {}) : clicks_(clicks) {
        QStringList ways;
        if (clicks.HasView()) {
            ways << BuildingForms::Tr("By clicking in the view");
        }
        ways << typed;
        box_ = panel.AddChoice(QStringLiteral("way"), BuildingForms::Tr("Where:"), ways + sketches);
        panel.SetShown(box_, box_->count() > 1);
    }
    [[nodiscard]] bool IsClicked() const { return clicks_.HasView() && box_->currentIndex() == 0; }
    [[nodiscard]] bool IsTyped() const { return Sketch() == -1; }
    /// The number of the sketch. Below 0 for none
    [[nodiscard]] int Sketch() const { return box_->currentIndex() - (clicks_.HasView() ? 2 : 1); }
    [[nodiscard]] QComboBox* Box() const { return box_; }
    /// Calls `show` now and after each other choice.
    void OnChoice(ParameterDialog& panel, std::function<void()> show) const {
        const auto all = [this, &panel, show = std::move(show)]() {
            show();
            if (!IsClicked()) {
                panel.SetHint({});
                panel.SetMessage({}); // Such as that nothing was clicked
            }
            clicks_.SetOn(IsClicked());
        };
        QObject::connect(box_, &QComboBox::currentIndexChanged, &panel, all);
        all();
    }

private:
    BuildingClicks& clicks_;
    QComboBox* box_ = nullptr;
};

/// The length that the next clicked line gets
inline ValueBox* AddNextLength(ParameterDialog& panel, BuildingClicks& clicks) {
    auto* box = panel.AddLength(QStringLiteral("nextLength"), BuildingForms::Tr("Next length (0 is free):"), 0.0, 0.0, kFar);
    clicks.SetLength([box]() { return Meters(box); });
    return box;
}

/// Shows the size and the material only while no type says them.
inline void HideWithType(ParameterDialog& panel, TypeFields& type, bim::IfcElementType kind, std::vector<QWidget*> replaced) {
    const auto show = [&panel, &type, replaced = std::move(replaced)]() {
        for (auto* each : replaced) {
            panel.SetShown(each, !type.IsChosen());
        }
    };
    QObject::connect(type.Box(), &QComboBox::currentIndexChanged, &panel, show);
    type.SetKind(kind);
}

inline bim::Result<std::string> NothingClicked() {
    return bim::Result<std::string>::Failure(BuildingForms::Tr("Click in the view first.").toStdString());
}

} // namespace spark3d::ui::desktop
