#include "spark3d/mbd/comparison.hpp"

#include "spark3d/mbd/characteristics.hpp"
#include "spark3d/mbd/product_data.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace spark3d::mbd {

namespace {

/// What is compared: the kind, and everything that it says
std::string TextOf(const Annotation& item, const PartFeatures& part, drawing::DimensionStandard standard) {
    if (const auto* note = std::get_if<Note>(&item.content)) {
        return "Note: " + note->text;
    }
    const auto text = Describe(item, part, standard);
    if (const auto* size = std::get_if<Size>(&item.content)) {
        return size->tolerance == SizeTolerance::Reference ? "Reference size " + text : "Size " + text;
    }
    const auto& sign = std::get<drawing::Sign>(item.content);
    if (const auto* tolerance = std::get_if<drawing::GeometricTolerance>(&sign)) {
        const char* reach = tolerance->reach == drawing::ToleranceReach::AllAround ? ", all around" : tolerance->reach == drawing::ToleranceReach::AllOver ? ", all over"
                                                                                                                                                           : "";
        return std::string(ToleranceName(tolerance->characteristic)) + " " + text + reach;
    }
    return (std::holds_alternative<drawing::Datum>(sign) ? "Datum " : std::holds_alternative<drawing::SurfaceTexture>(sign) ? "Surface texture "
                                                                                                                            : "Weld ") +
           text;
}

/// Whether both are on faces or edges of one place. Their names can differ after an import.
bool IsSamePlace(const Annotation& a, const PartFeatures& partA, const Annotation& b, const PartFeatures& partB) {
    if (a.on.size() != b.on.size() || a.also.size() != b.also.size()) {
        return false;
    }
    for (std::size_t i = 0; i < a.on.size(); ++i) {
        if (a.on[i] == b.on[i]) {
            continue;
        }
        const auto* one = partA.Find(a.on[i]);
        const auto* other = partB.Find(b.on[i]);
        constexpr double kSame = 1.0e-3;
        if (!one || !other || one->shape != other->shape ||
            std::hypot(one->middle.x - other->middle.x, one->middle.y - other->middle.y, one->middle.z - other->middle.z) > kSame) {
            return false;
        }
    }
    return true;
}

} // namespace

std::vector<AnnotationChange> CompareAnnotations(const AnnotationSet& before, const PartFeatures& partBefore, const AnnotationSet& after, const PartFeatures& partAfter) {
    using Kind = AnnotationChange::Kind;
    std::vector<AnnotationChange> out;
    const auto whole = [&](const std::string& name, const std::string& was, const std::string& is) {
        if (was != is) {
            out.push_back({was.empty() ? Kind::Added : is.empty() ? Kind::Removed
                                                                  : Kind::Changed,
                           0, 0, was.empty() ? was : name + ": " + was, is.empty() ? is : name + ": " + is});
        }
    };
    const auto standard = [](const AnnotationSet& set) { return set.items.empty() ? std::string() : std::string(StandardText(set.standard)); };
    whole(std::string(kStandardName), standard(before), standard(after));
    whole(std::string(kGeneralToleranceName), GeneralNote(before, partBefore.Unit()), GeneralNote(after, partAfter.Unit()));
    whole(std::string(kNotesName), before.notes, after.notes);

    std::set<int> found; // Of the earlier revision
    std::vector<const Annotation*> others;
    const auto pair = [&](const Annotation& was, const Annotation& is) {
        found.insert(was.id);
        const auto old = TextOf(was, partBefore, before.standard);
        const auto now = TextOf(is, partAfter, after.standard);
        if (old != now) {
            out.push_back({Kind::Changed, was.id, is.id, old, now});
        } else if (!IsSamePlace(was, partBefore, is, partAfter)) {
            out.push_back({Kind::Elsewhere, was.id, is.id, old, now});
        }
    };
    for (const auto& is : after.items) {
        const auto* was = before.Find(is.id);
        const auto kindOf = [](const Annotation& item) {
            const auto* sign = std::get_if<drawing::Sign>(&item.content);
            return std::pair(item.content.index(), sign ? sign->index() : std::size_t{0});
        };
        if (was && kindOf(*was) == kindOf(is)) {
            pair(*was, is);
        } else {
            others.push_back(&is);
        }
    }
    for (const auto* is : others) { // Such as after a part came from a STEP file, where nothing keeps its ID
        const auto text = TextOf(*is, partAfter, after.standard);
        const auto was = std::find_if(before.items.begin(), before.items.end(), [&](const auto& old) {
            return !found.contains(old.id) && TextOf(old, partBefore, before.standard) == text && IsSamePlace(old, partBefore, *is, partAfter);
        });
        if (was != before.items.end()) {
            found.insert(was->id);
        } else {
            out.push_back({Kind::Added, 0, is->id, {}, text});
        }
    }
    for (const auto& was : before.items) {
        if (!found.contains(was.id)) {
            out.push_back({Kind::Removed, was.id, 0, TextOf(was, partBefore, before.standard), {}});
        }
    }
    return out;
}

} // namespace spark3d::mbd
