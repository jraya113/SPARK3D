#include "math.hpp"
#include "screw_holes.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/mbd/annotation_rules.hpp"
#include "spark3d/mbd/hole_callout.hpp"
#include "spark3d/mbd/checks.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <set>
#include <utility>
#include <variant>

namespace spark3d::mbd {

using namespace math;
using drawing::Characteristic;
using Shape = Feature::Shape;

namespace {

double Longest(const Feature& f) {
    double most = 0.0;
    for (const auto& a : f.outline) {
        for (const auto& b : f.outline) {
            most = std::max(most, Length(Sub(a, b)));
        }
    }
    return most;
}

const std::set<Characteristic>& FormKinds() {
    static const std::set<Characteristic> kinds{Characteristic::Flatness, Characteristic::Cylindricity, Characteristic::Roundness, Characteristic::Straightness};
    return kinds;
}

/// Those that say where a face is, or which way it points
const std::set<Characteristic>& PlaceKinds() {
    static const std::set<Characteristic> kinds{Characteristic::Perpendicularity, Characteristic::Parallelism, Characteristic::Angularity, Characteristic::Runout,
                                                Characteristic::TotalRunout, Characteristic::Position, Characteristic::Concentricity, Characteristic::Symmetry,
                                                Characteristic::SurfaceProfile, Characteristic::LineProfile};
    return kinds;
}

class RuleWriter {
public:
    RuleWriter(const AnnotationSet& set, const PartFeatures& part, const std::string& body, const RuleSet& rules, const Sight& sight)
        : all_(set), part_(part), body_(body), rules_(rules), sight_(sight), unit_(rules.isInch ? 25.4 : 1.0) {
        for (const auto& reference : part.Faces()) {
            const auto* feature = reference.body == body ? part.Find(reference) : nullptr;
            if (feature && feature->area > 0.0) {
                faces_.emplace_back(reference, feature);
            }
        }
        std::stable_sort(faces_.begin(), faces_.end(), [](const Face& a, const Face& b) { return a.second->area > b.second->area; });
    }

    std::vector<Advice> Run() {
        if (faces_.empty()) {
            return {};
        }
        TakeDatums();
        WriteDatumFaces();
        WriteHoles();
        WriteShafts();
        WriteOuterSizes();
        WriteTextures();
        return std::move(out_);
    }

private:
    using Face = std::pair<Reference, const Feature*>;
    struct Base {
        std::string letter;
        Reference on;
        const Feature* feature;
    };

    void Add(Annotation item, std::string reason) {
        item.id = all_.nextId++; // Place() leaves out the item that it places.
        Place(item, part_, sight_, all_.textHeight, Shown(all_, part_));
        all_.items.push_back(item);
        item.id = 0;
        out_.push_back({std::move(item), std::move(reason)});
    }

    /// The first rule for this. `fits` can ask for more than the target and the range.
    template <typename Test>
    const AnnotationRule* Find(const std::set<RuleTarget>& targets, RuleWrites writes, double size, Test fits) const {
        const auto it = std::find_if(rules_.rules.begin(), rules_.rules.end(), [&](const AnnotationRule& rule) {
            constexpr double kRounding = 1.0e-6;
            const bool isInRange = size > rule.from * unit_ + kRounding && (rule.to <= 0.0 || size <= rule.to * unit_ + kRounding);
            return rule.writes == writes && targets.contains(rule.target) && isInRange && ProblemOf(rule).empty() && fits(rule);
        });
        return it == rules_.rules.end() ? nullptr : &*it;
    }
    const AnnotationRule* Find(const std::set<RuleTarget>& targets, RuleWrites writes, double size) const {
        return Find(targets, writes, size, [](const AnnotationRule&) { return true; });
    }
    [[nodiscard]] std::string ReasonOf(const AnnotationRule& rule) const {
        return "Rule " + std::to_string(&rule - rules_.rules.data() + 1) + ", for " + Describe(rule, rules_.isInch);
    }
    /// The value of a geometric tolerance, in the unit of the part
    [[nodiscard]] std::string ValueOf(const AnnotationRule& rule) const {
        const auto sign = rule.value.find('(');
        const double value = ToleranceValue(rule.value).value_or(0.0) * unit_;
        return Text(value) + (sign == std::string::npos ? "" : rule.value.substr(sign));
    }
    [[nodiscard]] std::string Text(double mm) const { return drawing::NumberText(mm / part_.Unit(), part_.Unit() > 1.0 ? 4 : 3); }

    /// Whether something of this kind is written on the face, or on another half of a round one.
    template <typename Test>
    bool Has(const Feature& f, Test isSuch) const {
        return std::any_of(all_.items.begin(), all_.items.end(), [&](const Annotation& item) {
            const auto isAbout = [&](const Reference& on) {
                const auto* other = on.body == body_ ? part_.Find(on) : nullptr;
                return other && (other == &f || (other->HasAxis() && f.HasAxis() && SameRoundFeature(*other, f)));
            };
            return isSuch(item) && (std::any_of(item.on.begin(), item.on.end(), isAbout) || std::any_of(item.also.begin(), item.also.end(), isAbout));
        });
    }
    [[nodiscard]] bool HasTolerance(const Feature& f, const std::set<Characteristic>& kinds) const {
        return Has(f, [&](const Annotation& item) {
            const auto* sign = std::get_if<drawing::Sign>(&item.content);
            const auto* tolerance = sign ? std::get_if<drawing::GeometricTolerance>(sign) : nullptr;
            return tolerance && kinds.contains(tolerance->characteristic);
        });
    }
    [[nodiscard]] bool HasDiameter(const Feature& f) const {
        return Has(f, [](const Annotation& item) {
            const auto* size = std::get_if<Size>(&item.content);
            return size && (size->kind == SizeKind::Diameter || size->kind == SizeKind::Radius);
        });
    }

    // --- Datums ---

    [[nodiscard]] bool NeedsDatums() const {
        return std::any_of(rules_.rules.begin(), rules_.rules.end(), [](const AnnotationRule& rule) {
            return rule.writes == RuleWrites::Position || rule.writes == RuleWrites::Direction || rule.writes == RuleWrites::Runout || rule.target == RuleTarget::FirstDatum || rule.target == RuleTarget::OtherDatums;
        });
    }

    void TakeDatums() {
        const auto read = [&] {
            for (const auto& item : all_.items) {
                const auto* sign = std::get_if<drawing::Sign>(&item.content);
                const auto* datum = sign && item.on.size() == 1 && item.on[0].body == body_ ? std::get_if<drawing::Datum>(sign) : nullptr;
                const auto* feature = datum && !item.on[0].edge ? part_.Find(item.on[0]) : nullptr;
                if (feature && datums_.size() < 3) {
                    datums_.push_back({datum->letter, item.on[0], feature});
                }
            }
        };
        read();
        if (!datums_.empty() || !NeedsDatums()) {
            return;
        }
        AdviceOptions options;
        options.holes = options.faces = false;
        options.sight = sight_;
        for (auto& advice : SuggestTolerances(all_, part_, body_, options)) {
            Add(std::move(advice.item), std::move(advice.reason));
        }
        read();
    }

    void Write(const Reference& on, Characteristic what, const AnnotationRule& rule, std::vector<std::string> letters) {
        Annotation item;
        item.on = {on};
        item.content = drawing::Sign{drawing::GeometricTolerance{what, false, ValueOf(rule), std::move(letters)}};
        Add(std::move(item), ReasonOf(rule));
    }

    void WriteDatumFaces() {
        if (datums_.empty()) {
            return;
        }
        const auto& base = datums_.front();
        const bool isFlat = base.feature->shape == Shape::Plane;
        const auto* form = Find({RuleTarget::FirstDatum}, RuleWrites::Form, SizeOf(*base.feature));
        if (form && (isFlat || base.feature->shape == Shape::Cylinder) && !HasTolerance(*base.feature, FormKinds())) {
            Write(base.on, isFlat ? Characteristic::Flatness : Characteristic::Cylindricity, *form, {});
        }
        for (std::size_t i = 1; i < datums_.size(); ++i) {
            const auto& other = *datums_[i].feature;
            const auto* rule = Find({RuleTarget::OtherDatums}, RuleWrites::Direction, SizeOf(other));
            const bool isSquare = (isFlat == (other.shape == Shape::Plane)) ? Square(other.direction, base.feature->direction) : Parallel(other.direction, base.feature->direction);
            if (rule && isSquare && !HasTolerance(other, PlaceKinds())) {
                Write(datums_[i].on, Characteristic::Perpendicularity, *rule, {base.letter});
            }
        }
        if (const auto* across = isFlat ? Opposite() : nullptr) {
            const auto* rule = Find({RuleTarget::OppositeFace}, RuleWrites::Direction, SizeOf(*across->second));
            if (rule && !HasTolerance(*across->second, PlaceKinds())) {
                Write(across->first, Characteristic::Parallelism, *rule, {base.letter});
            }
        }
    }
    /// The largest face across from the first datum, when it is large enough to matter
    [[nodiscard]] const Face* Opposite() const {
        const auto& base = *datums_.front().feature;
        const auto it = std::find_if(faces_.begin(), faces_.end(), [&](const Face& face) {
            return face.second->shape == Shape::Plane && Dot(face.second->direction, base.direction) < -1.0 + kSameWay && face.second->area > 0.3 * base.area;
        });
        return it == faces_.end() ? nullptr : &*it;
    }
    static double SizeOf(const Feature& f) { return f.shape == Shape::Plane ? Longest(f) : 2.0 * f.radius; }

    // --- Round faces ---

    void WriteHoles() {
        std::vector<const Feature*> seen;
        const auto isKnown = [&](const Feature& f) { return std::any_of(seen.begin(), seen.end(), [&](const Feature* other) { return SameRoundFeature(*other, f); }); };
        for (const auto& [on, feature] : faces_) {
            const auto* hole = part_.HoleAt(on);
            if (!hole || isKnown(*feature)) {
                continue;
            }
            auto equal = EqualHoles(on, part_);
            seen.push_back(feature);
            for (const auto& each : equal) {
                if (const auto* other = part_.Find(each)) {
                    seen.push_back(other);
                }
            }
            std::set<RuleTarget> targets{RuleTarget::Holes};
            const auto screw = hole->thread.empty() ? ScrewFor(hole->diameter) : std::nullopt;
            if (!hole->thread.empty()) {
                targets.insert(RuleTarget::ThreadedHoles);
            }
            if (hole->boreDiameter > 0.0 || hole->sinkDiameter > 0.0) {
                targets.insert(RuleTarget::SteppedHoles);
            }
            if (screw) {
                targets.insert(RuleTarget::ScrewHoles);
            }
            equal.insert(equal.begin(), on);
            WriteHoleSize(equal, targets, hole->diameter);
            WritePosition(equal, targets, hole->diameter, screw);
            WriteTexture(equal, targets, hole->diameter);
        }
    }

    /// Those of the equal holes that do not have it yet
    template <typename Test>
    std::vector<Reference> Left(std::vector<Reference> holes, Test has) const {
        std::erase_if(holes, [&](const Reference& on) {
            const auto* feature = part_.Find(on);
            return !feature || has(*feature);
        });
        return holes;
    }
    /// On the first one, and about the others too
    static Annotation OnAll(const std::vector<Reference>& holes) {
        Annotation item;
        item.on = {holes.front()};
        item.also.assign(holes.begin() + 1, holes.end());
        return item;
    }

    void WriteHoleSize(const std::vector<Reference>& equal, const std::set<RuleTarget>& targets, double wide) {
        const auto* rule = Find(targets, RuleWrites::HoleCallout, wide);
        const auto* plain = Find(targets, RuleWrites::Size, wide);
        const bool isWhole = rule && (!plain || rule < plain);
        rule = isWhole ? rule : plain;
        const auto holes = Left(equal, [&](const Feature& f) { return HasDiameter(f); });
        auto size = rule ? SizeFromRule(rule->value, unit_) : std::nullopt;
        if (!size || holes.empty()) {
            return;
        }
        size->kind = SizeKind::Diameter;
        size->wholeHole = isWhole;
        auto item = OnAll(holes);
        item.content = *size;
        Add(std::move(item), ReasonOf(*rule));
    }

    void WritePosition(const std::vector<Reference>& equal, const std::set<RuleTarget>& targets, double wide, std::optional<double> screw) {
        const auto* rule = Find(targets, RuleWrites::Position, wide, [&](const AnnotationRule& each) { return each.value != kByScrew || (screw && wide > *screw); });
        std::vector<std::string> letters;
        for (const auto& datum : datums_) {
            letters.push_back(datum.letter);
        }
        const auto holes = Left(equal, [&](const Feature& f) {
            const bool isDatum = std::any_of(datums_.begin(), datums_.end(), [&](const Base& base) { return base.feature == &f || (base.feature->HasAxis() && SameRoundFeature(*base.feature, f)); });
            return isDatum || HasTolerance(f, PlaceKinds());
        });
        if (!rule || letters.empty() || holes.empty()) {
            return;
        }
        auto item = OnAll(holes);
        const double inside = rule->value == kByScrew ? screw.value_or(0.0) : 0.0;
        const std::string value = inside > 0.0 ? Text(wide - inside) + "(M)" : ValueOf(*rule);
        item.content = drawing::Sign{drawing::GeometricTolerance{Characteristic::Position, true, value, letters}};
        Add(std::move(item), ReasonOf(*rule) + (inside > 0.0 ? ": it leaves that much around an M" + drawing::NumberText(inside, 1) + " screw" : ""));
    }

    void WriteTexture(const std::vector<Reference>& equal, const std::set<RuleTarget>& targets, double size) {
        const auto* rule = Find(targets, RuleWrites::Texture, size);
        const auto faces = Left(equal, [&](const Feature& f) {
            return Has(f, [](const Annotation& item) {
                const auto* sign = std::get_if<drawing::Sign>(&item.content);
                return sign && std::holds_alternative<drawing::SurfaceTexture>(*sign);
            });
        });
        if (rule && !faces.empty()) {
            auto item = OnAll(faces);
            drawing::SurfaceTexture texture;
            texture.value = rule->value;
            item.content = drawing::Sign{texture};
            Add(std::move(item), ReasonOf(*rule));
        }
    }

    void WriteShafts() {
        std::vector<const Feature*> seen;
        for (const auto& [on, feature] : faces_) {
            const Feature& f = *feature;
            const bool isShaft = f.shape == Shape::Cylinder && !f.inside && f.sweep > 0.95 * kPi;
            if (!isShaft || std::any_of(seen.begin(), seen.end(), [&f](const Feature* other) { return SameRoundFeature(*other, f); })) {
                continue;
            }
            seen.push_back(feature);
            const double wide = 2.0 * f.radius;
            const std::set<RuleTarget> targets{RuleTarget::Shafts};
            const auto* sized = Find(targets, RuleWrites::Size, wide);
            if (auto size = sized && !HasDiameter(f) ? SizeFromRule(sized->value, unit_) : std::nullopt) {
                size->kind = SizeKind::Diameter;
                Annotation item;
                item.on = {on};
                item.content = *size;
                Add(std::move(item), ReasonOf(*sized));
            }
            if (const auto* form = Find(targets, RuleWrites::Form, wide); form && !HasTolerance(f, FormKinds())) {
                Write(on, Characteristic::Cylindricity, *form, {});
            }
            const bool isAround = !datums_.empty() && datums_.front().feature->shape == Shape::Cylinder && Parallel(datums_.front().feature->direction, f.direction) &&
                                  FromAxis(f.point, datums_.front().feature->point, f.direction) < 1.0e-3 && !SameRoundFeature(*datums_.front().feature, f);
            if (const auto* turned = Find(targets, RuleWrites::Runout, wide); turned && isAround && !HasTolerance(f, PlaceKinds())) {
                Write(on, Characteristic::Runout, *turned, {datums_.front().letter});
            }
            WriteTexture({on}, targets, wide);
        }
    }

    // --- Flat faces ---

    /// Length, width and height: between the outermost faces along the directions of the datums, or of the largest faces
    void WriteOuterSizes() {
        std::vector<Vec3> ways;
        const auto take = [&](const Vec3& way) {
            if (ways.size() < 3 && std::all_of(ways.begin(), ways.end(), [&](const Vec3& other) { return Square(other, way); })) {
                ways.push_back(way);
            }
        };
        for (const auto& datum : datums_) {
            take(datum.feature->direction);
        }
        for (const auto& [on, feature] : faces_) {
            if (feature->shape == Shape::Plane) {
                take(feature->direction);
            }
        }
        for (const auto& way : ways) {
            const Face* low = nullptr;
            const Face* high = nullptr;
            double least = 0.0;
            double most = 0.0;
            for (std::size_t i = 0; i < faces_.size(); ++i) {
                const Feature& f = *faces_[i].second;
                for (std::size_t p = 0; p < f.outline.size(); ++p) {
                    const double at = Dot(f.outline[p], way);
                    least = i + p == 0 ? at : std::min(least, at);
                    most = i + p == 0 ? at : std::max(most, at);
                }
            }
            for (const auto& face : faces_) {
                const Feature& f = *face.second;
                if (f.shape != Shape::Plane || !Parallel(f.direction, way)) {
                    continue;
                }
                const double at = Dot(f.point, way);
                low = !low && std::abs(at - least) < 1.0e-4 ? &face : low;
                high = !high && std::abs(at - most) < 1.0e-4 ? &face : high;
            }
            const auto* rule = low && high ? Find({RuleTarget::OuterSizes}, RuleWrites::Size, most - least) : nullptr;
            const auto size = rule ? SizeFromRule(rule->value, unit_) : std::nullopt;
            if (size && !IsSized(way, least, most)) {
                Annotation item;
                item.on = {low->first, high->first};
                item.content = *size;
                Add(std::move(item), ReasonOf(*rule));
            }
        }
    }
    [[nodiscard]] bool IsSized(const Vec3& way, double least, double most) const {
        return std::any_of(all_.items.begin(), all_.items.end(), [&](const Annotation& item) {
            const auto* size = std::get_if<Size>(&item.content);
            if (!size || size->kind != SizeKind::Distance || item.on.size() != 2 || item.on[0].body != body_ || item.on[1].body != body_) {
                return false;
            }
            const auto* a = part_.Find(item.on[0]);
            const auto* b = part_.Find(item.on[1]);
            if (!a || !b || a->shape != Shape::Plane || b->shape != Shape::Plane || !Parallel(a->direction, way) || !Parallel(b->direction, way)) {
                return false;
            }
            const auto [low, high] = std::minmax({Dot(a->point, way), Dot(b->point, way)});
            return std::abs(low - least) < 1.0e-4 && std::abs(high - most) < 1.0e-4;
        });
    }

    void WriteTextures() {
        const Face* across = !datums_.empty() && datums_.front().feature->shape == Shape::Plane ? Opposite() : nullptr;
        for (const auto& face : faces_) {
            if (face.second->shape != Shape::Plane) {
                continue;
            }
            std::set<RuleTarget> targets{RuleTarget::FlatFaces};
            for (std::size_t i = 0; i < datums_.size(); ++i) {
                if (datums_[i].on == face.first) {
                    targets.insert(i == 0 ? RuleTarget::FirstDatum : RuleTarget::OtherDatums);
                }
            }
            if (&face == across) {
                targets.insert(RuleTarget::OppositeFace);
            }
            const double size = SizeOf(*face.second);
            if (const auto* form = Find({RuleTarget::FlatFaces}, RuleWrites::Form, size); form && !HasTolerance(*face.second, FormKinds())) {
                Write(face.first, Characteristic::Flatness, *form, {});
            }
            WriteTexture({face.first}, targets, size);
        }
    }

    AnnotationSet all_; // With what the rules have added so far
    const PartFeatures& part_;
    const std::string& body_;
    const RuleSet& rules_;
    const Sight& sight_;
    double unit_; // Of the rules, in millimeters
    std::vector<Face> faces_; // The largest first
    std::vector<Base> datums_;
    std::vector<Advice> out_;
};

} // namespace

std::vector<Advice> AnnotateByRules(const AnnotationSet& set, const PartFeatures& part, const std::string& body, const RuleSet& rules, const Sight& sight) {
    return RuleWriter(set, part, body, rules, sight).Run();
}

} // namespace spark3d::mbd
