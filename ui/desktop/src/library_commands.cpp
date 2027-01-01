// The Content Center: standard parts that are built from tables when an assembly needs them.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "custom_part_files.hpp"
#include "feature_form.hpp"
#include "library_picker.hpp"
#include "numbered_name.hpp"
#include "parameter_dialog.hpp"
#include "seat_places.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/length_unit.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <QCheckBox>

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using document::FeatureNode;
using document::FeatureType;

namespace {

/// Puts each part on its seat and holds it there, all as one step for Undo.
document::CommandResult PutOnSeats(document::ICommandSession& session, std::vector<FeatureNode> parts, const std::vector<std::string>& seats) {
    const auto next = session.Copy();
    auto all = next->ListFeatures();
    for (auto& part : parts) {
        part.name = NumberedName(part.name, all);
        all.push_back(part);
    }
    if (const auto put = next->AddFeatures(parts); !put.ok) {
        return put;
    }
    all = next->ListFeatures(); // The new ones are the last.
    const std::size_t first = all.size() - parts.size();
    std::vector<FeatureNode> holds;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (auto hold = document::HoldOnSeat(*next, seats.at(i), all[first + i].outputBodyId)) {
            hold->name = NumberedName(hold->name, all);
            all.push_back(*hold);
            holds.push_back(std::move(*hold));
        }
    }
    if (!holds.empty() && !next->AddFeatures(holds).ok) {
        for (const auto& hold : holds) {
            (void)next->AddFeature(hold); // On a copy in a pattern, the part only stands in its place.
        }
    }
    return session.Adopt("PutOnSeat", *next);
}

} // namespace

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
    std::vector<std::string> seats;
    std::vector<FeatureNode> parts;
    {
        ParameterDialog panel(tr("Content Center"), this);
        FeatureForm form(*this, panel, f);
        if (!form.Build() || !form.Run()) {
            return;
        }
        f = form.Read();
        seats = form.SeatItems();
        parts = form.AlsoMake();
    }
    const bool isStandard = generators::IsLibraryKey(f.componentFile);
    if (!isStandard && !LoadPart(f.componentFile)) {
        return; // Such as the open part itself
    }
    const QString name = QString::fromStdString(f.component->name);
    bool isPlaced = false;
    if (parts.empty()) {
        isPlaced = PutOnSeat(f, seats.empty() ? std::string() : seats.front(), false, tr("Placed %1.").arg(name));
    } else {
        parts.insert(parts.begin(), f);
        isPlaced = Report(PutOnSeats(session_, parts, seats), tr("Placed %1 x %2.").arg(parts.size()).arg(name));
    }
    if (isPlaced) {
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
    PickField wanted;
    wanted.request = IsNew() ? Tr("Select hole edges or faces, one for each part") : Tr("Select a hole edge or a face");
    wanted.kinds = {Kind::Face, Kind::Edge};
    wanted.many = wanted.manyBodies = wanted.mixed = IsNew();
    wanted.optional = true;
    auto* seat = panel_.AddPickField(QStringLiteral("seat"), Tr("Sits on:"), wanted);
    if (IsNew() && seat->Takes(offered_.kind)) {
        std::vector<viewport::SelectionInfo> offered;
        std::ranges::copy_if(offeredItems_, std::back_inserter(offered), [seat](const auto& other) { return seat->Takes(other.kind); });
        panel_.SetItems(seat, offered.empty() ? std::vector{offered_} : offered);
        offered_ = {};
    }
    if (IsNew()) {
        AddEqualHoles(seat, []() { return true; });
    }
    auto* picker = new LibraryPicker(panel_, item, std::move(custom), this);
    picker->AddThread(item.modeledThread);
    auto* over = panel_.AddCheck(QStringLiteral("turnOver"), Tr("Turn over"), false);
    const auto place = Placement();
    if (!problem.isEmpty()) {
        emit workspace_.StatusMessage(problem);
    }

    const auto places = std::make_shared<SeatPlaces>(workspace_.session_);
    OnChange([=, this]() {
        const auto on = places->Of(*seat, over->isChecked());
        LibraryPicker::LengthFor lengthFor;
        if (IsNew() && !on.empty()) {
            lengthFor = [places, on](const generators::LibraryItem& screw) { return places->LongestFor(screw, on); };
        }
        picker->Refresh(SeatPlaces::Decisive(on, IsNew()), lengthFor);
        for (auto* field : place) {
            panel_.SetShown(field, on.empty());
        }
        panel_.SetHint(IsNew() ? places->Advice(picker->File(), on) : QString());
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
        isTurnedOver_ = over->isChecked();
        seatItems_.clear();
        alsoMake_.clear();
        const auto on = places->Of(*seat, isTurnedOver_);
        if (on.empty() && isTurnedOver_) { // Around its own X axis
            f.plane.normal = Opposite(f.plane.normal);
        }
        for (const auto& [id, sits] : on) {
            auto& part = seatItems_.empty() ? f : alsoMake_.emplace_back(f);
            part.plane = sits.place;
            seatItems_.push_back(id);
        }
    });
}

} // namespace spark3d::ui::desktop
