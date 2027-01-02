#include "spark3d/mbd/annotation_rules.hpp"

// The rules that the program brings along. A company starts from them and changes what it does differently.
namespace spark3d::mbd {

namespace {

using For = RuleTarget;
using Writes = RuleWrites;

/// Flatness, squareness and parallelism by the length of the face, from the class K of ISO 2768-2. Its parallelism is
/// that of the flatness here.
void AddForms(std::vector<AnnotationRule>& out) {
    for (const auto& [target, writes] : {std::pair{For::FirstDatum, Writes::Form}, std::pair{For::OppositeFace, Writes::Direction}}) {
        out.push_back({target, 0.0, 10.0, writes, "0.05"});
        out.push_back({target, 10.0, 30.0, writes, "0.1"});
        out.push_back({target, 30.0, 100.0, writes, "0.2"});
        out.push_back({target, 100.0, 300.0, writes, "0.4"});
        out.push_back({target, 300.0, 1000.0, writes, "0.6"});
        out.push_back({target, 1000.0, 0.0, writes, "0.8"});
    }
    out.push_back({For::OtherDatums, 0.0, 100.0, Writes::Direction, "0.4"});
    out.push_back({For::OtherDatums, 100.0, 300.0, Writes::Direction, "0.6"});
    out.push_back({For::OtherDatums, 300.0, 1000.0, Writes::Direction, "0.8"});
    out.push_back({For::OtherDatums, 1000.0, 0.0, Writes::Direction, "1"});
}

void AddRest(std::vector<AnnotationRule>& out) {
    out.push_back({For::ThreadedHoles, 0.0, 0.0, Writes::HoleCallout, ""});
    out.push_back({For::ThreadedHoles, 0.0, 0.0, Writes::Position, "0.2"});
    out.push_back({For::Holes, 0.0, 0.0, Writes::HoleCallout, ""});
    out.push_back({For::ScrewHoles, 0.0, 0.0, Writes::Position, kByScrew});
    out.push_back({For::Holes, 0.0, 0.0, Writes::Position, "0.2"});
    out.push_back({For::Shafts, 0.0, 0.0, Writes::Size, ""});
    out.push_back({For::Shafts, 0.0, 0.0, Writes::Runout, "0.2"});
    out.push_back({For::OuterSizes, 0.0, 0.0, Writes::Size, ""});
}

RuleSet AsmeSet() {
    RuleSet out;
    out.name = "ASME, general machining";
    out.about = "To start from. Positions of screw holes by the play of the screw, as ASME Y14.5 has it. The other values are usual practice, in millimeters.";
    out.standard = drawing::DimensionStandard::Asme;
    out.general = GeneralTolerance::ByDecimals;
    out.byDecimals = {{0.5, 0.25, 0.1, 0.05}, 0.5};
    out.notes = "REMOVE ALL BURRS AND SHARP EDGES";
    out.rules = {{For::ScrewHoles, 0.0, 10.0, Writes::HoleCallout, "+0.2/0"}, {For::ScrewHoles, 10.0, 0.0, Writes::HoleCallout, "+0.3/0"}};
    AddRest(out.rules);
    AddForms(out.rules);
    return out;
}

RuleSet IsoSet() {
    RuleSet out;
    out.name = "ISO, general machining";
    out.about = "To start from. General tolerance ISO 2768-m, form and direction by the class K of ISO 2768-2, and screw holes H13 by ISO 273.";
    out.standard = drawing::DimensionStandard::Iso;
    out.general = GeneralTolerance::Medium;
    out.notes = "Deburr all edges";
    out.rules = {{For::ScrewHoles, 0.0, 0.0, Writes::HoleCallout, "H13"}};
    AddRest(out.rules);
    AddForms(out.rules);
    return out;
}

} // namespace

const std::vector<RuleSet>& BuiltInRules() {
    static const std::vector<RuleSet> sets{AsmeSet(), IsoSet()};
    return sets;
}

} // namespace spark3d::mbd
