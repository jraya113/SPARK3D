#include "spark3d/mbd/checks.hpp"

#include "math.hpp"
#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/mbd/hole_callout.hpp"
#include "spark3d/mbd/welds.hpp"

#include <algorithm>
#include <locale>
#include <map>
#include <set>
#include <sstream>
#include <string_view>

namespace spark3d::mbd {

using namespace math;
using drawing::Characteristic;
using drawing::GeometricTolerance;
using Level = Finding::Level;
using Shape = Feature::Shape;

namespace {

bool IsOrientation(Characteristic what) {
    return what == Characteristic::Angularity || what == Characteristic::Perpendicularity || what == Characteristic::Parallelism;
}
bool IsRunout(Characteristic what) {
    return what == Characteristic::Runout || what == Characteristic::TotalRunout;
}
bool IsProfile(Characteristic what) {
    return what == Characteristic::LineProfile || what == Characteristic::SurfaceProfile;
}
bool HasModifier(const std::string& text) {
    return text.find("(M)") != std::string::npos || text.find("(L)") != std::string::npos;
}
bool Has(const std::string& text, const char* sign) {
    return text.find(sign) != std::string::npos;
}
/// A length in the unit of the part, or an angle for a unit of 1
std::string Number(double value, double unit = 1.0) {
    if (unit > 1.0) {
        return drawing::NumberText(value / unit, 5);
    }
    return drawing::NumberText(value, 4);
}

class Checker {
public:
    Checker(const AnnotationSet& set, const PartFeatures& part)
        : set_(set),
          part_(part) {
        for (const auto& item : set.items) {
            const auto* sign = std::get_if<drawing::Sign>(&item.content);
            if (const auto* datum = sign ? std::get_if<drawing::Datum>(sign) : nullptr) {
                datums_[datum->letter].push_back(&item);
            }
            // Written by the import of a STEP file, such as "DATUM TARGET A1".
            constexpr std::string_view kTarget = "DATUM TARGET ";
            if (const auto* note = std::get_if<Note>(&item.content); note && note->text.starts_with(kTarget)) {
                const auto end = note->text.find_first_of("0123456789", kTarget.size());
                targets_.insert(note->text.substr(kTarget.size(), end == std::string::npos ? end : end - kTarget.size()));
            }
        }
    }

    std::vector<Finding> Run() {
        for (const auto& item : set_.items) {
            item_ = &item;
            if (IsLost(item)) {
                Add(Level::Error, "The face or edge that this belongs to is no longer in the model.");
                continue;
            }
            CheckOthers();
            if (const auto* size = std::get_if<Size>(&item.content)) {
                CheckSize(*size);
            } else if (const auto* sign = std::get_if<drawing::Sign>(&item.content)) {
                if (const auto* tolerance = std::get_if<GeometricTolerance>(sign)) {
                    CheckTolerance(*tolerance);
                } else if (const auto* datum = std::get_if<drawing::Datum>(sign)) {
                    CheckDatum(*datum);
                } else if (const auto* weld = std::get_if<drawing::Weld>(sign)) {
                    CheckWeld(*weld, item.on);
                } else if (const auto* texture = std::get_if<drawing::SurfaceTexture>(sign); texture && item.on.size() == 1 && item.on[0].edge) {
                    Add(Level::Warning, "A surface texture belongs to a face, not to an edge.");
                }
            }
        }
        item_ = nullptr;
        CheckTogether();
        CheckFaces();
        std::stable_sort(found_.begin(), found_.end(), [](const auto& a, const auto& b) { return a.level < b.level; });
        return std::move(found_);
    }

private:
    void Add(Level level, std::string text) {
        found_.push_back({level, item_ ? item_->id : 0, std::move(text), item_ ? item_->on : std::vector<Reference>{}});
    }

    [[nodiscard]] std::string GeneralName() const {
        const std::string name = GeneralToleranceText(set_.general);
        return "The general tolerance" + (name.empty() ? std::string() : " " + name);
    }

    [[nodiscard]] bool IsLost(const Annotation& item) const {
        return std::any_of(item.on.begin(), item.on.end(), [&](const auto& on) { return !part_.Find(on); });
    }

    /// The face that a tolerance or datum is about, or null.
    [[nodiscard]] const Feature* FeatureOf(const Annotation& item) const {
        return item.on.empty() ? nullptr : part_.Find(item.on[0]);
    }

    [[nodiscard]] const Feature* FeatureOfDatum(const std::string& name) const {
        const auto it = datums_.find(DatumLetter(name));
        return it == datums_.end() ? nullptr : FeatureOf(*it->second.front());
    }

    /// The other equal ones, such as those of 4X
    void CheckOthers() {
        const auto lost = std::count_if(item_->also.begin(), item_->also.end(), [&](const auto& other) { return !part_.Find(other); });
        if (lost > 0) {
            Add(Level::Error, std::to_string(lost) + " of the " + std::to_string(item_->also.size() + 1) + " places that this is about are no longer in the model.");
        }
        const auto* size = std::get_if<Size>(&item_->content);
        const Feature* first = FeatureOf(*item_);
        if (!size || !first || !first->IsRound()) {
            return;
        }
        const auto other = std::count_if(item_->also.begin(), item_->also.end(), [&](const auto& each) {
            const Feature* feature = part_.Find(each);
            return feature && std::abs(feature->radius - first->radius) > 1.0e-4;
        });
        if (other > 0) {
            Add(Level::Error, std::to_string(other) + " of the other places have another diameter than this size says.");
        } else if (const auto equal = OnEqualHoles(*item_, part_).also.size(); equal < item_->also.size()) {
            Add(Level::Error, std::to_string(item_->also.size() - equal) + " of the other holes are no longer like this one, so the callout leaves them out.");
        }
    }

    void CheckSize(const Size& size) {
        const auto nominal = Nominal(*item_, part_);
        if (!nominal) {
            Add(Level::Error, "These faces no longer have this size. They may have turned or changed their shape.");
            return;
        }
        const Feature* feature = FeatureOf(*item_);
        switch (size.tolerance) {
        case SizeTolerance::Fit: {
            const auto limits = FitLimits(size.fit, *nominal);
            if (!limits) {
                Add(Level::Error, "The fit " + size.fit + " cannot be used here: " + limits.error);
                return;
            }
            const bool isHole = !size.fit.empty() && size.fit[0] >= 'A' && size.fit[0] <= 'Z';
            if (size.kind == SizeKind::Angle || size.kind == SizeKind::Radius) {
                Add(Level::Error, "A fit belongs to a diameter or a width.");
            } else if (size.kind == SizeKind::Diameter && feature && feature->shape != Shape::RoundEdge && feature->inside != isHole) {
                Add(Level::Error, feature->inside ? "This is a hole, but " + size.fit + " is a fit for shafts. Holes have a capital letter."
                                                  : "This is a shaft, but " + size.fit + " is a fit for holes. Shafts have a small letter.");
            }
            break;
        }
        case SizeTolerance::Symmetric:
            if (!(size.upper > 0.0)) {
                Add(Level::Error, "The tolerance must be larger than zero.");
            }
            break;
        case SizeTolerance::Deviation:
        case SizeTolerance::Limits:
            if (!(size.upper > size.lower)) {
                Add(Level::Error, "The upper limit must be above the lower one.");
            } else if (*nominal + size.lower <= 0.0) {
                Add(Level::Error, "The smallest allowed size is not larger than zero.");
            }
            break;
        case SizeTolerance::General:
            if (set_.general == GeneralTolerance::None) {
                Add(Level::Warning, "This size has no tolerance, and the part has no general tolerance.");
            } else if (!LimitsOf(size, *nominal, set_, part_.Unit())) {
                Add(Level::Warning, GeneralName() + " does not cover a size of " + drawing::LengthNumber(*nominal, part_.Unit(), size.decimals, set_.standard) + ".");
            }
            break;
        case SizeTolerance::Exact: {
            const bool isUsed = std::any_of(set_.items.begin(), set_.items.end(), [&](const Annotation& other) {
                const auto* sign = std::get_if<drawing::Sign>(&other.content);
                const auto* tolerance = sign ? std::get_if<GeometricTolerance>(sign) : nullptr;
                return tolerance && !IsFormTolerance(tolerance->characteristic) && std::any_of(item_->on.begin(), item_->on.end(), [&](const auto& on) { return IsOn(other, on); });
            });
            if (!isUsed) {
                Add(Level::Warning, "An exact size needs a geometric tolerance on one of its faces, such as position or profile. Otherwise nothing says how far it may be off.");
            }
            break;
        }
        case SizeTolerance::Reference:
            break;
        }
    }

    /// Also when the annotation is on another part of the same hole.
    [[nodiscard]] bool IsOn(const Annotation& item, const Reference& reference) const {
        const Feature* wanted = part_.Find(reference);
        const auto isIt = [&](const Reference& on) {
            const Feature* feature = part_.Find(on);
            return on == reference || (feature && wanted && on.body == reference.body && SameRoundFeature(*feature, *wanted));
        };
        return std::any_of(item.on.begin(), item.on.end(), isIt) || std::any_of(item.also.begin(), item.also.end(), isIt);
    }

    void CheckDatum(const drawing::Datum& datum) {
        if (datum.letter.find_first_of("IOQ") != std::string::npos) {
            Add(Level::Warning, "The letters I, O and Q look like digits, so datums do not use them.");
        } else if (IsAsme() && datum.letter.find_first_not_of("ABCDEFGHJKLMNPRSTUVWXYZ") != std::string::npos) {
            Add(Level::Warning, "ASME Y14.5 names datums with capital letters only. A letter with a number, such as A1, is a datum target.");
        }
        if (datums_[datum.letter].size() > 1 && datums_[datum.letter].front() != item_) {
            Add(Level::Error, "Datum " + datum.letter + " already names another face.");
        }
        const Feature* feature = FeatureOf(*item_);
        if (feature && (feature->shape == Shape::Other || feature->shape == Shape::Torus)) {
            Add(Level::Warning, "A datum on a free-form face is hard to hold in a fixture. Use a flat or a round face.");
        }
        const bool isUsed = std::any_of(set_.items.begin(), set_.items.end(), [&](const Annotation& other) {
            const auto* sign = std::get_if<drawing::Sign>(&other.content);
            const auto* tolerance = sign ? std::get_if<GeometricTolerance>(sign) : nullptr;
            return tolerance && std::any_of(tolerance->datums.begin(), tolerance->datums.end(), [&](const auto& name) { return DatumLetter(name) == datum.letter; });
        });
        if (!isUsed) {
            Add(Level::Hint, "No geometric tolerance uses datum " + datum.letter + ".");
        }
    }

    void CheckWeld(const drawing::Weld& weld, const std::vector<Reference>& on) {
        if (item_->solid) {
            if (!item_->solid->problem.empty()) {
                Add(Level::Warning, "This weld cannot be made: " + item_->solid->problem + ".");
            }
            return;
        }
        if (on.size() == 2) {
            if (const auto made = WeldOf(weld, on, part_); made.length <= 0.0) {
                Add(Level::Warning, "This weld cannot be shown on the model: " + made.problem + ".");
            }
        }
        for (const auto* side : {&weld.arrow, &weld.other}) {
            if (*side && (*side)->size.empty() && ((*side)->kind == drawing::WeldKind::Fillet || (*side)->kind == drawing::WeldKind::Plug || (*side)->kind == drawing::WeldKind::Spot || (*side)->kind == drawing::WeldKind::Seam)) {
                Add(Level::Error, "This weld has no size.");
                return;
            }
        }
        if (weld.staggered && !(weld.arrow && weld.other)) {
            Add(Level::Warning, "Only a weld on both sides can be staggered.");
        }
        if (weld.allAround && ((weld.arrow && weld.arrow->length.size()) || (weld.other && weld.other->length.size())) && !weld.staggered) {
            const auto isPitch = [](const auto& side) { return !side || side->length.empty() || side->length.find('-') != std::string::npos; };
            if (!isPitch(weld.arrow) || !isPitch(weld.other)) {
                Add(Level::Warning, "A weld all around has no length of its own.");
            }
        }
    }

    [[nodiscard]] bool IsAsme() const { return set_.standard == drawing::DimensionStandard::Asme; }

    /// Each row is a tolerance of its own. The rows of a composite frame also have to go together.
    void CheckTolerance(const GeometricTolerance& tolerance) {
        CheckRow(tolerance);
        GeometricTolerance above = tolerance;
        for (const auto& row : tolerance.more) {
            GeometricTolerance own{row.characteristic.value_or(above.characteristic), row.diameter, row.value, row.datums};
            if (!row.characteristic) {
                CheckComposite(above, own);
            }
            CheckRow(own, !row.characteristic);
            above = std::move(own);
        }
        const bool around = tolerance.reach != drawing::ToleranceReach::Feature;
        if (around && !IsProfile(tolerance.characteristic)) {
            Add(Level::Error, "Only a profile goes all around or all over.");
        }
        const auto isDynamic = [](const auto& row) { return Has(row.value, "(DP)"); };
        if (isDynamic(tolerance) || std::any_of(tolerance.more.begin(), tolerance.more.end(), isDynamic)) {
            if (!IsProfile(tolerance.characteristic)) {
                Add(Level::Error, "The triangle for a dynamic zone belongs to a profile.");
            }
        }
    }

    void CheckComposite(const GeometricTolerance& above, const GeometricTolerance& row) {
        if (row.characteristic != Characteristic::Position && !IsProfile(row.characteristic)) {
            Add(Level::Error, "Only position and profile have rows with one sign for all of them.");
        }
        const auto wide = ToleranceValue(above.value, part_.Unit());
        const auto narrow = ToleranceValue(row.value, part_.Unit());
        if (wide && narrow && *narrow >= *wide) {
            Add(Level::Error, "Each row must allow less than the one above it.");
        }
        const bool isStart = row.datums.size() <= above.datums.size() && std::equal(row.datums.begin(), row.datums.end(), above.datums.begin());
        if (!isStart) {
            Add(Level::Error, "A lower row repeats the datums of the row above, in the same order, and may leave out the last ones.");
        }
    }

    /// `refines` is for a row of a composite frame, which may be without datums.
    void CheckRow(const GeometricTolerance& tolerance, bool refines = false) {
        const auto what = tolerance.characteristic;
        const Feature* feature = FeatureOf(*item_);
        const auto value = ToleranceValue(tolerance.value, part_.Unit());
        if (!value) {
            Add(Level::Error, "The tolerance needs a number.");
        } else if (*value <= 0.0 && !HasModifier(tolerance.value)) {
            Add(Level::Error, "The tolerance must be larger than zero.");
        }

        std::set<std::string> letters;
        for (const auto& name : tolerance.datums) {
            const auto letter = DatumLetter(name);
            if (!datums_.contains(letter) && targets_.contains(letter)) {
                if (!letters.insert(letter).second) {
                    Add(Level::Error, "Datum " + letter + " is named twice.");
                }
            } else if (!datums_.contains(letter)) {
                Add(Level::Error, "No face is named datum " + letter + ".");
            } else if (!letters.insert(letter).second) {
                Add(Level::Error, "Datum " + letter + " is named twice.");
            } else if (const Feature* datum = FeatureOfDatum(letter); HasModifier(name) && datum && !datum->IsRound()) {
                Add(Level::Error, "The letter in a circle after datum " + letter + " needs a datum with a size, such as a hole.");
            } else if (std::any_of(datums_.at(letter).begin(), datums_.at(letter).end(), [&](const auto* item) { return !item->on.empty() && !item_->on.empty() && item->on[0] == item_->on[0]; })) {
                Add(Level::Error, "This face is datum " + letter + " itself.");
            }
        }
        if (IsFormTolerance(what) && !tolerance.datums.empty()) {
            Add(Level::Error, "This tolerance is about the face alone, so it has no datum.");
        }
        if (NeedsDatum(what) && tolerance.datums.empty()) {
            Add(Level::Error, "This tolerance needs a datum.");
        }
        if (what == Characteristic::Position && tolerance.datums.empty() && !refines) {
            Add(Level::Warning, "A position without a datum only holds the features of one pattern together.");
        }
        if (what == Characteristic::Concentricity || what == Characteristic::Symmetry) {
            Add(IsAsme() ? Level::Warning : Level::Hint, "ASME Y14.5-2018 no longer has this tolerance. Position, runout or a profile does the same.");
        }
        if (!feature || feature->shape == Shape::Other) {
            return;
        }
        CheckShape(tolerance, *feature);
        if (!tolerance.datums.empty()) {
            CheckDirection(tolerance, *feature);
        }
    }

    void CheckShape(const GeometricTolerance& tolerance, const Feature& feature) {
        const auto what = tolerance.characteristic;
        const bool isFlat = feature.shape == Shape::Plane;
        const bool isWidth = isFlat && item_->on.size() == 2; // A slot or a tab, with a middle plane
        const auto wrong = [&](const std::string& text) { Add(Level::Error, text); };
        switch (what) {
        case Characteristic::Flatness:
            if (!isFlat) {
                wrong("Flatness belongs to a flat face.");
            }
            break;
        case Characteristic::Roundness:
            if (!feature.IsRound()) {
                wrong(std::string(IsAsme() ? "Circularity" : "Roundness") + " belongs to a round face.");
            }
            break;
        case Characteristic::Cylindricity:
            if (feature.shape != Shape::Cylinder) {
                wrong("Cylindricity belongs to a cylinder.");
            }
            break;
        case Characteristic::Runout:
        case Characteristic::TotalRunout: {
            if (tolerance.datums.empty()) {
                break;
            }
            const Feature* axis = FeatureOfDatum(tolerance.datums.front());
            const bool second = tolerance.datums.size() > 1 && FeatureOfDatum(tolerance.datums[1]) && FeatureOfDatum(tolerance.datums[1])->HasAxis();
            if (axis && !axis->HasAxis() && !second) {
                wrong("Runout is measured while the part turns, so its datum must be an axis.");
            } else if (axis && axis->HasAxis()) {
                const bool fits = isFlat ? Parallel(feature.direction, axis->direction)
                                         : feature.shape == Shape::Sphere || (Parallel(feature.direction, axis->direction) && FromAxis(feature.point, axis->point, axis->direction) < 1.0e-4);
                if (!fits) {
                    wrong("This face does not turn around the axis of its datum.");
                }
            }
            break;
        }
        case Characteristic::Position:
            if (isFlat && !isWidth) {
                wrong("Position belongs to something with a middle, such as a hole or a slot. A single flat face takes a profile of a surface.");
            }
            break;
        case Characteristic::Concentricity: {
            const Feature* axis = tolerance.datums.empty() ? nullptr : FeatureOfDatum(tolerance.datums.front());
            if (!feature.IsRound() || (axis && !axis->HasAxis())) {
                wrong("Concentricity belongs to two round faces.");
            } else if (axis && FromAxis(feature.point, axis->point, axis->direction) > 1.0e-4) {
                wrong("This face is not around the axis of its datum.");
            }
            break;
        }
        default:
            break;
        }
        const bool canBeRound = feature.HasAxis() && (what == Characteristic::Position || what == Characteristic::Concentricity || what == Characteristic::Straightness || IsOrientation(what));
        const bool ballZone = feature.shape == Shape::Sphere && what == Characteristic::Position;
        if (tolerance.diameter && !canBeRound && !ballZone) {
            Add(Level::Error, "Only the tolerance of an axis can have a round zone.");
        } else if (!tolerance.diameter && (feature.shape == Shape::Cylinder) && (what == Characteristic::Position || what == Characteristic::Concentricity)) {
            Add(Level::Hint, "Without the diameter sign, the axis may only be off in one direction.");
        }
        if (HasModifier(tolerance.value)) {
            const bool allowed = what == Characteristic::Straightness || what == Characteristic::Position || IsOrientation(what);
            if (!allowed || (isFlat && !isWidth)) {
                Add(Level::Error, "The letter in a circle needs something with a size, such as the diameter of a hole, and one of straightness, orientation or position.");
            }
        }
    }

    /// Whether the face really lies to its first datum as the tolerance says.
    void CheckDirection(const GeometricTolerance& tolerance, const Feature& feature) {
        const auto what = tolerance.characteristic;
        const Feature* datum = FeatureOfDatum(tolerance.datums.front());
        const auto hasWay = [](const Feature& f) { return f.shape == Shape::Plane || f.shape == Shape::StraightEdge || f.HasAxis(); };
        if (!IsOrientation(what) || !datum || !hasWay(*datum) || !hasWay(feature)) {
            return;
        }
        double angle = std::acos(std::clamp(std::abs(Dot(feature.direction, datum->direction)), 0.0, 1.0)) * 180.0 / kPi;
        if ((feature.shape == Shape::Plane) != (datum->shape == Shape::Plane)) {
            angle = 90.0 - angle; // A normal and an axis
        }
        const auto name = DatumLetter(tolerance.datums.front());
        const bool isSquare = angle > 90.0 - 0.01;
        const bool isParallel = angle < 0.01;
        if (what == Characteristic::Perpendicularity && !isSquare) {
            Add(Level::Error, "This is not square to datum " + name + ". The angle is " + Number(std::round(angle * 100.0) / 100.0) + "\u00b0.");
        } else if (what == Characteristic::Parallelism && !isParallel) {
            Add(Level::Error, "This is not parallel to datum " + name + ". The angle is " + Number(std::round(angle * 100.0) / 100.0) + "\u00b0.");
        } else if (what == Characteristic::Angularity && (isSquare || isParallel)) {
            Add(Level::Hint, isSquare ? "This is square to datum " + name + ", so perpendicularity says it more clearly."
                                      : "This is parallel to datum " + name + ", so parallelism says it more clearly.");
        }
    }

    /// Tolerances on the same face have to go together: the one that allows less must be the narrower one.
    void CheckTogether() {
        const auto toleranceOf = [](const Annotation& item) {
            const auto* sign = std::get_if<drawing::Sign>(&item.content);
            return sign ? std::get_if<GeometricTolerance>(sign) : nullptr;
        };
        for (const auto& item : set_.items) {
            item_ = &item;
            if (IsLost(item) || item.on.empty()) {
                continue;
            }
            const auto* own = toleranceOf(item);
            const double value = own ? ToleranceValue(own->value, part_.Unit()).value_or(0.0) : 0.0;
            for (const auto& other : set_.items) {
                if (&other == &item || IsLost(other) || !IsOn(other, item.on[0])) {
                    continue;
                }
                if (const auto* second = toleranceOf(other); own && second) {
                    const double wider = ToleranceValue(second->value, part_.Unit()).value_or(0.0);
                    if (own->characteristic == second->characteristic && own->more == second->more && own->datums == second->datums && other.id < item.id && item.on.size() == other.on.size()) {
                        Add(Level::Error, "This face already has a tolerance of this kind.");
                    }
                    const auto rank = [](Characteristic c) {
                        return IsFormTolerance(c) ? 0 : IsOrientation(c) ? 1
                                                                         : 2;
                    };
                    if (value > 0.0 && wider > 0.0 && rank(own->characteristic) < rank(second->characteristic) && value >= wider) {
                        Add(Level::Warning, "This allows " + Number(value, part_.Unit()) + ", but another tolerance on the same face already allows only " + Number(wider, part_.Unit()) + ".");
                    }
                }
                const auto* size = std::get_if<Size>(&other.content);
                if (!size || !own) {
                    continue;
                }
                const auto nominal = Nominal(other, part_);
                const auto limits = nominal ? LimitsOf(*size, *nominal, set_, part_.Unit()) : std::nullopt;
                const bool isForm = IsFormTolerance(own->characteristic) && !HasModifier(own->value) && !own->diameter;
                if (isForm && value > 0.0 && limits && size->kind != SizeKind::Angle) {
                    const double room = limits->Width() * (size->kind == SizeKind::Radius ? 2.0 : 1.0);
                    if (value >= room) {
                        Add(Level::Warning, "This allows " + Number(value, part_.Unit()) + ", but the size of the same face may only be off by " + Number(room, part_.Unit()) + " in all.");
                    }
                }
                const bool places = own->characteristic == Characteristic::Position;
                const bool ownTolerance = size->tolerance != SizeTolerance::Exact && size->tolerance != SizeTolerance::Reference;
                if (places && size->kind == SizeKind::Distance && other.on.size() == 2 && item.on.size() == 1 && ownTolerance) {
                    Add(Level::Warning, "The position already says how far this may be off, but a size to the same feature has a tolerance of its own. Make that size exact.");
                }
            }
        }
        item_ = nullptr;
    }

    /// Faces that nothing on the model says anything about.
    void CheckFaces() {
        if (set_.items.empty()) {
            return;
        }
        std::vector<Reference> open;
        for (const auto& face : part_.Faces()) {
            const bool isCovered = std::any_of(set_.items.begin(), set_.items.end(), [&](const Annotation& item) {
                const bool says = std::holds_alternative<Size>(item.content) || (std::holds_alternative<drawing::Sign>(item.content) &&
                                                                                 (std::holds_alternative<GeometricTolerance>(std::get<drawing::Sign>(item.content)) ||
                                                                                  std::holds_alternative<drawing::Datum>(std::get<drawing::Sign>(item.content))));
                return says && !IsLost(item) && IsOn(item, face);
            });
            if (!isCovered) {
                open.push_back(face);
            }
        }
        if (open.empty()) {
            return;
        }
        const bool general = set_.general != GeneralTolerance::None;
        const std::string count = open.size() == 1 ? "1 face has" : std::to_string(open.size()) + " faces have";
        found_.push_back({general ? Level::Hint : Level::Warning, 0,
                          count + " no size, tolerance or datum" + (general ? ". " + GeneralName() + " applies." : ", and there is no general tolerance."),
                          std::move(open)});
    }

    const AnnotationSet& set_;
    const PartFeatures& part_;
    const Annotation* item_ = nullptr;
    std::map<std::string, std::vector<const Annotation*>> datums_;
    std::set<std::string> targets_; // Datums that only their targets name
    std::vector<Finding> found_;
};

} // namespace

bool IsFormTolerance(Characteristic what) {
    return what == Characteristic::Straightness || what == Characteristic::Flatness || what == Characteristic::Roundness || what == Characteristic::Cylindricity;
}

bool NeedsDatum(Characteristic what) {
    return !IsFormTolerance(what) && !IsProfile(what) && what != Characteristic::Position && (IsOrientation(what) || IsRunout(what) || what == Characteristic::Concentricity || what == Characteristic::Symmetry);
}

std::optional<double> ToleranceValue(const std::string& text, double unit) {
    std::string number = text;
    std::replace(number.begin(), number.end(), ',', '.');
    const auto start = number.find_first_of("0123456789.");
    if (start == std::string::npos || number.find('-') < start) {
        return std::nullopt;
    }
    std::istringstream stream(number.substr(start));
    stream.imbue(std::locale::classic());
    double value = 0.0;
    return stream >> value ? std::optional(value * unit) : std::nullopt;
}

std::string DatumLetter(const std::string& text) {
    std::string out = text.substr(0, text.find_first_of("(["));
    std::erase(out, ' ');
    return out;
}

std::vector<Finding> Check(const AnnotationSet& set, const PartFeatures& part) {
    return Checker(set, part).Run();
}

} // namespace spark3d::mbd
