#include "spark3d/mbd/characteristics.hpp"

#include "spark3d/drawing/dimensions.hpp"
#include "spark3d/mbd/hole_callout.hpp"

#include "spark3d/mbd/checks.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

namespace spark3d::mbd {

namespace {

using drawing::GeometricTolerance;

// In the order of drawing::Characteristic
constexpr std::array<const char*, 14> kNames{"Straightness", "Flatness", "Circularity", "Cylindricity", "Profile of a line", "Profile of a surface", "Angularity",
                                             "Perpendicularity", "Parallelism", "Position", "Concentricity", "Symmetry", "Circular runout", "Total runout"};
static_assert(static_cast<std::size_t>(drawing::Characteristic::TotalRunout) + 1 == kNames.size());

bool IsToCheck(const Annotation& item) {
    if (const auto* size = std::get_if<Size>(&item.content)) {
        return size->tolerance != SizeTolerance::Exact && size->tolerance != SizeTolerance::Reference;
    }
    const auto* sign = std::get_if<drawing::Sign>(&item.content);
    return !sign || !std::holds_alternative<drawing::Datum>(*sign);
}

const char* NameOf(SizeKind kind) {
    switch (kind) {
    case SizeKind::Diameter: return "Diameter";
    case SizeKind::Radius: return "Radius";
    case SizeKind::Angle: return "Angle";
    case SizeKind::Distance: break;
    }
    return "Length";
}

/// "4" of "4X " in front of a size
int CountIn(const std::string& prefix) {
    const auto digits = prefix.find_first_not_of("0123456789");
    const bool isCount = digits != 0 && digits != std::string::npos && digits < 5 && (prefix[digits] == 'x' || prefix[digits] == 'X');
    return isCount ? std::stoi(prefix.substr(0, digits)) : 1;
}

class Listing {
public:
    Listing(const AnnotationSet& set, const PartFeatures& part)
        : set_(set), part_(part) {}

    void Add(const Annotation& written, std::vector<Characteristic>& out) const {
        const auto item = OnEqualHoles(written, part_);
        Characteristic one;
        one.number = item.number > 0 ? std::to_string(item.number) : std::string();
        one.annotation = item.id;
        one.places = static_cast<int>(item.also.size()) + 1;
        one.requirement = Describe(item, part_, set_.standard);
        if (const auto* size = std::get_if<Size>(&item.content)) {
            AddSize(item, *size, one);
            if (const auto* hole = WholeHoleOf(item, part_)) {
                AddHole(item, *hole, one, out);
                return;
            }
        } else if (const auto* note = std::get_if<Note>(&item.content)) {
            one.kind = "Note";
            one.requirement = note->text;
        } else if (const auto* tolerance = std::get_if<GeometricTolerance>(&std::get<drawing::Sign>(item.content)); tolerance && !tolerance->more.empty()) {
            AddRows(item, *tolerance, one, out);
            return;
        } else if (tolerance) {
            AddRow(*tolerance, one);
        } else {
            one.kind = std::holds_alternative<drawing::SurfaceTexture>(std::get<drawing::Sign>(item.content)) ? "Surface texture" : "Weld";
        }
        out.push_back(std::move(one));
    }

private:
    void AddSize(const Annotation& item, const Size& size, Characteristic& to) const {
        to.kind = NameOf(size.kind);
        to.size = size.kind;
        to.isAngle = size.kind == SizeKind::Angle;
        to.places = std::max(to.places, CountIn(size.prefix));
        to.nominal = Nominal(item, part_);
        if (const auto limits = to.nominal ? LimitsOf(size, *to.nominal, set_, part_.Unit()) : std::nullopt) {
            to.lowest = *to.nominal + limits->lower;
            to.highest = *to.nominal + limits->upper;
        }
    }

    /// One line for each size of the hole. Only its diameter has a tolerance of its own, and the others have the general one.
    void AddHole(const Annotation& item, const drawing::Hole& hole, const Characteristic& start, std::vector<Characteristic>& out) const {
        std::vector<Characteristic> all;
        const auto add = [&](const char* kind, SizeKind size, double value, const std::string& text, std::optional<Feature::Shape> step) {
            auto one = start;
            one.kind = kind;
            one.requirement = text;
            one.size = size;
            one.isAngle = size == SizeKind::Angle;
            one.nominal = value;
            one.lowest = one.highest = std::nullopt;
            Size general;
            general.kind = size;
            if (const auto limits = LimitsOf(general, value, set_, part_.Unit())) {
                one.lowest = value + limits->lower;
                one.highest = value + limits->upper;
            }
            for (const auto* walls : {&item.on, &item.also}) {
                for (const auto& wall : step ? *walls : std::vector<Reference>{}) {
                    if (const auto face = StepOfHole(wall, *step, part_)) {
                        one.on.push_back(*face);
                    }
                }
            }
            all.push_back(std::move(one));
        };
        const auto length = [&](double value) { return drawing::LengthNumber(value, part_.Unit(), 2, set_.standard); };
        all.push_back(start);
        if (hole.depth > 0.0) {
            add("Depth", SizeKind::Distance, hole.depth, length(hole.depth), std::nullopt);
        }
        if (hole.boreDiameter > 0.0) {
            add("Counterbore diameter", SizeKind::Diameter, hole.boreDiameter, "\u00d8" + length(hole.boreDiameter), Feature::Shape::Cylinder);
            add("Counterbore depth", SizeKind::Distance, hole.boreDepth, length(hole.boreDepth), Feature::Shape::Cylinder);
        }
        if (hole.sinkDiameter > 0.0) {
            add("Countersink diameter", SizeKind::Diameter, hole.sinkDiameter, "\u00d8" + length(hole.sinkDiameter), Feature::Shape::Cone);
            add("Countersink angle", SizeKind::Angle, hole.sinkAngle, drawing::NumberText(hole.sinkAngle, 1) + "\u00b0", Feature::Shape::Cone);
        }
        if (!hole.thread.empty()) {
            auto one = start;
            one.kind = "Thread";
            one.requirement = hole.thread + (hole.threadDepth > 0.0 ? ", depth " + length(hole.threadDepth) : std::string());
            one.size.reset();
            one.nominal = one.lowest = one.highest = std::nullopt;
            all.push_back(std::move(one));
        }
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (all.size() > 1 && !all[i].number.empty()) {
                all[i].number += "." + std::to_string(i + 1);
            }
            out.push_back(std::move(all[i]));
        }
    }

    void AddRow(const GeometricTolerance& row, Characteristic& to) const {
        to.kind = ToleranceName(row.characteristic);
        to.tolerance = row;
        to.highest = ToleranceValue(row.value, part_.Unit());
        to.growsWithSize = row.value.find("(M)") != std::string::npos || row.value.find("(L)") != std::string::npos;
        for (const auto& datum : row.datums) {
            to.datums += (to.datums.empty() ? "" : " | ") + datum;
        }
    }

    void AddRows(const Annotation& item, const GeometricTolerance& tolerance, const Characteristic& start, std::vector<Characteristic>& out) const {
        GeometricTolerance row = tolerance;
        row.more.clear();
        for (std::size_t i = 0; i <= tolerance.more.size(); ++i) {
            if (i > 0) {
                const auto& next = tolerance.more[i - 1];
                row = {next.characteristic.value_or(row.characteristic), next.diameter, next.value, next.datums};
            }
            auto one = start;
            one.number += one.number.empty() ? "" : "." + std::to_string(i + 1);
            auto alone = item;
            alone.content = drawing::Sign(row);
            one.requirement = Describe(alone, part_, set_.standard);
            AddRow(row, one);
            out.push_back(std::move(one));
        }
    }

    const AnnotationSet& set_;
    const PartFeatures& part_;
};

/// Without zeros at the end
std::string Number(std::optional<double> value) {
    if (!value) {
        return {};
    }
    auto text = std::to_string(std::round(*value * 1.0e5) / 1.0e5);
    text.erase(text.find_last_not_of('0') + 1);
    if (text.ends_with('.')) {
        text.pop_back();
    }
    return text == "-0" ? "0" : text;
}

} // namespace

const char* ToleranceName(drawing::Characteristic what) { return kNames[static_cast<std::size_t>(what)]; }

int NumberCharacteristics(AnnotationSet& set) {
    for (const auto& item : set.items) {
        set.nextNumber = std::max(set.nextNumber, item.number + 1);
    }
    int count = 0;
    for (auto& item : set.items) {
        if (item.number == 0 && !item.hidden && IsToCheck(item)) {
            item.number = set.nextNumber++;
            ++count;
        }
    }
    return count;
}

std::vector<Characteristic> CharacteristicsOf(const AnnotationSet& set, const PartFeatures& part) {
    std::vector<const Annotation*> items;
    for (const auto& item : set.items) {
        if (!item.hidden && IsToCheck(item)) {
            items.push_back(&item);
        }
    }
    std::stable_sort(items.begin(), items.end(), [](const auto* a, const auto* b) { return a->number > 0 && (b->number == 0 || a->number < b->number); });
    std::vector<Characteristic> out;
    const Listing listing(set, part);
    for (const auto* item : items) {
        listing.Add(*item, out);
    }
    return out;
}

std::vector<std::vector<std::string>> InspectionTable(const std::vector<Characteristic>& characteristics, const ProductData& product, double unit) {
    std::vector<std::vector<std::string>> out;
    for (const auto& [name, text] : product) {
        out.push_back({name, text});
    }
    const bool isInches = std::abs(unit - 25.4) < 1.0e-9;
    const std::string length = isInches ? "in" : std::abs(unit - 1.0) < 1.0e-9 ? "mm"
                                                                               : Number(unit) + " mm";
    out.emplace_back();
    out.push_back({"Number", "Characteristic", "Requirement", "Places", "Datums", "Nominal", "Lowest", "Highest", "Unit", "Measured", "Accepted", "Tool", "Remarks"});
    for (const auto& one : characteristics) {
        const double by = one.isAngle ? 1.0 : unit;
        const auto in = [by](std::optional<double> value) { return Number(value ? std::optional(*value / by) : std::nullopt); };
        const bool isMeasured = one.nominal || one.highest;
        out.push_back({one.number, one.kind, one.requirement, std::to_string(one.places), one.datums, in(one.nominal), in(one.lowest), in(one.highest),
                       !isMeasured ? "" : one.isAngle ? "deg"
                                                      : length,
                       "", "", "", one.growsWithSize ? "The highest value grows with the size of the feature" : ""});
    }
    return out;
}

} // namespace spark3d::mbd
