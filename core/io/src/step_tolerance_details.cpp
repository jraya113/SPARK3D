#include "step_tolerance_details.hpp"

#include <algorithm>
#include <array>
#include <set>
#include <sstream>
#include <string>
#include <utility>

namespace spark3d::io {

namespace {

constexpr const char* kTolerance = "GEOMETRIC_TOLERANCE";
constexpr const char* kWithDatums = "GEOMETRIC_TOLERANCE_WITH_DATUM_REFERENCE";
constexpr const char* kWithSigns = "GEOMETRIC_TOLERANCE_WITH_MODIFIERS";
constexpr const char* kEach = "GEOMETRIC_TOLERANCE_WITH_DEFINED_UNIT";
constexpr const char* kEachArea = "GEOMETRIC_TOLERANCE_WITH_DEFINED_AREA_UNIT";
constexpr const char* kUneven = "UNEQUALLY_DISPOSED_GEOMETRIC_TOLERANCE";
constexpr const char* kAllAround = "ALL_AROUND_SHAPE_ASPECT";
constexpr const char* kComposite = "composite";   // The lower row refines the upper one.
constexpr const char* kPrecedence = "precedence"; // Each row stands for itself.

// In the order of ToleranceKind
constexpr std::array<const char*, 14> kKinds{"STRAIGHTNESS_TOLERANCE", "FLATNESS_TOLERANCE", "ROUNDNESS_TOLERANCE", "CYLINDRICITY_TOLERANCE",
                                             "LINE_PROFILE_TOLERANCE", "SURFACE_PROFILE_TOLERANCE", "ANGULARITY_TOLERANCE",
                                             "PERPENDICULARITY_TOLERANCE", "PARALLELISM_TOLERANCE", "POSITION_TOLERANCE", "CONCENTRICITY_TOLERANCE",
                                             "SYMMETRY_TOLERANCE", "CIRCULAR_RUNOUT_TOLERANCE", "TOTAL_RUNOUT_TOLERANCE"};
static_assert(static_cast<std::size_t>(ToleranceKind::TotalRunout) + 1 == kKinds.size());

/// A tolerance by its kinds, such as a position that also has datums.
using Kinds = std::map<std::string, std::string>; // The order is the one that STEP files need

std::string Joined(const std::vector<std::string>& fields) {
    std::string out;
    for (const auto& field : fields) {
        out += (out.empty() ? "" : ",") + field;
    }
    return out;
}

std::string TextOf(const Kinds& kinds) {
    std::string out = "(";
    for (const auto& [kind, fields] : kinds) {
        out += " " + kind + "(" + fields + ")";
    }
    return out + " )";
}

std::string MaterialSign(MaterialCondition condition) {
    return condition == MaterialCondition::Maximum ? ".MAXIMUM_MATERIAL_REQUIREMENT." : ".LEAST_MATERIAL_REQUIREMENT.";
}

class Writing {
public:
    Writing(StepFileText& file, int id, const WrittenAnnotation& place)
        : file_(file), id_(id), place_(place) {}

    void Run(const StepTolerance& tolerance) {
        if (!Read()) {
            return;
        }
        if (tolerance.allAround) {
            SetAllAround();
        } else if (tolerance.allOver) { // Of the whole part instead of a place on it
            SetPlace(NumberIn(part_).value_or(aspect_));
        }
        if (tolerance.each) {
            SetEach(*tolerance.each);
        }
        if (tolerance.outside) {
            kinds_[kUneven] = Ref(Length(*tolerance.outside));
        }
        if (tolerance.allAround || tolerance.allOver || tolerance.each || tolerance.outside) {
            file_.Replace(id_, TextOf(kinds_));
        }
        if (tolerance.projected) {
            const int zone = Zone(id_, tolerance.diameter);
            file_.Add("PROJECTED_ZONE_DEFINITION(" + Ref(zone) + ",()," + Ref(aspect_) + "," + Ref(Length(*tolerance.projected)) + ")");
        }
        int upper = id_;
        for (const auto& row : tolerance.more) {
            upper = AddRow(row, upper);
        }
    }

private:
    bool Read() {
        for (const char* kind : kKinds) {
            const auto own = file_.Fields(id_, kind);
            if (!own) {
                continue;
            }
            auto common = file_.Fields(id_, kTolerance);
            if (common) {
                kinds_[kind] = Joined(*own);
                for (const char* other : {kWithDatums, kWithSigns}) {
                    if (const auto fields = file_.Fields(id_, other)) {
                        kinds_[other] = Joined(*fields);
                    }
                }
            } else {
                common = own;
                kinds_[kind].clear();
                if (common->size() > 4) { // Its datums
                    kinds_[kWithDatums] = common->back();
                    common->resize(4);
                }
            }
            return common->size() == 4 && Take(*common);
        }
        return false;
    }

    bool Take(const std::vector<std::string>& common) {
        common_ = common;
        kinds_[kTolerance] = Joined(common);
        aspect_ = NumberIn(common[3]).value_or(0);
        const auto value = NumberIn(common[2]);
        for (const char* kind : {"LENGTH_MEASURE_WITH_UNIT", "MEASURE_WITH_UNIT"}) {
            const auto fields = value ? file_.Fields(*value, kind) : std::nullopt;
            if (fields && fields->size() == 2) {
                unit_ = (*fields)[1];
            }
        }
        for (const char* kind : {"SHAPE_ASPECT", "COMPOSITE_SHAPE_ASPECT", "DATUM_FEATURE"}) {
            const auto fields = file_.Fields(aspect_, kind);
            if (fields && fields->size() > 2) {
                part_ = (*fields)[2];
            }
        }
        return aspect_ > 0 && !unit_.empty() && !part_.empty();
    }

    int Length(double value) { return file_.Add("LENGTH_MEASURE_WITH_UNIT(LENGTH_MEASURE(" + RealText(value) + ")," + unit_ + ")"); }

    void SetAllAround() {
        const int around = file_.Add(std::string(kAllAround) + "('','multiple elements'," + part_ + ",.F.)");
        file_.Add("SHAPE_ASPECT_RELATIONSHIP('',$," + Ref(around) + "," + Ref(aspect_) + ")");
        SetPlace(around);
    }

    void SetPlace(int place) {
        common_[3] = Ref(place);
        kinds_[kTolerance] = Joined(common_);
        aspect_ = place;
    }

    void SetEach(const StepUnitArea& each) {
        kinds_[kEach] = Ref(Length(each.length));
        if (each.circle) {
            kinds_[kEachArea] = ".CIRCULAR.,$";
        } else if (each.width > 0.0) {
            kinds_[kEachArea] = ".RECTANGULAR.," + Ref(Length(each.width));
        }
    }

    /// The zone that the file has for a tolerance, or a new one.
    int Zone(int tolerance, bool isRound) {
        for (const int zone : file_.All("TOLERANCE_ZONE")) {
            const auto fields = file_.Fields(zone, "TOLERANCE_ZONE");
            const auto of = fields && fields->size() == 6 ? NumbersIn((*fields)[4]) : std::vector<int>{};
            if (std::find(of.begin(), of.end(), tolerance) != of.end()) {
                return zone;
            }
        }
        const int form = file_.Add(std::string("TOLERANCE_ZONE_FORM(") + (isRound ? "'cylindrical or circular'" : "'parallel planes'") + ")");
        return file_.Add("TOLERANCE_ZONE('',''," + part_ + ",.F.,(" + Ref(tolerance) + ")," + Ref(form) + ")");
    }

    int Datum(const std::string& letter) const {
        for (const int datum : file_.All("DATUM")) {
            const auto fields = file_.Fields(datum, "DATUM");
            if (fields && fields->size() == 5 && fields->back() == Quoted(letter)) {
                return datum;
            }
        }
        return 0;
    }

    std::string PlaceOfDatum(const std::vector<StepDatum>& together) {
        const auto signs = [](const StepDatum& datum) {
            return datum.condition == MaterialCondition::None ? std::string("$") : "(SIMPLE_DATUM_REFERENCE_MODIFIER(" + MaterialSign(datum.condition) + "))";
        };
        std::string base;
        if (together.size() == 1) {
            base = Ref(Datum(together.front().letter));
        } else {
            std::vector<int> all;
            for (const auto& datum : together) {
                all.push_back(file_.Add("DATUM_REFERENCE_ELEMENT('',''," + part_ + ",.F.," + Ref(Datum(datum.letter)) + "," + signs(datum) + ")"));
            }
            base = "COMMON_DATUM_LIST(" + ListOf(all) + ")";
        }
        return Ref(file_.Add("DATUM_REFERENCE_COMPARTMENT('',''," + part_ + ",.F.," + base + "," + (together.size() == 1 ? signs(together.front()) : "$") + ")"));
    }

    int AddRow(const StepTolerance& row, int upper) {
        Kinds kinds;
        kinds[kKinds[static_cast<std::size_t>(row.kind)]].clear();
        kinds[kTolerance] = common_[0] + ",''," + Ref(Length(row.value)) + "," + Ref(aspect_);
        if (!row.datums.empty()) {
            std::vector<std::string> places;
            for (const auto& together : row.datums) {
                places.push_back(PlaceOfDatum(together));
            }
            kinds[kWithDatums] = "(" + Ref(file_.Add("DATUM_SYSTEM('',''," + part_ + ",.F.,(" + Joined(places) + "))")) + ")";
        }
        if (row.condition != MaterialCondition::None) {
            kinds[kWithSigns] = "(" + MaterialSign(row.condition) + ")";
        }
        const int added = file_.Add(TextOf(kinds));
        if (row.diameter) {
            Zone(added, true);
        }
        file_.Add(std::string("GEOMETRIC_TOLERANCE_RELATIONSHIP('") + (row.hasOwnSign ? kPrecedence : kComposite) + "',''," + Ref(upper) + "," + Ref(added) + ")");
        if (place_.callout > 0 && place_.model > 0) {
            file_.Add("DRAUGHTING_MODEL_ITEM_ASSOCIATION('PMI representation to presentation link',''," + Ref(added) + "," + Ref(place_.model) + "," +
                      Ref(place_.callout) + ")");
        }
        return added;
    }

    StepFileText& file_;
    int id_;
    WrittenAnnotation place_;
    Kinds kinds_;
    std::vector<std::string> common_; // Name, description, size, and place on the part
    std::string unit_;
    std::string part_;
    int aspect_ = 0;
};

std::optional<double> LengthOf(const StepFileText& file, const std::string& field) { return LengthInMm(file, NumberIn(field).value_or(0)); }

/// The same tolerance without the kinds that Open CASCADE does not know together with others.
void Simplify(StepFileText& file, int id) {
    Kinds kinds;
    for (const char* kind : kKinds) {
        if (file.Fields(id, kind)) {
            kinds[kind].clear();
        }
    }
    for (const char* kind : {kTolerance, kWithDatums, kWithSigns, "GEOMETRIC_TOLERANCE_WITH_MAXIMUM_TOLERANCE"}) {
        if (const auto fields = file.Fields(id, kind)) {
            kinds[kind] = Joined(*fields);
        }
    }
    if (kinds.size() == 2 && kinds.contains(kTolerance)) { // One alone is written in the short way.
        const auto& kind = kinds.begin()->first == kTolerance ? kinds.rbegin()->first : kinds.begin()->first;
        file.Replace(id, kind + "(" + kinds.at(kTolerance) + ")");
    } else {
        file.Replace(id, TextOf(kinds));
    }
}

void SetName(StepFileText& file, int id, const std::string& name) {
    const auto set = [&](const char* kind) {
        auto fields = file.Fields(id, kind);
        const bool isIt = fields && fields->size() > 3;
        if (isIt) {
            fields->front() = name;
            file.SetFields(id, kind, *fields);
        }
        return isIt;
    };
    if (!set(kTolerance)) {
        static_cast<void>(std::any_of(kKinds.begin(), kKinds.end(), set));
    }
}

/// Open CASCADE only reads the datums that a tolerance names. Each other one gets a tolerance that is not in the file.
void NameLoneDatums(StepFileText& file, std::map<int, ToleranceInFile>& tolerances) {
    std::set<int> named;
    const auto note = [&](const char* kind, std::size_t place) {
        for (const int id : file.All(kind)) {
            const auto fields = file.Fields(id, kind);
            const auto some = fields && fields->size() > place ? (*fields)[place] : std::string();
            if (const auto one = NumberIn(some)) {
                named.insert(*one);
            }
        }
    };
    note("DATUM_REFERENCE_COMPARTMENT", 4);
    note("DATUM_REFERENCE_ELEMENT", 4);
    note("DATUM_REFERENCE", 1);
    const auto units = file.All("LENGTH_UNIT");
    for (const int id : units.empty() ? std::vector<int>{} : file.All("DATUM")) {
        const auto fields = file.Fields(id, "DATUM");
        if (!fields || fields->size() != 5 || named.contains(id)) {
            continue;
        }
        const auto& part = (*fields)[2];
        const int size = file.Add("LENGTH_MEASURE_WITH_UNIT(LENGTH_MEASURE(1.)," + Ref(units.front()) + ")");
        const int place = file.Add("DATUM_REFERENCE_COMPARTMENT('',''," + part + ",.F.," + Ref(id) + ",$)");
        const int system = file.Add("DATUM_SYSTEM('',''," + part + ",.F.,(" + Ref(place) + "))");
        const int added = file.Add("PARALLELISM_TOLERANCE('','',$,$,$)"); // Its name has its own number.
        file.Replace(added, "PARALLELISM_TOLERANCE(" + Quoted(WithMark(static_cast<std::size_t>(added), {})) + ",''," + Ref(size) + "," + part + ",(" + Ref(system) + "))");
        tolerances[added].isMadeUp = true;
    }
}

/// Open CASCADE writes the signs of the datums in a common one, such as A(M)-B(M), without the word that says what they are.
void NameDatumSigns(StepFileText& file) {
    constexpr const char* kElement = "DATUM_REFERENCE_ELEMENT";
    for (const int id : file.All(kElement)) {
        auto fields = file.Fields(id, kElement);
        if (!fields || fields->size() != 6 || !fields->back().starts_with("(") || fields->back().find("MODIFIER") != std::string::npos) {
            continue;
        }
        std::string out;
        std::istringstream signs(fields->back().substr(1, fields->back().size() - 2));
        for (std::string sign; std::getline(signs, sign, ',');) {
            const auto from = sign.find('.');
            const auto to = sign.rfind('.');
            if (from != std::string::npos && to > from) {
                out += (out.empty() ? "" : ",") + std::string("SIMPLE_DATUM_REFERENCE_MODIFIER(") + sign.substr(from, to - from + 1) + ")";
            }
        }
        fields->back() = out.empty() ? "$" : "(" + out + ")";
        file.SetFields(id, kElement, *fields);
    }
}

/// Some programs write a fit such as 'G6' as one word. It belongs into two.
void DivideFits(StepFileText& file) {
    constexpr const char* kFit = "LIMITS_AND_FITS";
    for (const int id : file.All(kFit)) {
        auto fields = file.Fields(id, kFit);
        const auto digits = fields && fields->size() == 4 ? fields->front().find_first_of("0123456789") : std::string::npos;
        if (digits == std::string::npos || digits < 2 || ((*fields)[2] != "''" && (*fields)[2] != "$")) {
            continue;
        }
        (*fields)[2] = "'" + fields->front().substr(digits);
        fields->front() = fields->front().substr(0, digits) + "'";
        file.SetFields(id, kFit, *fields);
    }
}

} // namespace

void AddToleranceDetails(StepFileText& file, const std::vector<StepAnnotation>& annotations, const std::vector<WrittenAnnotation>& written) {
    NameDatumSigns(file);
    for (const int zone : file.All("RUNOUT_ZONE_DEFINITION")) {
        file.Remove(zone);
    }
    for (const int way : file.All("RUNOUT_ZONE_ORIENTATION")) {
        for (const int angle : NumbersIn(file.Body(way))) {
            file.Remove(angle);
        }
        file.Remove(way);
    }
    for (std::size_t i = 0; i < std::min(annotations.size(), written.size()); ++i) {
        const auto& tolerance = annotations[i].tolerance;
        const bool isPlain = !tolerance.allAround && !tolerance.allOver && !tolerance.each && !tolerance.outside && !tolerance.projected && tolerance.more.empty();
        if (annotations[i].kind == StepAnnotation::Kind::Tolerance && !isPlain && written[i].thing > 0) {
            Writing(file, written[i].thing, written[i]).Run(tolerance);
        }
    }
}

std::map<int, ToleranceInFile> TakeToleranceDetails(StepFileText& file) {
    std::map<int, ToleranceInFile> out;
    std::vector<int> all = file.All(kTolerance);
    for (const char* kind : kKinds) {
        const auto some = file.All(kind);
        all.insert(all.end(), some.begin(), some.end());
    }
    std::sort(all.begin(), all.end());
    all.erase(std::unique(all.begin(), all.end()), all.end());
    for (const int id : all) {
        auto& one = out[id];
        auto common = file.Fields(id, kTolerance);
        for (const char* kind : kKinds) {
            common = common ? common : file.Fields(id, kind);
        }
        if (common && common->size() > 3) {
            SetName(file, id, Quoted(WithMark(static_cast<std::size_t>(id), {})));
            one.allAround = file.Fields(NumberIn((*common)[3]).value_or(0), kAllAround).has_value();
        }
        const auto each = file.Fields(id, kEach);
        if (const auto length = each && !each->empty() ? LengthOf(file, each->front()) : std::nullopt) {
            one.each = StepUnitArea{*length, 0.0, false};
            if (const auto area = file.Fields(id, kEachArea); area && area->size() == 2) {
                one.each->circle = area->front() == ".CIRCULAR.";
                one.each->width = one.each->circle ? 0.0 : LengthOf(file, area->back()).value_or(*length);
            }
        }
        const auto uneven = file.Fields(id, kUneven);
        if (uneven && !uneven->empty()) {
            one.outside = LengthOf(file, uneven->front());
        }
        if (one.each || one.outside) {
            Simplify(file, id);
        }
    }
    for (const int id : file.All("GEOMETRIC_TOLERANCE_RELATIONSHIP")) {
        const auto fields = file.Fields(id, "GEOMETRIC_TOLERANCE_RELATIONSHIP");
        if (fields && fields->size() == 4 && (fields->front() == Quoted(kComposite) || fields->front() == Quoted(kPrecedence))) {
            const auto lower = out.find(NumberIn((*fields)[3]).value_or(0));
            if (lower != out.end()) {
                lower->second.upper = NumberIn((*fields)[2]).value_or(0);
                lower->second.hasOwnSign = fields->front() == Quoted(kPrecedence);
            }
        }
    }
    NameLoneDatums(file, out);
    DivideFits(file);
    return out;
}

} // namespace spark3d::io
