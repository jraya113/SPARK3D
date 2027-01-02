#include "spark3d/mbd/qif_file.hpp"

#include "math.hpp"
#include "spark3d/mbd/checks.hpp"
#include "spark3d/mbd/hole_callout.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <map>
#include <random>
#include <set>
#include <sstream>

namespace spark3d::mbd {

namespace {

using What = drawing::Characteristic;
using Shape = Feature::Shape;

std::string Escaped(const std::string& text) {
    std::string out;
    for (const char c : text) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += static_cast<unsigned char>(c) < 0x20 ? ' ' : c; break;
        }
    }
    return out;
}

/// Always with a point, without digits that mean nothing
std::string Number(double value) {
    std::array<char, 64> text{};
    const auto end = std::to_chars(text.data(), text.data() + text.size(), std::round(value * 1.0e9) / 1.0e9 + 0.0, std::chars_format::fixed).ptr;
    return {text.data(), end};
}

std::string Numbers(const Vec3& v) { return Number(v.x) + " " + Number(v.y) + " " + Number(v.z); }

std::string Tag(const std::string& name, const std::string& content) { return "<" + name + ">" + content + "</" + name + ">\n"; }
std::string TextTag(const std::string& name, const std::string& text) { return text.empty() ? std::string() : Tag(name, Escaped(text)); }
std::string Tag(const std::string& name, int id, const std::string& content) { return "<" + name + " id=\"" + std::to_string(id) + "\">\n" + content + "</" + name + ">\n"; }
/// A list with its length. Nothing when it is empty.
std::string List(const std::string& name, const std::vector<std::string>& items) {
    std::string out = "<" + name + " n=\"" + std::to_string(items.size()) + "\">\n";
    for (const auto& item : items) {
        out += item;
    }
    return items.empty() ? std::string() : out + "</" + name + ">\n";
}

/// A random one, as RFC 9562 says
std::string NewUuid() {
    std::random_device random;
    std::uniform_int_distribution<int> digit(0, 15);
    std::string out = "xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx";
    for (char& c : out) {
        if (c == 'x' || c == 'y') {
            c = "0123456789abcdef"[c == 'x' ? digit(random) : 8 + digit(random) % 4];
        }
    }
    return out;
}

const char* ModifierIn(const std::string& text) {
    return text.find("(M)") != std::string::npos ? "MAXIMUM" : text.find("(L)") != std::string::npos ? "LEAST"
                                                                                                     : "NONE";
}

/// What QIF calls a tolerance
const char* KindOf(What what) {
    switch (what) {
    case What::Straightness: return "Straightness";
    case What::Flatness: return "Flatness";
    case What::Roundness: return "Circularity";
    case What::Cylindricity: return "Cylindricity";
    case What::LineProfile: return "LineProfile";
    case What::SurfaceProfile: return "SurfaceProfile";
    case What::Angularity: return "Angularity";
    case What::Perpendicularity: return "Perpendicularity";
    case What::Parallelism: return "Parallelism";
    case What::Position: return "Position";
    case What::Concentricity: return "Concentricity";
    case What::Symmetry: return "Symmetry";
    case What::Runout: return "CircularRunout";
    case What::TotalRunout: return "TotalRunout";
    }
    return "Position";
}

class QifWriter {
public:
    QifWriter(const std::vector<Characteristic>& characteristics, const AnnotationSet& set, const PartFeatures& part)
        : characteristics_(characteristics), set_(set), part_(part) {}

    std::string Run(const ProductData& product, const std::string& title) {
        for (const auto& item : set_.items) { // Also the hidden ones, because tolerances that are shown can name them
            const auto* sign = std::get_if<drawing::Sign>(&item.content);
            const auto* datum = sign ? std::get_if<drawing::Datum>(sign) : nullptr;
            if (datum && !item.on.empty() && !datums_.contains(datum->letter)) {
                AddDatum(datum->letter, FeatureOf(item.on.front()));
            }
        }
        for (const auto& one : characteristics_) {
            Add(one);
        }
        return Document(product, title);
    }

private:
    int NewId() { return ++last_; }

    void AddDatum(const std::string& letter, int feature) {
        const int id = NewId();
        datums_[letter] = id;
        std::string content = Tag("DatumLabel", Escaped(letter));
        content += feature > 0 ? List("FeatureNominalIds", {Tag("Id", std::to_string(feature))}) : std::string();
        datumList_.push_back(Tag("DatumDefinition", id, content));
    }

    /// The ID of the nominal feature of a face, or 0 for one that is neither flat nor a cylinder
    int FeatureOf(const Reference& on) {
        const auto* feature = part_.Find(on);
        if (!feature || (feature->shape != Shape::Plane && feature->shape != Shape::Cylinder)) {
            return 0;
        }
        const auto [known, isNew] = features_.try_emplace(on, 0);
        if (!isNew) {
            return known->second;
        }
        const bool isFlat = feature->shape == Shape::Plane;
        const std::string kind = isFlat ? "Plane" : "Cylinder";
        const int definition = NewId();
        definitions_.push_back(Tag(kind + "FeatureDefinition", definition,
                                   isFlat ? std::string()
                                          : Tag("InternalExternal", feature->inside ? "INTERNAL" : "EXTERNAL") + Tag("Diameter", Number(2.0 * feature->radius))));
        const int nominal = NewId();
        nominals_.push_back(Tag(kind + "FeatureNominal", nominal,
                                Tag("FeatureDefinitionId", std::to_string(definition)) +
                                    (isFlat ? Tag("Location", Numbers(feature->middle)) + Tag("Normal", Numbers(feature->direction))
                                            : Tag("Axis", Tag("AxisPoint", Numbers(feature->point)) + Tag("Direction", Numbers(feature->direction))))));
        const int item = NewId();
        items_.push_back(Tag(kind + "FeatureItem", item,
                             Tag("FeatureNominalId", std::to_string(nominal)) + Tag("FeatureName", kind + " " + std::to_string(features_.size())) +
                                 Tag("DeterminationMode", Tag("Checked", Tag("CheckDetails", "<Measured/>")))));
        itemOf_[nominal] = item;
        known->second = nominal;
        return nominal;
    }

    /// The datums of a tolerance, each list of them once. 0 without any, or when one is not on the model
    int FrameOf(const std::vector<std::string>& names) {
        constexpr std::array<const char*, 3> kPlaces{"PRIMARY", "SECONDARY", "TERTIARY"};
        std::vector<std::string> out;
        for (std::size_t i = 0; i < std::min(names.size(), kPlaces.size()); ++i) {
            std::vector<std::string> together;
            std::istringstream letters(names[i].substr(0, names[i].find('(')));
            for (std::string letter; std::getline(letters, letter, '-');) { // A-B is one datum of two faces.
                const auto known = datums_.find(DatumLetter(letter));
                if (known == datums_.end()) {
                    return 0;
                }
                together.push_back(Tag("SimpleDatum", Tag("DatumDefinitionId", std::to_string(known->second)) + Tag("MaterialModifier", ModifierIn(names[i])) +
                                                          Tag("ReferencedComponent", "ACTUAL")));
            }
            for (std::size_t k = 0; together.size() > 1 && k < together.size(); ++k) {
                together[k] = Tag("Datum", together[k] + Tag("SequenceNumber", std::to_string(k + 1)));
            }
            if (together.empty()) {
                return 0;
            }
            out.push_back(Tag("Datum", (together.size() == 1 ? together.front() : List("CompoundDatum", together)) + Tag("Precedence", Tag("PrecedenceEnum", kPlaces[i]))));
        }
        const auto text = List("Datums", out);
        if (text.empty()) {
            return 0;
        }
        const auto [known, isNew] = frames_.try_emplace(text, 0);
        if (isNew) {
            known->second = NewId();
            frameList_.push_back(Tag("DatumReferenceFrame", known->second, text));
        }
        return known->second;
    }

    static std::string Limits(const Characteristic& one) {
        if (!one.nominal || !one.lowest || !one.highest) {
            return Tag("NonTolerance", "MEASURED");
        }
        return Tag("Tolerance", Tag("MaxValue", Number(*one.highest - *one.nominal)) + Tag("MinValue", Number(*one.lowest - *one.nominal)) + Tag("DefinedAsLimit", "false"));
    }

    /// What a tolerance says, in the order that the schema wants
    std::string ToleranceContent(const Characteristic& one) {
        const auto& tolerance = *one.tolerance;
        const auto what = tolerance.characteristic;
        const int frame = FrameOf(tolerance.datums);
        const std::string value = Tag("ToleranceValue", Number(*one.highest));
        const std::string datums = frame > 0 ? Tag("DatumReferenceFrameId", std::to_string(frame)) : std::string();
        const std::string material = Tag("MaterialCondition", ModifierIn(tolerance.value));
        switch (what) {
        case What::Roundness:
        case What::Cylindricity: return value;
        case What::Flatness: return value + material;
        case What::Straightness: return value + material + Tag("ZoneShape", tolerance.diameter ? "<DiametricalZone/>" : "<NonDiametricalZone/>");
        case What::LineProfile:
        case What::SurfaceProfile:
            return value + datums +
                   (tolerance.reach == drawing::ToleranceReach::Feature
                        ? std::string()
                        : Tag("Extent", Tag("ExtentEnum", tolerance.reach == drawing::ToleranceReach::AllOver ? "ALL_OVER" : "ALL_AROUND")));
        case What::Angularity:
        case What::Perpendicularity:
        case What::Parallelism: return value + datums + material + Tag("ZoneShape", tolerance.diameter ? "<DiametricalZone/>" : "<PlanarZone/>");
        case What::Position: return value + datums + material + Tag("ZoneShape", tolerance.diameter ? "<DiametricalZone/>" : "<NonDiametricalZone/>");
        case What::Concentricity: return value + datums + Tag("ZoneShape", tolerance.diameter ? "<DiametricalZone/>" : "<NonDiametricalZone/>");
        case What::Symmetry:
        case What::Runout:
        case What::TotalRunout: break;
        }
        return value + datums;
    }

    /// Of a texture such as "Ra 3.2", in mm
    std::optional<double> RoughnessOf(const Annotation& item) const {
        const auto* sign = std::get_if<drawing::Sign>(&item.content);
        const auto* texture = sign ? std::get_if<drawing::SurfaceTexture>(sign) : nullptr;
        if (!texture || !texture->value.starts_with("Ra")) {
            return std::nullopt;
        }
        const auto value = ToleranceValue(texture->value.substr(2));
        return value ? std::optional(*value * (part_.Unit() > 1.0 ? 25.4e-6 : 1.0e-3)) : std::nullopt;
    }

    void Add(const Characteristic& one) {
        const auto* item = set_.Find(one.annotation);
        if (!item) {
            return;
        }
        std::string kind;
        std::string content;
        std::string target;
        if (one.tolerance && one.highest) {
            kind = KindOf(one.tolerance->characteristic);
            content = ToleranceContent(one);
            if (one.tolerance->characteristic == What::LineProfile) { // It is for lines in the plane of the annotation.
                target = Tag("Vector", Numbers(math::Cross(item->frame.right, item->frame.up)));
            }
        } else if (one.size && one.nominal) {
            const bool hasTwo = item->on.size() > 1;
            kind = *one.size == SizeKind::Diameter ? "Diameter" : *one.size == SizeKind::Radius ? "Radius"
                                                              : *one.size == SizeKind::Angle    ? (hasTwo ? "AngleBetween" : "Angle")
                                                              : hasTwo                          ? "DistanceBetween"
                                                                                                : "Length";
            content = Limits(one);
            target = Tag("TargetValue", Number(*one.nominal)) + (kind.ends_with("Between") ? Tag("AnalysisMode", "THREEDIMENSIONAL") : std::string());
        } else if (const auto roughness = RoughnessOf(*item)) {
            kind = "SurfaceTexture";
            content = Tag("RoughnessAverage", Number(*roughness));
        } else {
            kind = "UserDefinedAttribute";
            content = Tag("WhatToMeasure", Escaped(one.kind + ": " + one.requirement));
        }
        const int definition = NewId();
        characteristicDefinitions_.push_back(Tag(kind + "CharacteristicDefinition", definition, TextTag("Description", one.requirement) + content));
        const int nominal = NewId();
        characteristicNominals_.push_back(
            Tag(kind + "CharacteristicNominal", nominal, Tag("CharacteristicDefinitionId", std::to_string(definition)) + target));
        AddPlaces(one, OnEqualHoles(*item, part_), kind, nominal);
    }

    /// One to measure for each hole or face
    void AddPlaces(const Characteristic& one, const Annotation& item, const std::string& kind, int nominal) {
        for (int i = 0; i < one.places; ++i) {
            std::vector<std::string> on;
            const auto add = [&](const Reference& reference) {
                if (const int feature = FeatureOf(reference); feature > 0) {
                    on.push_back(Tag("Id", std::to_string(itemOf_.at(feature))));
                }
            };
            if (!one.on.empty()) {
                if (static_cast<std::size_t>(i) < one.on.size()) {
                    add(one.on[static_cast<std::size_t>(i)]);
                }
            } else if (i == 0) {
                std::for_each(item.on.begin(), item.on.end(), add);
            } else if (static_cast<std::size_t>(i) <= item.also.size()) {
                add(item.also[static_cast<std::size_t>(i) - 1]);
            }
            const auto name = one.places > 1 ? one.number + " (" + std::to_string(i + 1) + ")" : one.number;
            characteristicItems_.push_back(Tag(kind + "CharacteristicItem", NewId(),
                                               TextTag("Name", name) + (one.number.empty() ? std::string() : Tag("CharacteristicDesignator", Tag("Designator", one.number))) +
                                                   List("FeatureItemIds", on) + Tag("CharacteristicNominalId", std::to_string(nominal))));
        }
    }

    std::string Document(const ProductData& product, const std::string& title) {
        std::string about;
        std::string number;
        std::string revision;
        for (const auto& [name, text] : product) {
            about += (about.empty() ? "" : "; ") + name + ": " + text;
            number = name == "Part Number" ? text : number;
            revision = name == "Revision" ? text : revision;
        }
        const int partId = NewId();
        const int standardId = NewId();
        const bool isAsme = set_.standard == drawing::DimensionStandard::Asme;
        const std::string standard = Tag("Standard", standardId, Tag("Organization", Tag("StandardsOrganizationEnum", isAsme ? "ASME" : "ISO")) + Tag("Designator", isAsme ? "Y14.5" : "8015") + Tag("Year", isAsme ? "2018" : "2011"));
        const auto some = [](const std::string& name, const std::string& content) { return content.empty() ? content : Tag(name, content); };
        const std::string unit = Tag("PrimaryUnits", Tag("AngularUnit", Tag("SIUnitName", "radian") + Tag("UnitName", "degree") +
                                                                            Tag("UnitConversion", Tag("Factor", "0.017453292519943295"))) +
                                                         Tag("LinearUnit", Tag("SIUnitName", "meter") + Tag("UnitName", "mm") + Tag("UnitConversion", Tag("Factor", "0.001"))));
        return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               "<QIFDocument xmlns=\"http://qifstandards.org/xsd/qif3\" xmlns:xsi=\"http://www.w3.org/2001/XMLSchema-instance\" "
               "xsi:schemaLocation=\"http://qifstandards.org/xsd/qif3 ../QIFApplications/QIFDocument.xsd\" versionQIF=\"3.0.0\" idMax=\"" +
               std::to_string(last_) + "\">\n" + Tag("QPId", NewUuid()) +
               Tag("Header", Tag("Application", Tag("Name", "Spark Designer")) + TextTag("Description", about)) +
               List("StandardsDefinitions", {standard}) + Tag("FileUnits", unit) +
               List("DatumDefinitions", datumList_) + List("DatumReferenceFrames", frameList_) +
               Tag("Product", List("PartSet", {Tag("Part", partId, Tag("Header", Tag("Name", Escaped(title))) + TextTag("ModelNumber", number) + TextTag("Version", revision))})) +
               some("Features", List("FeatureDefinitions", definitions_) + List("FeatureNominals", nominals_) + List("FeatureItems", items_)) +
               some("Characteristics", (characteristicDefinitions_.empty() ? std::string() : Tag("FormalStandardId", std::to_string(standardId))) +
                                           List("CharacteristicDefinitions", characteristicDefinitions_) + List("CharacteristicNominals", characteristicNominals_) +
                                           List("CharacteristicItems", characteristicItems_)) +
               "</QIFDocument>\n";
    }

    const std::vector<Characteristic>& characteristics_;
    const AnnotationSet& set_;
    const PartFeatures& part_;
    int last_ = 0;
    std::map<std::string, int> datums_; // By their letters
    std::map<std::string, int> frames_; // By their contents
    std::map<Reference, int> features_;
    std::map<int, int> itemOf_; // By the nominal feature
    std::vector<std::string> datumList_, frameList_, definitions_, nominals_, items_, characteristicDefinitions_, characteristicNominals_, characteristicItems_;
};

} // namespace

std::string QifText(const std::vector<Characteristic>& characteristics, const AnnotationSet& set, const PartFeatures& part, const ProductData& product, const std::string& title) {
    return QifWriter(characteristics, set, part).Run(product, title);
}

} // namespace spark3d::mbd
