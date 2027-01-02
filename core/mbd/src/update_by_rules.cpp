#include "math.hpp"
#include "spark3d/drawing/drawing_file.hpp"
#include "spark3d/mbd/annotation_rules.hpp"
#include "spark3d/mbd/hole_callout.hpp"

#include <algorithm>
#include <optional>
#include <utility>
#include <variant>

// Brings the annotations that rules have written up to date with the part and the rules.
namespace spark3d::mbd {

namespace {

template <typename T>
const T* SignOf(const Annotation& item) {
    const auto* sign = std::get_if<drawing::Sign>(&item.content);
    return sign ? std::get_if<T>(sign) : nullptr;
}

/// Everything that it is about
std::vector<Reference> FacesOf(const Annotation& item) {
    auto out = item.on;
    out.insert(out.end(), item.also.begin(), item.also.end());
    return out;
}

/// Whether both say the same kind of thing, such as how flat a face is.
bool AreAlike(const Annotation& a, const Annotation& b) {
    const auto* size = std::get_if<Size>(&a.content);
    const auto* otherSize = std::get_if<Size>(&b.content);
    if (size || otherSize) {
        return size && otherSize && size->kind == otherSize->kind;
    }
    const auto* tolerance = SignOf<drawing::GeometricTolerance>(a);
    const auto* otherTolerance = SignOf<drawing::GeometricTolerance>(b);
    if (tolerance || otherTolerance) {
        return tolerance && otherTolerance && tolerance->characteristic == otherTolerance->characteristic;
    }
    return SignOf<drawing::SurfaceTexture>(a) && SignOf<drawing::SurfaceTexture>(b);
}

/// Whether both leave a size the same play. What does not count for the kind of tolerance may differ.
bool HaveSameTolerance(const Size& a, const Size& b) {
    const auto isPair = [](const Size& size) { return size.tolerance == SizeTolerance::Deviation || size.tolerance == SizeTolerance::Limits; };
    constexpr double kRounding = 1.0e-9;
    if (isPair(a) && isPair(b)) {
        return std::abs(a.upper - b.upper) < kRounding && std::abs(a.lower - b.lower) < kRounding;
    }
    if (a.tolerance != b.tolerance) {
        return false;
    }
    return a.tolerance == SizeTolerance::Symmetric ? std::abs(a.upper - b.upper) < kRounding : a.tolerance != SizeTolerance::Fit || a.fit == b.fit;
}

/// Writes into `item` what the rule says. Texts, decimals, and further rows stay. Returns whether that changed anything.
bool TakeValues(Annotation& item, const Annotation& wanted) {
    if (auto* size = std::get_if<Size>(&item.content)) {
        const auto& other = std::get<Size>(wanted.content);
        if (HaveSameTolerance(*size, other) && size->wholeHole == other.wholeHole) {
            return false;
        }
        size->tolerance = other.tolerance;
        size->upper = other.upper;
        size->lower = other.lower;
        size->fit = other.fit;
        size->wholeHole = other.wholeHole;
        return true;
    }
    auto& sign = std::get<drawing::Sign>(item.content);
    if (auto* tolerance = std::get_if<drawing::GeometricTolerance>(&sign)) {
        const auto& other = *SignOf<drawing::GeometricTolerance>(wanted);
        if (tolerance->value == other.value && tolerance->diameter == other.diameter && tolerance->datums == other.datums) {
            return false;
        }
        tolerance->value = other.value;
        tolerance->diameter = other.diameter;
        tolerance->datums = other.datums;
        return true;
    }
    auto& texture = std::get<drawing::SurfaceTexture>(sign);
    const auto& value = SignOf<drawing::SurfaceTexture>(wanted)->value;
    return std::exchange(texture.value, value) != value;
}

class RuleUpdate {
public:
    RuleUpdate(const AnnotationSet& set, const PartFeatures& part, const std::string& body, const RuleSet& rules, const Sight& sight)
        : set_(set), part_(part), body_(body), rules_(rules), sight_(sight) {}

    std::vector<Advice> Run() {
        Divide();
        auto wanted = AnnotateByRules(Without(written_), part_, body_, rules_, sight_);
        UpdateWritten(wanted);
        for (auto& each : wanted) {
            out_.push_back(std::move(each));
        }
        PlaceNew();
        ListByHand();
        return std::move(out_);
    }

private:
    using Items = std::vector<const Annotation*>;

    [[nodiscard]] bool IsLost(const Annotation& item) const {
        return std::any_of(item.on.begin(), item.on.end(), [this](const Reference& on) { return !part_.Find(on); });
    }

    /// Datums stay while their faces do, because others name them.
    void Divide() {
        for (const auto& item : set_.items) {
            const bool isHere = !item.on.empty() && std::all_of(item.on.begin(), item.on.end(), [this](const Reference& on) { return on.body == body_; });
            const bool isDatum = SignOf<drawing::Datum>(item) != nullptr;
            if (!isHere || (isDatum && !IsLost(item))) {
                continue;
            }
            if (!item.byRule.empty()) {
                written_.push_back(&item);
            } else if (AreAlike(item, item) && item.weld.empty() && !IsLost(item)) {
                byHand_.push_back(&item);
            }
        }
    }

    [[nodiscard]] AnnotationSet Without(const Items& some) const {
        auto out = set_;
        std::erase_if(out.items, [&](const Annotation& item) { return std::any_of(some.begin(), some.end(), [&](const auto* each) { return each->id == item.id; }); });
        return out;
    }

    /// Also when they are two halves of one round face
    [[nodiscard]] bool IsSameFace(const Reference& a, const Reference& b) const {
        const auto* first = part_.Find(a);
        const auto* second = part_.Find(b);
        return a == b || (first && second && first->HasAxis() && second->HasAxis() && SameRoundFeature(*first, *second));
    }
    [[nodiscard]] bool IsAmong(const Reference& face, const std::vector<Reference>& all) const {
        return std::any_of(all.begin(), all.end(), [&](const Reference& each) { return IsSameFace(face, each); });
    }
    [[nodiscard]] std::size_t Shared(const Annotation& a, const Annotation& b) const {
        const auto faces = FacesOf(a);
        const auto others = FacesOf(b);
        return static_cast<std::size_t>(std::count_if(faces.begin(), faces.end(), [&](const Reference& face) { return IsAmong(face, others); }));
    }

    /// Changes what the rules still ask for and removes the rest. Leaves in `wanted` what is new.
    void UpdateWritten(std::vector<Advice>& wanted) {
        std::vector<Advice> gone;
        for (const auto* old : written_) {
            auto best = wanted.end();
            std::size_t most = 0;
            for (auto it = wanted.begin(); it != wanted.end(); ++it) {
                const auto shared = AreAlike(*old, it->item) ? Shared(*old, it->item) : 0;
                if (shared > most) {
                    most = shared;
                    best = it;
                }
            }
            if (best == wanted.end()) {
                gone.push_back({*old, IsLost(*old) ? "Its face is no longer in the part" : "No rule asks for it now", Advice::Kind::Remove});
                continue;
            }
            auto item = *old;
            const bool isOther = TakeValues(item, best->item);
            if (TakeFaces(item, best->item) || isOther) {
                item.byRule = best->reason;
                out_.push_back({std::move(item), best->reason, Advice::Kind::Change, Describe(*old, part_, set_.standard)});
            }
            wanted.erase(best);
        }
        std::move(gone.begin(), gone.end(), std::back_inserter(out_));
    }

    /// Returns whether the faces are others now. The one with the arrow stays when it can.
    bool TakeFaces(Annotation& item, const Annotation& wanted) const {
        const auto before = FacesOf(item);
        auto now = FacesOf(wanted);
        const auto isIn = [this](const std::vector<Reference>& all) { return [this, &all](const Reference& each) { return IsAmong(each, all); }; };
        if (std::all_of(before.begin(), before.end(), isIn(now)) && std::all_of(now.begin(), now.end(), isIn(before))) {
            return false;
        }
        if (!std::all_of(item.on.begin(), item.on.end(), isIn(now))) {
            const bool hasOtherArrow = !IsSameFace(item.on.front(), wanted.on.front());
            item.on = wanted.on;
            item.also = wanted.also;
            if (hasOtherArrow) {
                item.frame = wanted.frame;
                item.tip = wanted.tip;
                item.offset = wanted.offset;
            }
            return true;
        }
        std::erase_if(now, isIn(item.on));
        item.also = std::move(now);
        return true;
    }

    /// The rules have placed the new ones without those that stay.
    void PlaceNew() {
        auto all = set_;
        for (const auto& each : out_) {
            if (each.kind != Advice::Kind::Add) {
                Apply(all, each);
            }
        }
        const bool isFirst = written_.empty();
        for (auto& each : out_) {
            if (each.kind == Advice::Kind::Add && !isFirst) {
                Place(each.item, part_, sight_, all.textHeight, Shown(all, part_));
            }
            if (each.kind == Advice::Kind::Add) {
                Apply(all, each);
            }
        }
    }

    /// Where those by hand say something else than the rules do
    void ListByHand() {
        auto others = written_;
        others.insert(others.end(), byHand_.begin(), byHand_.end());
        const auto wanted = byHand_.empty() ? std::vector<Advice>{} : AnnotateByRules(Without(others), part_, body_, rules_, sight_);
        for (const auto* own : byHand_) {
            const auto it = std::find_if(wanted.begin(), wanted.end(), [&](const Advice& each) {
                return AreAlike(*own, each.item) && Shared(*own, each.item) == FacesOf(*own).size() && own->on.size() == each.item.on.size();
            });
            const auto* size = std::get_if<Size>(&own->content);
            auto item = *own;
            if (it == wanted.end() || (size && size->tolerance == SizeTolerance::Reference) || !TakeValues(item, it->item)) {
                continue;
            }
            item.byRule = it->reason;
            out_.push_back({std::move(item), it->reason, Advice::Kind::Change, Describe(*own, part_, set_.standard), true});
        }
    }

    const AnnotationSet& set_;
    const PartFeatures& part_;
    const std::string& body_;
    const RuleSet& rules_;
    const Sight& sight_;
    Items written_; // By rules, and not changed since
    Items byHand_;  // That a rule could be about too
    std::vector<Advice> out_;
};

} // namespace

bool SayTheSame(const Annotation& a, const Annotation& b) {
    if (a.on != b.on || a.also != b.also || a.content.index() != b.content.index()) {
        return false;
    }
    if (const auto* sign = std::get_if<drawing::Sign>(&a.content)) {
        return drawing::SerializeSign(*sign) == drawing::SerializeSign(std::get<drawing::Sign>(b.content));
    }
    const auto* size = std::get_if<Size>(&a.content);
    return size ? *size == std::get<Size>(b.content) : std::get<Note>(a.content) == std::get<Note>(b.content);
}

void Apply(AnnotationSet& set, const Advice& advice) {
    auto item = advice.item;
    switch (advice.kind) {
    case Advice::Kind::Add:
        item.id = set.nextId++;
        set.items.push_back(std::move(item));
        break;
    case Advice::Kind::Change:
        if (auto* old = set.Find(item.id)) {
            *old = std::move(item);
        }
        break;
    case Advice::Kind::Remove:
        std::erase_if(set.items, [&](const Annotation& each) { return each.id == item.id; });
        break;
    }
}

std::vector<Advice> UpdateByRules(const AnnotationSet& set, const PartFeatures& part, const std::string& body, const RuleSet& rules, const Sight& sight) {
    return RuleUpdate(set, part, body, rules, sight).Run();
}

} // namespace spark3d::mbd
