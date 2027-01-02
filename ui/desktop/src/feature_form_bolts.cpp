// The holes of a bolted joint: many at once, on any face and any body.
#include "feature_form.hpp"

#include "spark3d/document/constraint_items.hpp"
#include "spark3d/document/fastener_places.hpp"

#include <QComboBox>

#include <algorithm>
#include <iterator>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::ui::desktop {

using document::FeatureNode;

namespace {

document::FastenerPick PickOf(const viewport::SelectionInfo& item) {
    return {item.bodyId, document::WithoutPoint(item.subId)};
}

} // namespace

PickField* FeatureForm::BoltHoles(const std::function<bool()>& inHoles) {
    PickField field;
    field.request = Tr("Select the holes, by their edges under the heads or by their walls");
    field.kinds = {Kind::Edge, Kind::Face};
    field.many = field.manyBodies = field.mixed = true;
    field.sameAs = [this](const auto& items, const auto& item) {
        std::vector<document::FastenerPick> picks;
        std::ranges::transform(items, std::back_inserter(picks), PickOf);
        return document::PickOfSameHole(workspace_.session_, picks, PickOf(item));
    };
    if (IsNew()) {
        std::ranges::copy_if(offeredItems_, std::back_inserter(field.items), [this](const auto& item) {
            return document::HoleDiameter(workspace_.session_, PickOf(item)).has_value();
        });
        offered_ = field.items.empty() ? offered_ : viewport::SelectionInfo{};
    }
    auto* holes = panel_.AddPickField(QStringLiteral("holes"), Tr("Holes:"), std::move(field));
    Fill(holes, Kind::Face, start_.targetBodyId, start_.targetFaceIds);
    AddEqualHoles(holes, inHoles);
    return holes;
}

void FeatureForm::ReadBoltHoles(const PickField* holes, const PickField* face, std::function<bool()> inHoles) {
    const auto problem = std::make_shared<QString>();
    problemOfInputs_ = [problem]() { return *problem; };
    OnRead([this, holes, face, problem, inHoles = std::move(inHoles)](FeatureNode& f) {
        alsoMake_.clear();
        problem->clear();
        panel_.SetHint({});
        f.targetFaceIds.clear();
        if (!inHoles() || holes->items.empty()) {
            return;
        }
        f.targetBodyId = face->BodyId();
        f.targetFaceId = face->FirstId();
        std::vector<document::FastenerPick> picks;
        for (const auto& item : holes->items) {
            picks.push_back(PickOf(item));
        }
        auto made = document::BoltedJointsIn(workspace_.session_, f, picks);
        if (!made) {
            *problem = QString::fromStdString(made.error);
            return;
        }
        auto& joints = made.value.joints;
        if (!IsNew() && joints.size() > 1) {
            *problem = Tr("The heads would lie on different faces. Make another bolted joint for the other holes.");
            return;
        }
        if (made.value.filled > 0) {
            panel_.SetHint(Tr("Filled already: %1").arg(made.value.filled));
        }
        f = joints.front();
        alsoMake_.assign(joints.begin() + 1, joints.end());
    });
}

void FeatureForm::FitBoltToHoles(QComboBox* size, const PickField* holes, std::function<bool()> inHoles) {
    const auto isChosen = std::make_shared<bool>(!IsNew());
    const auto known = std::make_shared<std::map<std::string, double>>(); // The holes that were measured
    const auto last = std::make_shared<double>(0.0);
    connect(size, &QComboBox::activated, this, [isChosen]() { *isChosen = true; });
    OnChange([=, this, inHoles = std::move(inHoles)]() {
        if (*isChosen || !inHoles()) {
            return;
        }
        double narrowest = 0.0;
        for (const auto& item : holes->items) {
            const auto [at, isNewHole] = known->try_emplace(item.bodyId + "/" + item.subId, 0.0);
            if (isNewHole) {
                at->second = document::HoleDiameter(workspace_.session_, PickOf(item)).value_or(0.0);
            }
            narrowest = at->second > 0.0 && (narrowest <= 0.0 || at->second < narrowest) ? at->second : narrowest;
        }
        if (std::exchange(*last, narrowest) != narrowest) {
            if (const auto* fits = document::BoltForHole(narrowest)) {
                size->setCurrentIndex(static_cast<int>(fits - generators::BoltSizes().data()));
            }
        }
    });
}

} // namespace spark3d::ui::desktop
