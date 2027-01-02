#include "spark3d/mbd/advice.hpp"

#include "math.hpp"
#include "spark3d/drawing/dimensions.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <optional>
#include <set>
#include <utility>

namespace spark3d::mbd {

using namespace math;
using drawing::Characteristic;
using Shape = Feature::Shape;

namespace {

struct Face {
    Reference on;
    const Feature* feature = nullptr;
};

/// The usual clearance hole for each metric screw, and the screw.
constexpr std::array<std::pair<double, double>, 13> kClearance{{{2.4, 2.0}, {2.9, 2.5}, {3.4, 3.0}, {4.5, 4.0}, {5.5, 5.0}, {6.6, 6.0}, {9.0, 8.0}, {11.0, 10.0}, {13.5, 12.0}, {17.5, 16.0}, {22.0, 20.0}, {26.0, 24.0}, {33.0, 30.0}}};

double Longest(const Feature& f) {
    double most = 0.0;
    for (const auto& a : f.outline) {
        for (const auto& b : f.outline) {
            most = std::max(most, Length(Sub(a, b)));
        }
    }
    return most;
}

class Adviser {
public:
    Adviser(const AnnotationSet& set, const PartFeatures& part, const std::string& body, const AdviceOptions& options)
        : set_(set), part_(part), options_(options) {
        for (const auto& reference : part.Faces()) {
            const auto* feature = reference.body == body ? part.Find(reference) : nullptr;
            if (feature && feature->area > 0.0) {
                faces_.push_back({reference, feature});
            }
        }
        std::stable_sort(faces_.begin(), faces_.end(), [](const Face& a, const Face& b) { return a.feature->area > b.feature->area; });
    }

    std::vector<Advice> Run() {
        FindDatums();
        if (datums_.empty()) {
            return std::move(out_);
        }
        if (options_.faces) {
            AddForms();
        }
        if (options_.holes) {
            AddHoles();
        }
        return std::move(out_);
    }

private:
    struct Base {
        std::string letter;
        Face face;
    };

    void Add(const Reference& on, drawing::Sign sign, std::string reason, std::vector<Reference> also = {}) {
        Advice advice;
        advice.item.on = {on};
        advice.item.also = std::move(also);
        advice.item.content = std::move(sign);
        std::vector<drawing::ModelAnnotation> others = Shown(set_, part_);
        AnnotationSet mine = set_;
        mine.items.clear();
        for (const auto& each : out_) {
            mine.items.push_back(each.item);
            mine.items.back().id = -static_cast<int>(mine.items.size()); // Place() leaves out the item that it places.
        }
        const auto more = Shown(mine, part_);
        others.insert(others.end(), more.begin(), more.end());
        Place(advice.item, part_, options_.sight, set_.textHeight, others);
        advice.reason = std::move(reason);
        out_.push_back(std::move(advice));
    }

    [[nodiscard]] bool HasTolerance(const Feature& f, const std::set<Characteristic>& kinds) const {
        return std::any_of(set_.items.begin(), set_.items.end(), [&](const Annotation& item) {
            const auto* sign = std::get_if<drawing::Sign>(&item.content);
            const auto* tolerance = sign ? std::get_if<drawing::GeometricTolerance>(sign) : nullptr;
            const auto isAbout = [&](const Reference& on) {
                const auto* other = part_.Find(on);
                return other && (other == &f || (other->HasAxis() && f.HasAxis() && SameRoundFeature(*other, f)));
            };
            return tolerance && kinds.contains(tolerance->characteristic) &&
                   (std::any_of(item.on.begin(), item.on.end(), isAbout) || std::any_of(item.also.begin(), item.also.end(), isAbout));
        });
    }

    /// Whether this face can be another datum: it holds the part in a way that the ones before do not.
    [[nodiscard]] bool Helps(const Feature& f) const {
        return std::all_of(datums_.begin(), datums_.end(), [&](const Base& base) {
            const auto& other = *base.face.feature;
            if (f.shape == Shape::Plane && other.shape == Shape::Plane) {
                return Square(f.direction, other.direction);
            }
            return f.shape == Shape::Plane ? Parallel(f.direction, other.direction) : Parallel(f.direction, other.direction) && !SameRoundFeature(f, other);
        });
    }

    void FindDatums() {
        for (const auto& item : set_.items) {
            const auto* sign = std::get_if<drawing::Sign>(&item.content);
            const auto* datum = sign ? std::get_if<drawing::Datum>(sign) : nullptr;
            const auto face = std::find_if(faces_.begin(), faces_.end(), [&](const Face& f) { return datum && !item.on.empty() && f.on == item.on.front(); });
            if (face != faces_.end() && datums_.size() < 3) {
                datums_.push_back({datum->letter, *face});
            }
        }
        if (!options_.datums || !datums_.empty() || faces_.empty()) {
            return;
        }
        // A turned part is held at its largest round face, and any other one rests on its largest flat face.
        double flat = 0.0;
        double round = 0.0;
        for (const auto& f : faces_) {
            (f.feature->shape == Shape::Plane ? flat : round) += f.feature->shape == Shape::Plane || (f.feature->shape == Shape::Cylinder && !f.feature->inside) ? f.feature->area : 0.0;
        }
        const bool isTurned = round > flat;
        AnnotationSet letters = set_;
        const auto take = [&](const Face& face, const std::string& reason) {
            const auto letter = NextDatumLetter(letters);
            Annotation used;
            used.content = drawing::Sign{drawing::Datum{letter}};
            letters.items.push_back(used);
            datums_.push_back({letter, face});
            Add(face.on, drawing::Datum{letter}, reason);
        };
        for (const auto& f : faces_) {
            if (f.feature->shape == (isTurned ? Shape::Cylinder : Shape::Plane) && !(isTurned && f.feature->inside)) {
                take(f, isTurned ? "The largest round face holds the part" : "The part rests on its largest flat face");
                break;
            }
        }
        for (const auto& f : faces_) {
            if (datums_.empty() || datums_.size() >= (isTurned ? 2U : 3U)) {
                break;
            }
            if (f.feature->shape == Shape::Plane && Helps(*f.feature)) {
                take(f, isTurned ? "This end stops the part along its axis" : datums_.size() == 1 ? "This side lines the part up" : "This side stops the part along the last direction");
            }
        }
    }

    /// From the tables of ISO 2768-2 for flat faces and for square ones, by the size of the face
    [[nodiscard]] double Allowed(double size, bool isForm) const {
        static constexpr std::array<double, 5> kFormSizes{10.0, 30.0, 100.0, 300.0, 1000.0};
        static constexpr std::array<std::array<double, 6>, 3> kForm{{{0.02, 0.05, 0.1, 0.2, 0.3, 0.4}, {0.05, 0.1, 0.2, 0.4, 0.6, 0.8}, {0.1, 0.2, 0.4, 0.8, 1.2, 1.6}}};
        static constexpr std::array<double, 3> kSquareSizes{100.0, 300.0, 1000.0};
        static constexpr std::array<std::array<double, 4>, 3> kSquare{{{0.2, 0.3, 0.4, 0.5}, {0.4, 0.6, 0.8, 1.0}, {0.6, 1.0, 1.5, 2.0}}};
        const auto grade = static_cast<std::size_t>(options_.accuracy);
        const auto step = [size](const auto& sizes) { return static_cast<std::size_t>(std::count_if(sizes.begin(), sizes.end(), [size](double each) { return size > each; })); };
        return isForm ? kForm[grade][step(kFormSizes)] : kSquare[grade][step(kSquareSizes)];
    }
    [[nodiscard]] double AllowedRunout() const { return std::array{0.1, 0.2, 0.5}[static_cast<std::size_t>(options_.accuracy)]; }
    [[nodiscard]] std::string Text(double mm) const { return drawing::NumberText(mm / part_.Unit(), part_.Unit() > 1.0 ? 4 : 3); }

    void AddForms() {
        const auto& first = datums_.front();
        const auto& base = *first.face.feature;
        const std::set<Characteristic> own{Characteristic::Flatness, Characteristic::Cylindricity, Characteristic::Roundness};
        if (!HasTolerance(base, own)) {
            const bool isFlat = base.shape == Shape::Plane;
            Add(first.face.on, drawing::GeometricTolerance{isFlat ? Characteristic::Flatness : Characteristic::Cylindricity, false, Text(Allowed(isFlat ? Longest(base) : 2.0 * base.radius, true)), {}},
                "Everything is measured from datum " + first.letter + ", so its own form comes first");
        }
        const std::set<Characteristic> toOthers{Characteristic::Perpendicularity, Characteristic::Parallelism, Characteristic::Angularity, Characteristic::Runout,
                                                Characteristic::TotalRunout, Characteristic::Position, Characteristic::Concentricity, Characteristic::SurfaceProfile};
        for (std::size_t i = 1; i < datums_.size(); ++i) {
            const auto& f = *datums_[i].face.feature;
            if (!HasTolerance(f, toOthers)) {
                Add(datums_[i].face.on, drawing::GeometricTolerance{Characteristic::Perpendicularity, false, Text(Allowed(Longest(f), false)), {first.letter}},
                    "Datum " + datums_[i].letter + " stands square on datum " + first.letter);
            }
        }
        if (base.shape == Shape::Plane) {
            // The opposite face, when it is large enough to matter
            for (const auto& f : faces_) {
                if (f.feature != &base && f.feature->shape == Shape::Plane && Dot(f.feature->direction, base.direction) < -1.0 + kSameWay && f.feature->area > 0.3 * base.area) {
                    if (!HasTolerance(*f.feature, toOthers)) {
                        Add(f.on, drawing::GeometricTolerance{Characteristic::Parallelism, false, Text(Allowed(Longest(*f.feature), true)), {first.letter}},
                            "This face lies across from datum " + first.letter);
                    }
                    break;
                }
            }
            return;
        }
        std::vector<const Feature*> done{&base};
        for (const auto& f : faces_) {
            const bool isBeside = f.feature->shape == Shape::Cylinder && Parallel(f.feature->direction, base.direction) && FromAxis(f.feature->point, base.point, base.direction) < 1.0e-3;
            const bool isKnown = std::any_of(done.begin(), done.end(), [&](const Feature* other) { return SameRoundFeature(*other, *f.feature); });
            if (isBeside && !isKnown && done.size() < 6) {
                done.push_back(f.feature);
                if (!HasTolerance(*f.feature, toOthers)) {
                    Add(f.on, drawing::GeometricTolerance{Characteristic::Runout, false, Text(AllowedRunout()), {first.letter}}, "This round face turns with datum " + first.letter);
                }
            }
        }
    }

    void AddHoles() {
        const auto& base = *datums_.front().face.feature;
        std::vector<std::vector<Face>> groups; // Holes of one size
        std::vector<const Feature*> seen;
        for (const auto& f : faces_) {
            if (f.feature->shape != Shape::Cylinder || !f.feature->inside || f.feature->sweep < 0.95 * kPi || !Parallel(f.feature->direction, base.direction) || f.feature->radius > 25.0) {
                continue;
            }
            const bool isCenter = base.shape == Shape::Cylinder && FromAxis(f.feature->point, base.point, base.direction) < 1.0e-3;
            if (isCenter || std::any_of(seen.begin(), seen.end(), [&](const Feature* other) { return SameRoundFeature(*other, *f.feature); })) {
                continue;
            }
            seen.push_back(f.feature);
            const auto same = std::find_if(groups.begin(), groups.end(), [&](const auto& group) { return std::abs(group.front().feature->radius - f.feature->radius) < 1.0e-3; });
            same == groups.end() ? groups.push_back({f}) : same->push_back(f);
        }
        std::vector<std::string> letters;
        for (const auto& datum : datums_) {
            letters.push_back(datum.letter);
        }
        for (auto& group : groups) {
            std::erase_if(group, [&](const Face& hole) { return HasTolerance(*hole.feature, {Characteristic::Position}); });
            if (group.empty()) {
                continue;
            }
            const auto& face = group.front();
            std::vector<Reference> others;
            std::transform(group.begin() + 1, group.end(), std::back_inserter(others), [](const Face& hole) { return hole.on; });
            const double wide = 2.0 * face.feature->radius;
            const auto screw = std::find_if(kClearance.begin(), kClearance.end(), [wide](const auto& each) { return std::abs(each.first - wide) < 0.11; });
            const bool isForScrew = screw != kClearance.end();
            const double value = isForScrew ? wide - screw->second : AllowedRunout();
            const std::string many = group.size() > 1 ? "These " + std::to_string(group.size()) + " holes" : "This hole";
            Add(face.on, drawing::GeometricTolerance{Characteristic::Position, true, Text(value) + (isForScrew ? "(M)" : ""), letters},
                isForScrew ? many + " leave " + Text(value) + " around an M" + drawing::NumberText(screw->second, 1) + " screw, so they may be off by that much"
                           : many + " can be found from the datums",
                std::move(others));
        }
    }

    const AnnotationSet& set_;
    const PartFeatures& part_;
    const AdviceOptions& options_;
    std::vector<Face> faces_; // The largest first
    std::vector<Base> datums_;
    std::vector<Advice> out_;
};

} // namespace

std::vector<Advice> SuggestTolerances(const AnnotationSet& set, const PartFeatures& part, const std::string& body, const AdviceOptions& options) {
    return Adviser(set, part, body, options).Run();
}

} // namespace spark3d::mbd
