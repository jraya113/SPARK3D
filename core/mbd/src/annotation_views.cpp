#include "spark3d/mbd/annotation_views.hpp"

#include "math.hpp"

#include <algorithm>

namespace spark3d::mbd {

bool IsInView(const Annotation& annotation, const document::DesignView* view) {
    return !view || !view->annotations || !annotation.weld.empty() || view->annotations->contains(annotation.id);
}

AnnotationSet InView(AnnotationSet set, const document::DesignView* view) {
    for (auto& item : set.items) {
        item.hidden = item.hidden || !IsInView(item, view);
    }
    return set;
}

std::set<int> ShownIn(const AnnotationSet& set, const document::DesignView* view) {
    std::set<int> ids;
    for (const auto& item : set.items) {
        if (!item.hidden && item.weld.empty() && IsInView(item, view)) {
            ids.insert(item.id);
        }
    }
    return ids;
}

std::set<int> Readable(const AnnotationSet& set, const Sight& sight) {
    constexpr double kLeast = 0.45; // From a corner of the part, all three sides that are seen can be read.
    std::set<int> ids;
    const Vec3 toward = math::Unit(sight.toward);
    for (const auto& item : set.items) {
        if (!item.hidden && item.weld.empty() && math::Dot(math::Cross(item.frame.right, item.frame.up), toward) > kLeast) {
            ids.insert(item.id);
        }
    }
    return ids;
}

bool SetInActiveView(document::Representations& representations, const AnnotationSet& set, int id, bool isShown) {
    auto* view = representations.FindView(representations.activeView);
    if (!view || view->isLocked) {
        return false;
    }
    if (!view->annotations) {
        view->annotations = ShownIn(set, view);
    }
    if (isShown) {
        view->annotations->insert(id);
    } else {
        view->annotations->erase(id);
    }
    return true;
}

document::CommandResult StoreInActiveView(document::ICommandSession& session, const AnnotationSet& set) {
    auto text = Serialize(set);
    auto representations = document::ReadRepresentations(session);
    auto* view = representations.FindView(representations.activeView);
    const auto before = Parse(session.Record(kAnnotationsRecord));
    bool isChanged = false;
    if (view && view->annotations && !view->isLocked && before) {
        for (const auto& item : set.items) {
            isChanged = (!before.value.Find(item.id) && view->annotations->insert(item.id).second) || isChanged;
        }
    }
    if (!isChanged) {
        return session.SetRecord(kAnnotationsRecord, std::move(text));
    }
    return session.SetRecords({{kAnnotationsRecord, std::move(text)}, {std::string(document::kRepresentationsRecord), document::Serialize(representations)}});
}

} // namespace spark3d::mbd
