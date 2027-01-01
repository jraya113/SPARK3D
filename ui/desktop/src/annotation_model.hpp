#pragma once

#include "spark3d/document/representations.hpp"
#include "spark3d/mbd/annotation_views.hpp"
#include "spark3d/mbd/annotations.hpp"
#include "spark3d/mbd/weld_symbols.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <cstdint>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

/// The annotations of the document as it is now, and what they are about.
struct AnnotationModel {
    AnnotationModel(const document::ICommandSession& session)
        : contentId(session.ContentId())
        , part(session)
        , representations(document::ReadRepresentations(session)) {
        auto parsed = mbd::AnnotationsOf(session, part);
        if (parsed) {
            set = std::move(parsed.value);
        } else {
            error = parsed.error;
        }
    }

    /// Those that the design view shows
    [[nodiscard]] mbd::AnnotationSet InView(mbd::AnnotationSet all) const { return mbd::InView(std::move(all), representations.ActiveView()); }

    std::uint64_t contentId;
    mbd::AnnotationSet set;
    std::string error; // Why the document's annotations could not be read
    mbd::PartFeatures part;
    document::Representations representations;
};

} // namespace spark3d::ui::desktop
