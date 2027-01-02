#pragma once

#include "spark3d/document/presentation_file.hpp"
#include "spark3d/document/representations.hpp"
#include "spark3d/viewport/viewport_types.hpp"

#include <optional>

namespace spark3d::ui::desktop {

[[nodiscard]] inline document::PresentationCamera ToSaved(const viewport::CameraState& c) {
    return {c.position, c.focalPoint, c.viewUp, c.parallelScale, c.viewAngle, c.parallelProjection, {}};
}

[[nodiscard]] inline viewport::CameraState FromSaved(const document::PresentationCamera& c) {
    return {c.position, c.focalPoint, c.viewUp, c.parallelScale, c.viewAngle, c.parallelProjection};
}

static_assert(static_cast<int>(document::ViewSection::Kind::ThreeQuarter) == static_cast<int>(viewport::SectionView::Kind::ThreeQuarter));

[[nodiscard]] inline std::optional<document::ViewSection> ToSaved(const std::optional<viewport::SectionView>& s) {
    return s ? std::optional(document::ViewSection{static_cast<document::ViewSection::Kind>(s->kind), s->first, s->second}) : std::nullopt;
}

[[nodiscard]] inline std::optional<viewport::SectionView> FromSaved(const std::optional<document::ViewSection>& s) {
    return s ? std::optional(viewport::SectionView{static_cast<viewport::SectionView::Kind>(s->kind), s->first, s->second}) : std::nullopt;
}

} // namespace spark3d::ui::desktop
