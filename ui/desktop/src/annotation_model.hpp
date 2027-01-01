#pragma once

#include "spark3d/mbd/annotations.hpp"
#include "spark3d/mbd/weld_symbols.hpp"
#include "spark3d/ui/desktop/desktop_workspace.hpp"

#include <cstdint>
#include <string>
#include <utility>

namespace spark3d::ui::desktop {

/// The annotations of the document as it is now, and what they are about.
struct DesktopWorkspace::AnnotationModel {
    AnnotationModel(const document::ICommandSession& session)
        : contentId(session.ContentId())
        , part(session) {
        auto parsed = mbd::AnnotationsOf(session, part);
        if (parsed) {
            set = std::move(parsed.value);
        } else {
            error = parsed.error;
        }
    }

    std::uint64_t contentId;
    mbd::AnnotationSet set;
    std::string error; // Why the document's annotations could not be read
    mbd::PartFeatures part;
};

} // namespace spark3d::ui::desktop
