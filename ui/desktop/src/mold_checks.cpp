// Draft Analysis and Wall Thickness. Both color the body while their panel is open.
#include "parameter_dialog.hpp"
#include "surface_painting.hpp"
#include "spark3d/document/plastic_rule.hpp"
#include "spark3d/inspection/surface_checks.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"
#include "spark3d/viewport/measurement.hpp"

#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QLabel>

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

void DesktopWorkspace::OnCheckDraft() {
    if (!RequireBodies()) {
        return;
    }
    ParameterDialog panel(tr("Draft Analysis"), this);
    auto* body = AddCheckedBody(panel);
    auto* axis = panel.AddChoice(QStringLiteral("axis"), tr("Mold opens along:"), {tr("X"), tr("Y"), tr("Z")});
    axis->setCurrentIndex(2);
    auto* flipped = panel.AddCheck(QStringLiteral("flipped"), tr("Cavity on the other side"), false);
    const auto rule = document::FindPlasticRule(session_.ListGlobalParameters());
    auto* angle = panel.AddAngle(QStringLiteral("angle"), tr("Wanted draft:"), rule ? rule->draftDegrees : 1.0, 0.0, 45.0);
    auto* note = panel.AddNote(QStringLiteral("facts"));
    note->setTextFormat(Qt::RichText);
    CheckedBody checked;
    const auto show = [&]() {
        using inspection::Release;
        checked.Follow(session_, *body);
        const double way = flipped->isChecked() ? -1.0 : 1.0;
        const kernel::Vec3 pull{axis->currentIndex() == 0 ? way : 0.0, axis->currentIndex() == 1 ? way : 0.0,
                                axis->currentIndex() == 2 ? way : 0.0};
        const auto check = checked.surface ? inspection::CheckDraft(checked.surface.value, pull, angle->value())
                                           : kernel::Result<inspection::DraftCheck>::Failure(checked.surface.error);
        panel.SetMessage(check || checked.id.empty() ? QString() : QString::fromStdString(check.error));
        note->setVisible(check.ok);
        if (viewport_) {
            viewport_->SetPainting(std::nullopt);
        }
        if (!check) {
            return;
        }
        static constexpr std::array kColors{kCavity, kCore, kWarning, kBad}; // By Release
        if (viewport_) {
            viewport_->SetPainting(Paint(check.value.surface, [&](std::size_t i) {
                return kColors[static_cast<std::size_t>(check.value.release[i])];
            }));
        }
        double all = 0.0;
        for (const double area : check.value.areas) {
            all += area;
        }
        const auto share = [&](Release r) { return Percent(all > 0.0 ? check.value.Area(r) / all : 0.0); };
        note->setText(QStringList{Legend(kCavity, tr("Cavity side: %1").arg(share(Release::Cavity))),
                                  Legend(kCore, tr("Core side: %1").arg(share(Release::Core))),
                                  Legend(kWarning, tr("Less than the wanted draft: %1").arg(share(Release::Shallow))),
                                  Legend(kBad, tr("Undercut, cannot come out: %1").arg(share(Release::Undercut)))}
                          .join(QStringLiteral("<br>")));
    };
    RunCheck(panel, show);
}

void DesktopWorkspace::OnCheckThickness() {
    if (!RequireBodies()) {
        return;
    }
    ParameterDialog panel(tr("Wall Thickness"), this);
    auto* body = AddCheckedBody(panel);
    const auto rule = document::FindPlasticRule(session_.ListGlobalParameters());
    auto* thin = panel.AddLength(QStringLiteral("least"), tr("Too thin below:"), rule ? rule->leastWall : 1.0, 0.0, 10000.0);
    auto* thick = panel.AddLength(QStringLiteral("most"), tr("Too thick above:"), rule ? rule->mostWall : 4.0, 0.0, 10000.0);
    auto* note = panel.AddNote(QStringLiteral("facts"));
    note->setTextFormat(Qt::RichText);
    CheckedBody checked;
    std::string measured;
    kernel::Result<inspection::ThicknessCheck> check;
    const auto show = [&]() {
        checked.Follow(session_, *body);
        if (measured != checked.id) { // Other limits only need other colors.
            measured = checked.id;
            check = checked.surface ? inspection::CheckThickness(checked.surface.value)
                                    : kernel::Result<inspection::ThicknessCheck>::Failure(checked.surface.error);
        }
        const bool ready = check.ok && !checked.id.empty();
        panel.SetMessage(ready || checked.id.empty() ? QString() : QString::fromStdString(check.error));
        note->setVisible(ready);
        if (viewport_) {
            viewport_->SetPainting(std::nullopt);
        }
        if (!ready) {
            return;
        }
        const double low = thin->value();
        const double high = std::max(low, thick->value());
        if (viewport_) {
            viewport_->SetPainting(Paint(check.value.surface, [&](std::size_t i) {
                const double t = check.value.thickness[i];
                return t < low ? kBad : t > high ? kWarning : kGood;
            }));
        }
        const double below = check.value.ShareBelow(low);
        const double above = check.value.ShareAbove(high);
        note->setText(QStringList{Legend(kBad, tr("Too thin: %1").arg(Percent(below))),
                                  Legend(kGood, tr("Good: %1").arg(Percent(std::max(0.0, 1.0 - below - above)))),
                                  Legend(kWarning, tr("Too thick: %1").arg(Percent(above))),
                                  tr("Thinnest: %1, thickest: %2")
                                      .arg(viewport::LengthText(check.value.least, Unit(), 2),
                                           viewport::LengthText(check.value.most, Unit(), 2))}
                          .join(QStringLiteral("<br>")));
    };
    RunCheck(panel, show);
}

PickField* DesktopWorkspace::AddCheckedBody(ParameterDialog& panel) {
    PickField wanted;
    wanted.request = tr("Select a body");
    wanted.kinds = {viewport::SelectionKind::Body};
    auto* field = panel.AddPickField(QStringLiteral("targetBody"), tr("Body:"), wanted);
    const auto bodies = session_.ListBodies();
    std::string id = selection_.bodyId;
    if (id.empty() && bodies.size() == 1) {
        id = bodies.front().id;
    }
    if (!id.empty()) {
        panel.SetItems(field, {{viewport::SelectionKind::Body, id, {}, -1, id}});
    } else {
        panel.Activate(field);
    }
    return field;
}

void DesktopWorkspace::RunCheck(ParameterDialog& panel, const std::function<void()>& show) {
    connect(&panel, &ParameterDialog::ValueChanged, &panel, show);
    connect(&panel, &ParameterDialog::FieldActivated, this, [this, &panel]() { ShowPickField(*panel.ActiveField()); });
    show();
    static_cast<void>(panel.Run());
    if (viewport_) {
        viewport_->SetPainting(std::nullopt);
        viewport_->SetGuides({});
    }
    ResetPicking();
}

} // namespace spark3d::ui::desktop
