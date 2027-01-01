#pragma once

#include "spark3d/document/representations.hpp"
#include "spark3d/mbd/annotations.hpp"

#include <set>

// Which annotations a design view shows. ASME Y14.41 and ISO 16792 call such a view an annotation view or a saved view.
namespace spark3d::mbd {

/// Whether `view` shows this annotation. Null is the default view, which shows all. The symbol of a solid weld is in every
/// view, because it belongs to a part and not to the annotations that were written.
[[nodiscard]] bool IsInView(const Annotation& annotation, const document::DesignView* view);
/// Hides those that the view does not show. Only for showing them, never to save the result.
[[nodiscard]] AnnotationSet InView(AnnotationSet set, const document::DesignView* view);

/// The IDs of all that `view` shows and that are not hidden.
[[nodiscard]] std::set<int> ShownIn(const AnnotationSet& set, const document::DesignView* view);
/// The IDs of those whose text can be read from there, without being seen from the side or from behind.
[[nodiscard]] std::set<int> Readable(const AnnotationSet& set, const Sight& sight);

/// Puts an annotation into the view that is shown, or takes it out. A view that shows all gets a list of its own first.
/// False when the default view or a locked one is shown, which then stays as it is.
bool SetInActiveView(document::Representations& representations, const AnnotationSet& set, int id, bool isShown);

/// Saves the annotations. Those that are new belong to the view that is shown, unless it is locked. One step for Undo.
document::CommandResult StoreInActiveView(document::ICommandSession& session, const AnnotationSet& set);

} // namespace spark3d::mbd
