// Measuring and the section.
#include "spark3d/ui/tablet/tablet_bridge.hpp"

#include "tablet_bridge_parts.hpp"

#include <optional>
#include <utility>

namespace spark3d::ui::tablet {

using namespace detail;

namespace {

struct CutName {
    const char* name;
    viewport::SectionCut::Base base;
};

constexpr CutName kCuts[] = {
    {"side", viewport::SectionCut::Base::Side},
    {"front", viewport::SectionCut::Base::Front},
    {"top", viewport::SectionCut::Base::Top},
    {"face", viewport::SectionCut::Base::Face},
};

} // namespace

// --- Looking into the model ---

void TabletBridge::toggleMeasure() {
    CommitEdit();
    measuring_ = !measuring_;
    if (measuring_) {
        auto items = items_;
        if (items.size() > 2) {
            items.erase(items.begin(), items.end() - 2);
        }
        Select(std::move(items));
    } else {
        ClearSelection();
    }
}

void TabletBridge::UpdateMeasurement() {
    measurement_ = measuring_ ? viewport::Measure(session_, items_) : viewport::Measurement{};
}

QVariantMap TabletBridge::MeasureState() const {
    QVariantList rows;
    for (const auto& row : measurement_.rows) {
        rows << QVariantMap{{QStringLiteral("label"), row.label}, {QStringLiteral("value"), row.value}};
    }
    return {{QStringLiteral("on"), measuring_},
            {QStringLiteral("hint"), items_.empty()       ? tr("Tap a face or an edge. Tap twice for a body.")
                                     : items_.size() == 1 ? tr("Tap a second item for the distance.")
                                                          : QString()},
            {QStringLiteral("error"), measurement_.error},
            {QStringLiteral("rows"), rows}};
}

QVariantMap TabletBridge::MeasureLine() const {
    const auto& between = measurement_.separation;
    // An exploded view draws the parts away from the places that were measured.
    const auto from = between && spread_ <= 0.0 && !viewSize_.isEmpty() ? OnScreen(between->from) : std::nullopt;
    const auto to = from ? OnScreen(between->to) : std::nullopt;
    if (!to || between->distance <= 1.0e-6) {
        return {{QStringLiteral("visible"), false}, {QStringLiteral("x1"), 0.0}, {QStringLiteral("y1"), 0.0}, {QStringLiteral("x2"), 0.0}, {QStringLiteral("y2"), 0.0}, {QStringLiteral("text"), QString()}};
    }
    return {{QStringLiteral("visible"), true},
            {QStringLiteral("x1"), from->x},
            {QStringLiteral("y1"), from->y},
            {QStringLiteral("x2"), to->x},
            {QStringLiteral("y2"), to->y},
            {QStringLiteral("text"), viewport::LengthText(between->distance, document::UnitOf(session_))}};
}

std::optional<viewport::SectionCut> TabletBridge::CutAtSelection() const {
    return items_.size() == 1 ? viewport::CutBelow(session_, items_.front()) : std::nullopt;
}

QVariantMap TabletBridge::SectionState() const {
    QString base;
    for (const auto& [name, known] : kCuts) {
        if (section_ && section_->base == known) {
            base = QLatin1String(name);
        }
    }
    const auto reach = section_ ? viewport::ReachOf(session_, *section_, BuildingBox(viewport_)) : std::pair{0.0, 0.0};
    return {{QStringLiteral("low"), reach.first},
            {QStringLiteral("high"), reach.second},
            {QStringLiteral("on"), section_.has_value()},
            {QStringLiteral("base"), base},
            {QStringLiteral("offset"), section_ ? section_->offset : 0.0},
            {QStringLiteral("text"), section_ ? viewport::LengthText(section_->offset, document::UnitOf(session_)) : QString()},
            {QStringLiteral("flipped"), section_ && section_->flipped}};
}

void TabletBridge::toggleSection() {
    if (section_) {
        section_.reset();
    } else if (session_.ListBodies().empty() && !BuildingBox(viewport_)) {
        ShowToast(tr("Add a body first."));
        return;
    } else {
        setSpread(0.0);
        section_ = viewport::MiddleCut(session_, viewport::SectionCut::Base::Front, BuildingBox(viewport_));
        if (const auto cut = CutAtSelection()) {
            section_ = cut;
        }
    }
    ApplySection();
}

void TabletBridge::setSectionBase(const QString& base) {
    for (const auto& [name, known] : kCuts) {
        if (base != QLatin1String(name)) {
            continue;
        }
        if (known != viewport::SectionCut::Base::Face) {
            section_ = viewport::MiddleCut(session_, known, BuildingBox(viewport_));
        } else if (const auto cut = CutAtSelection()) {
            section_ = cut;
        } else {
            ShowToast(tr("Select a flat face first."));
        }
        ApplySection();
    }
}

void TabletBridge::flipSection() {
    if (section_) {
        section_->flipped = !section_->flipped;
        ApplySection();
    }
}

void TabletBridge::ApplySection() {
    const std::optional<kernel::Plane3> plane = section_ ? std::optional(section_->Plane()) : std::nullopt;
    OnEveryView([&plane](auto& view) { view.SetSection(plane); }); // The shared one finds the part of a building under a finger.
    emit SectionUpdated();
    emit HandleUpdated();
}

} // namespace spark3d::ui::tablet
