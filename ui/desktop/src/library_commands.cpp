// The Content Center: standard parts that are built from tables when an assembly needs them.
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include "feature_form.hpp"
#include "parameter_dialog.hpp"
#include "numbered_name.hpp"
#include "spark3d/document/component.hpp"
#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/fastener_stack.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QToolButton>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using document::FeatureNode;
using document::FeatureType;
using generators::LibraryFamily;
using generators::LibraryGroup;
using generators::LibraryItem;
using generators::LibrarySize;

namespace {

constexpr double kInch = 25.4;

const LibrarySize* SizeOf(const LibraryFamily& family, const std::string& name) {
    const auto found = std::find_if(family.sizes.begin(), family.sizes.end(), [&](const auto& s) { return s.name == name; });
    return found == family.sizes.end() ? nullptr : &*found;
}

/// The largest size that goes into a hole or on a shaft of this diameter. The coarse thread comes first.
const LibrarySize* SizeFor(const LibraryFamily& family, double diameter) {
    const LibrarySize* best = nullptr;
    for (const auto& size : family.sizes) {
        const double d = size.values.front();
        if (d <= diameter + 0.02 && (!best || d > best->values.front() + 1.0e-6)) {
            best = &size;
        }
    }
    return best;
}

/// These go through a hole or around a thread. The others can also fit the outside of a shaft.
bool IsFastener(LibraryGroup group) {
    return group == LibraryGroup::Bolts || group == LibraryGroup::SetScrews || group == LibraryGroup::Nuts ||
           group == LibraryGroup::Washers || group == LibraryGroup::Rivets;
}

/// The usual length closest to `wanted`.
double Nearest(const std::vector<double>& lengths, double wanted) {
    return *std::min_element(lengths.begin(), lengths.end(),
                             [&](double a, double b) { return std::abs(a - wanted) < std::abs(b - wanted); });
}

/// Puts another list into a choice and selects the entry with `data`, or else the first one.
void Refill(QComboBox* choice, const std::vector<std::pair<QString, QVariant>>& entries, const QVariant& data) {
    choice->clear();
    for (const auto& [text, value] : entries) {
        choice->addItem(text, value);
    }
    choice->setCurrentIndex(std::max(0, choice->findData(data)));
}

/// What the lists of the panel are filled for.
struct Shown {
    int units = -1;
    int group = -1;
    std::string family;
    std::string size;
    std::string seat;
    bool lengthChosen = false; // By the user
};

} // namespace

void DesktopWorkspace::OnPlaceFastener() {
    if (lastStandardPart_.empty()) {
        lastStandardPart_ = generators::LibraryKey({"iso-4017", "M8", 30.0});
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
    if (PutOnSeat(f, seat, false, tr("Placed %1.").arg(QString::fromStdString(f.component->name)))) {
        lastStandardPart_ = f.componentFile;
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
    LibraryItem item = generators::ReadLibraryKey(start_.componentFile).value_or(LibraryItem{});
    const auto* known = generators::FindLibraryFamily(item.family);
    if (!known) { // Made by a newer version
        item = {"iso-4017", "M8", 30.0};
        known = generators::FindLibraryFamily(item.family);
    }

    auto* units = panel_.AddChoice(QStringLiteral("units"), Tr("Units:"), {Tr("Metric"), Tr("Inch")});
    units->setCurrentIndex(known->inch ? 1 : 0);
    auto* group = panel_.AddChoice(QStringLiteral("group"), Tr("Category:"), {});
    auto* family = panel_.AddChoice(QStringLiteral("family"), Tr("Type:"), {});
    auto* size = panel_.AddChoice(QStringLiteral("size"), Tr("Size:"), {});
    auto* length = panel_.AddChoice(QStringLiteral("length"), Tr("Length:"), {});
    const double mm = item.length * (known->inch ? kInch : 1.0);
    auto* cut = panel_.AddLength(QStringLiteral("cutLength"), Tr("Length:"), mm > 0.0 ? mm : 1000.0, 1.0, 50'000.0);
    auto* seat = Pick("seat", Tr("Sits on:"), Tr("Select a hole edge or a face"),
                      {Kind::Face, Kind::Edge}, false, true);
    if (IsNew() && seat->Takes(offered_.kind)) {
        panel_.SetItems(seat, {offered_});
        offered_ = {};
    }
    auto* modeled = panel_.AddCheck(QStringLiteral("modeled"), Tr("Cut the thread into the solid"), item.modeledThread);
    auto* over = panel_.AddCheck(QStringLiteral("turnOver"), Tr("Turn over"), false);
    const auto place = Placement();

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
    const auto chosen = [=]() -> const LibraryFamily* {
        return generators::FindLibraryFamily(family->currentData().toString().toStdString());
    };
    auto shown = std::make_shared<Shown>();
    QObject::connect(length, &QComboBox::activated, &panel_, [shown]() { shown->lengthChosen = true; });
    OnChange([=, this]() {
        const bool inch = units->currentIndex() == 1;
        if (shown->units != units->currentIndex()) {
            shown->units = units->currentIndex();
            std::vector<std::pair<QString, QVariant>> groups;
            for (int i = 0; i < generators::kLibraryGroups; ++i) {
                const auto& all = generators::LibraryFamilies();
                const auto kind = static_cast<LibraryGroup>(i);
                if (std::any_of(all.begin(), all.end(), [&](const auto& f) { return f.group == kind && f.inch == inch; })) {
                    groups.emplace_back(QString::fromStdString(generators::LibraryGroupName(kind)), i);
                }
            }
            const auto before = shown->group < 0 ? static_cast<int>(known->group) : shown->group;
            Refill(group, groups, before);
            shown->group = -1;
        }
        if (shown->group != group->currentData().toInt()) {
            shown->group = group->currentData().toInt();
            std::vector<std::pair<QString, QVariant>> families;
            for (const auto& f : generators::LibraryFamilies()) {
                if (static_cast<int>(f.group) == shown->group && f.inch == inch) {
                    families.emplace_back(QString::fromStdString(f.name + ", " + f.standard), QString::fromStdString(f.id));
                }
            }
            Refill(family, families, QString::fromStdString(shown->family.empty() ? known->id : shown->family));
        }
        const auto* now = chosen();
        const auto* last = generators::FindLibraryFamily(shown->family);
        const bool other = shown->family != now->id;
        const auto on = seated();
        const std::string at = seat->items.empty() ? std::string() : seat->BodyId() + "/" + seat->FirstId() + (over->isChecked() ? "/over" : "");
        const bool isMoved = shown->seat != at;
        std::string wanted = shown->size.empty() ? item.size : shown->size;
        if (other) {
            std::vector<std::pair<QString, QVariant>> sizes;
            for (const auto& s : now->sizes) {
                sizes.emplace_back(QString::fromStdString(s.name), QString::fromStdString(s.name));
            }
            Refill(size, sizes, QString::fromStdString(wanted));
        }
        // A new hole, or another kind of part for it, asks for the size that fits.
        if (on && on->diameter > 0.0 && now->group != LibraryGroup::Steel && (shown->seat != at || other)) {
            if (const auto* fits = SizeFor(*now, IsFastener(now->group) ? on->innerDiameter : on->diameter)) {
                size->setCurrentIndex(size->findData(QString::fromStdString(fits->name)));
            }
        }
        shown->seat = at;
        const std::string name = size->currentData().toString().toStdString();
        const auto* row = SizeOf(*now, name);
        const bool isNewSize = other || shown->size != name;
        if (isNewSize) {
            double before = length->count() > 0 ? length->currentData().toDouble() : item.length;
            if (last && last->inch != now->inch) {
                before *= last->inch ? kInch : 1.0 / kInch;
            }
            std::vector<std::pair<QString, QVariant>> lengths;
            for (const double l : row->lengths) {
                lengths.emplace_back(QString::fromStdString(generators::LibraryLengthText(*now, l)), l);
            }
            Refill(length, lengths, {});
            if (!row->lengths.empty()) {
                length->setCurrentIndex(length->findData(Nearest(row->lengths, before)));
            }
        }
        // A new screw starts with the length that the parts under its head need.
        if (IsNew() && on && !shown->lengthChosen && (isMoved || isNewSize)) {
            auto under = on->place;
            if (over->isChecked()) {
                under.normal = {-under.normal.x, -under.normal.y, -under.normal.z};
            }
            if (const auto fits = document::LengthForParts(workspace_.session_, {now->id, name, 0.0}, under)) {
                length->setCurrentIndex(length->findData(*fits));
            }
        }
        if (now->anyLength && other && !shown->family.empty()) {
            // Steel and rods start with a length that suits them, unless the last part had one too.
            if (!last || !last->anyLength || last->inch != now->inch) {
                cut->setValue(row->lengths[row->lengths.size() / 3] * (now->inch ? kInch : 1.0));
            }
        }
        shown->family = now->id;
        shown->size = name;
        panel_.SetShown(length, !row->lengths.empty() && !now->anyLength);
        panel_.SetShown(cut, now->anyLength);
        panel_.SetShown(modeled, generators::CanCutThread({now->id, name, 1.0}));
        for (auto* field : place) {
            panel_.SetShown(field, !on);
        }
    });

    OnRead([=, this](FeatureNode& f) {
        const auto* now = chosen();
        LibraryItem read{now->id, size->currentData().toString().toStdString(), 0.0};
        if (now->anyLength) {
            read.length = cut->value() / (now->inch ? kInch : 1.0);
        } else if (length->count() > 0) {
            read.length = length->currentData().toDouble();
        }
        read.modeledThread = modeled->isChecked() && generators::CanCutThread(read);
        const std::string before = f.component ? f.component->name + ":" : ":";
        f.componentFile = generators::LibraryKey(read);
        f.component = workspace_.components_.Load(f.componentFile);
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
