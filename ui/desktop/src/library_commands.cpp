// The Content Center: standard parts that are built from tables when an assembly needs them.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "custom_part_files.hpp"
#include "feature_form.hpp"
#include "library_picker.hpp"
#include "numbered_name.hpp"
#include "parameter_dialog.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/fastener_stack.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <QCheckBox>

#include <algorithm>
#include <optional>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

using document::FeatureNode;
using document::FeatureType;

void DesktopWorkspace::OnPlaceFastener() {
    if (lastStandardPart_.empty()) {
        lastStandardPart_ = generators::LibraryKey(Unit() == document::LengthUnit::Inch ? generators::LibraryItem{"asme-b18.2.1-hex", "1/4-20 UNC", 1.0}
                                                                                        : generators::LibraryItem{"iso-4017", "M8", 30.0});
    }
    FeatureNode f = NewFeature(FeatureType::Component, "");
    f.componentFile = lastStandardPart_;
    f.component = components_.Load(f.componentFile);
    f.parameters[document::param::kGrounded] = 0.0;
    if (const auto bounds = kernel::KernelAdapter::ComputeBoundingBox(f.component->shape)) {
        f.plane.origin = FreeSpot(-bounds.value.min.x);
    }
    std::string seat;
    {
        ParameterDialog panel(tr("Content Center"), this);
        FeatureForm form(*this, panel, f);
        if (!form.Build() || !form.Run()) {
            return;
        }
        f = form.Read();
        seat = form.SeatItem();
    }
    const bool isStandard = generators::IsLibraryKey(f.componentFile);
    if (!isStandard && !LoadPart(f.componentFile)) {
        return; // Such as the open part itself
    }
    if (PutOnSeat(f, seat, false, tr("Placed %1.").arg(QString::fromStdString(f.component->name)))) {
        SetLastCustomPart(isStandard ? QString() : QString::fromStdString(f.componentFile));
        if (isStandard) {
            lastStandardPart_ = f.componentFile;
        }
    }
}

bool DesktopWorkspace::PutOnSeat(const FeatureNode& part, const std::string& seatItem, bool isTurned, const QString& success) {
    const auto features = session_.ListFeatures();
    const auto old = std::find_if(features.begin(), features.end(), [&](const auto& f) {
        return !part.outputBodyId.empty() && document::HoldsOnSeat(f, part.outputBodyId);
    });
    const bool isHeld = old != features.end();
    if (seatItem.empty() && !(isHeld && isTurned)) {
        return part.id.empty() ? Commit(part, success) : ChangeFeature(part, success);
    }
    // The part and what holds it are one step for Undo.
    const auto next = session_.Copy();
    if (isHeld) {
        if (const auto freed = next->RemoveFeature(old->id); !freed.ok) {
            return Report(freed, {});
        }
    }
    auto placed = part;
    placed.name = part.id.empty() ? NumberedName(part.name, features) : part.name;
    const auto put = part.id.empty() ? next->AddFeature(placed) : next->UpdateFeature(placed);
    if (!put.ok) {
        return Report(put, {});
    }
    std::string body = part.outputBodyId;
    if (body.empty()) {
        body = next->ListFeatures().back().outputBodyId;
    }
    if (auto hold = document::HoldOnSeat(*next, seatItem.empty() ? old->toolFaceId : seatItem, body)) {
        hold->name = NumberedName(hold->name, next->ListFeatures());
        (void)next->AddFeature(*hold); // On a copy in a pattern, the part only stands in its place.
    }
    return Report(session_.Adopt("PutOnSeat", *next), success);
}

void FeatureForm::StandardPart() {
    const auto item = generators::ReadLibraryKey(start_.componentFile).value_or(generators::LibraryItem{});
    LibraryPicker::Custom custom;
    QString problem;
    if (IsNew()) {
        const auto folder = CustomParts();
        const auto own = folder.List();
        problem = own ? QString() : QString::fromStdString(own.error);
        const std::string last = LastCustomPart().toStdString();
        for (const auto& part : own.value) {
            custom.parts.push_back(part);
            custom.files.push_back(document::ComponentFileName(folder.PathOf(part)));
            custom.start = custom.files.back() == last ? last : custom.start;
        }
    }
    auto* picker = new LibraryPicker(panel_, item, std::move(custom), this);
    auto* seat = Pick("seat", Tr("Sits on:"), Tr("Select a hole edge or a face"),
                      {Kind::Face, Kind::Edge}, false, true);
    if (IsNew() && seat->Takes(offered_.kind)) {
        panel_.SetItems(seat, {offered_});
        offered_ = {};
    }
    picker->AddThread(item.modeledThread);
    auto* over = panel_.AddCheck(QStringLiteral("turnOver"), Tr("Turn over"), false);
    const auto place = Placement();
    if (!problem.isEmpty()) {
        emit workspace_.StatusMessage(problem);
    }

    const auto seated = [this, seat]() -> std::optional<document::Seat> {
        if (seat->items.empty()) {
            return std::nullopt;
        }
        const auto body = workspace_.session_.GetBodyShape(seat->BodyId());
        const int index = seat->items.back().occtIndex;
        if (!body) {
            return std::nullopt;
        }
        return seat->items.back().kind == Kind::Face ? document::SeatOnFace(body.value, index)
                                                     : document::SeatOnEdge(body.value, index);
    };
    OnChange([=, this]() {
        const auto on = seated();
        LibraryPicker::LengthFor lengthFor;
        if (IsNew() && on) {
            auto under = on->place;
            if (over->isChecked()) {
                under.normal = {-under.normal.x, -under.normal.y, -under.normal.z};
            }
            lengthFor = [this, under](const generators::LibraryItem& screw) { return document::LengthForParts(workspace_.session_, screw, under); };
        }
        picker->Refresh({on, seat->items.empty() ? std::string() : seat->BodyId() + "/" + seat->FirstId() + (over->isChecked() ? "/over" : "")},
                        lengthFor);
        for (auto* field : place) {
            panel_.SetShown(field, !on);
        }
    });

    OnRead([=, this](FeatureNode& f) {
        const std::string before = f.component ? f.component->name + ":" : ":";
        f.componentFile = picker->File();
        f.component = workspace_.components_.Load(f.componentFile);
        picker->ShowFacts(*f.component);
        if (IsNew()) {
            f.name = f.component->name + ":";
        } else if (f.name.starts_with(before)) { // Unless the user gave it another name
            f.name = f.component->name + ":" + f.name.substr(before.size());
        }
        const auto on = seated();
        if (on) {
            f.plane = on->place;
        }
        seatItem_ = on ? seat->FirstId() : std::string();
        isTurnedOver_ = over->isChecked();
        if (over->isChecked()) { // Around its own X axis
            auto& n = f.plane.normal;
            n = {-n.x, -n.y, -n.z};
        }
    });
}

} // namespace spark3d::ui::desktop
