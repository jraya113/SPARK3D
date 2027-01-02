// The rules by which a company annotates its parts.
#include "spark3d/document/document_session.hpp"
#include "spark3d/mbd/annotation_rules.hpp"
#include "spark3d/mbd/checks.hpp"
#include "spark3d/mbd/hole_callout.hpp"
#include "spark3d/mbd/rule_table.hpp"
#include "spark3d/document/table_file.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <map>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

using namespace spark3d;
using namespace spark3d::mbd;
using document::FeatureNode;
using document::FeatureType;
using drawing::Characteristic;
using Shape = Feature::Shape;

TEST(AnnotationRules, BuiltInSetsAreRightAndComeBackFromTheirText) {
    ASSERT_EQ(BuiltInRules().size(), 2U);
    for (const auto& set : BuiltInRules()) {
        EXPECT_FALSE(set.about.empty());
        for (const auto& rule : set.rules) {
            EXPECT_EQ(ProblemOf(rule), "") << set.name << ": " << Describe(rule, set.isInch);
        }
        const auto read = ParseRules(Serialize(set));
        ASSERT_TRUE(read) << read.error;
        EXPECT_EQ(read.value, set);
    }
}

TEST(AnnotationRules, ComeBackFromATable) {
    auto sets = BuiltInRules();
    auto inches = sets[0];
    inches.name = "Inches";
    inches.isInch = true;
    inches.byDecimals = {{0.03 * 25.4, 0.02 * 25.4, 0.01 * 25.4, 0.005 * 25.4}, 0.5};
    inches.notes = "ONE\nTWO";
    inches.rules.push_back({RuleTarget::Holes, 0.1875, 0.5, RuleWrites::Size, "\u00b10.005"});
    sets.push_back(inches);
    for (const auto& set : sets) {
        const auto read = RulesFromTable(RuleTable(set));
        ASSERT_TRUE(read) << read.error;
        EXPECT_EQ(read.value.rules, set.rules);
        EXPECT_EQ(read.value.name, set.name);
        EXPECT_EQ(read.value.about, set.about);
        EXPECT_EQ(read.value.notes, set.notes);
        EXPECT_EQ(read.value.general, set.general);
        EXPECT_EQ(read.value.standard, set.standard);
        EXPECT_EQ(read.value.isInch, set.isInch);
        EXPECT_NEAR(read.value.byDecimals.lengths[3], set.byDecimals.lengths[3], 1.0e-9);
        EXPECT_EQ(read.value.byDecimals.angle, set.byDecimals.angle);
        for (const char* ending : {".xlsx", ".csv"}) {
            if (std::string(ending) == ".xlsx" && !document::CanWriteExcel()) {
                continue;
            }
            const auto file = std::filesystem::temp_directory_path() / ("spark3d-rules" + std::string(ending));
            const auto written = document::WriteTable(RuleTable(set), file, "Annotation Rules", {kRuleValueColumn});
            ASSERT_TRUE(written) << written.error;
            const auto rows = document::ReadTable(file, "Annotation Rules");
            std::filesystem::remove(file);
            ASSERT_TRUE(rows) << rows.error;
            const auto again = RulesFromTable(rows.value);
            ASSERT_TRUE(again) << ending << again.error;
            EXPECT_EQ(again.value, read.value) << ending;
        }
    }
}

TEST(AnnotationRules, TablesNameTheRowOfAMistake) {
    const auto table = RuleTable(BuiltInRules()[1]);
    const auto first = static_cast<std::size_t>(std::find_if(table.begin(), table.end(), [](const auto& row) { return !row.empty() && row[0] == "For"; }) - table.begin()) + 1;
    const auto errorWith = [&](std::size_t row, std::size_t column, const std::string& text) {
        auto rows = table;
        rows[row].resize(5);
        rows[row][column] = text;
        return RulesFromTable(rows).error;
    };
    const auto place = "Row " + std::to_string(first + 1) + ":";
    EXPECT_TRUE(errorWith(first, 0, "Corners").starts_with(place)) << errorWith(first, 0, "Corners");
    EXPECT_TRUE(errorWith(first, 1, "about 3").starts_with(place));
    EXPECT_TRUE(errorWith(first, 1, "-3").starts_with(place));
    EXPECT_TRUE(errorWith(first, 3, "Runout").starts_with(place));
    EXPECT_TRUE(errorWith(first, 4, "much").starts_with(place));
    EXPECT_TRUE(errorWith(2, 1, "ft").starts_with("Row 3:"));
    EXPECT_NE(errorWith(0, 0, "Name"), "");
    EXPECT_NE(errorWith(first - 1, 0, "Rules"), "") << "Without the headings";
    EXPECT_FALSE(RulesFromTable({}));
    // What people type
    auto rows = table;
    rows.resize(first);
    rows.push_back({" holes FOR screws ", "3,5", "", "hole callout", "H13"});
    rows.emplace_back();
    const auto read = RulesFromTable(rows);
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.rules, (std::vector<AnnotationRule>{{RuleTarget::ScrewHoles, 3.5, 0.0, RuleWrites::HoleCallout, "H13"}}));
}

TEST(AnnotationRules, ADocumentKnowsWhenItsRulesHaveChanged) {
    auto rules = BuiltInRules()[0];
    AnnotationSet set;
    EXPECT_FALSE(IsOutOfDate(set, rules));
    ApplySettings(set, rules);
    const auto read = Parse(Serialize(set));
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.rulesVersion, VersionOf(rules));
    rules.about = "Other words";
    EXPECT_FALSE(IsOutOfDate(read.value, rules));
    rules.rules[0].value = "+0.1/0";
    EXPECT_TRUE(IsOutOfDate(read.value, rules));
    rules.name = "Others";
    EXPECT_FALSE(IsOutOfDate(read.value, rules));
    auto older = read.value; // From before there was a version
    older.rulesVersion.clear();
    EXPECT_FALSE(IsOutOfDate(older, rules));
}

TEST(AnnotationRules, ValuesOfSizes) {
    const auto two = SizeFromRule("+0.2/0", 1.0);
    ASSERT_TRUE(two);
    EXPECT_EQ(two->tolerance, SizeTolerance::Deviation);
    EXPECT_DOUBLE_EQ(two->upper, 0.2);
    EXPECT_DOUBLE_EQ(two->lower, 0.0);
    const auto turned = SizeFromRule(" -0,1 / 0,3 ", 1.0);
    ASSERT_TRUE(turned);
    EXPECT_DOUBLE_EQ(turned->upper, 0.3);
    EXPECT_DOUBLE_EQ(turned->lower, -0.1);
    for (const char* text : {"\u00b10.005", "+-0.005", "+/-0.005", "+/- 0.005"}) {
        const auto both = SizeFromRule(text, 25.4);
        ASSERT_TRUE(both) << text;
        EXPECT_EQ(both->tolerance, SizeTolerance::Symmetric);
        EXPECT_NEAR(both->upper, 0.127, 1.0e-12);
    }
    EXPECT_EQ(SizeFromRule("H7", 1.0)->fit, "H7");
    EXPECT_EQ(SizeFromRule("exact", 1.0)->tolerance, SizeTolerance::Exact);
    EXPECT_EQ(SizeFromRule("", 1.0)->tolerance, Size{}.tolerance);
    for (const char* bad : {"0.1", "H", "H7/g6", "+0.1/", "0/0", "+-0", "+--1", "nan/1", "about 1"}) {
        EXPECT_FALSE(SizeFromRule(bad, 1.0)) << bad;
    }
}

TEST(AnnotationRules, ProblemsAreNamed) {
    using For = RuleTarget;
    using Writes = RuleWrites;
    EXPECT_NE(ProblemOf({For::Holes, 10.0, 5.0, Writes::HoleCallout, ""}), "");
    EXPECT_NE(ProblemOf({For::Holes, std::nan(""), 0.0, Writes::HoleCallout, ""}), "");
    EXPECT_NE(ProblemOf({For::Shafts, 0.0, 0.0, Writes::Position, "0.1"}), "");
    EXPECT_NE(ProblemOf({For::Holes, 0.0, 0.0, Writes::Position, ""}), "");
    EXPECT_NE(ProblemOf({For::Holes, 0.0, 0.0, Writes::Position, "-0.1"}), "");
    EXPECT_NE(ProblemOf({For::FirstDatum, 0.0, 0.0, Writes::Form, kByScrew}), "") << "only a position knows the screw";
    EXPECT_NE(ProblemOf({For::FirstDatum, 0.0, 0.0, Writes::Texture, " "}), "");
    EXPECT_EQ(ProblemOf({For::Holes, 3.0, 10.0, Writes::Position, "0.3(M)"}), "");
    EXPECT_EQ(Describe({For::Holes, 3.0, 10.0, Writes::Position, "0.3"}, false), "holes, more than 3 and up to 10 mm");
}

TEST(AnnotationRules, DamagedFilesAreRefused) {
    const auto good = Serialize(BuiltInRules()[0]);
    const auto with = [&](const std::string& from, const std::string& to) {
        auto text = good;
        const auto at = text.find(from);
        EXPECT_NE(at, std::string::npos) << from;
        return at == std::string::npos ? text : text.replace(at, from.size(), to);
    };
    EXPECT_TRUE(ParseRules(good));
    EXPECT_FALSE(ParseRules(""));
    EXPECT_FALSE(ParseRules("[]"));
    EXPECT_FALSE(ParseRules(with("\"annotationRules\": 1", "\"annotationRules\": 2")));
    EXPECT_FALSE(ParseRules(with("\"screwHoles\"", "\"moon\"")));
    EXPECT_FALSE(ParseRules(with("\"+0.2/0\"", "\"much\"")));
    EXPECT_FALSE(ParseRules(with("\"mm\"", "\"km\"")));
}

TEST(AnnotationRules, SettingsKeepTheNotesThatAreThere) {
    AnnotationSet set;
    set.notes = "Paint it blue";
    ApplySettings(set, BuiltInRules()[1]);
    ApplySettings(set, BuiltInRules()[1]);
    EXPECT_EQ(set.standard, drawing::DimensionStandard::Iso);
    EXPECT_EQ(set.general, GeneralTolerance::Medium);
    EXPECT_EQ(set.notes, "Paint it blue\nDeburr all edges");
    const auto read = Parse(Serialize(set));
    ASSERT_TRUE(read) << read.error;
    EXPECT_EQ(read.value.rules, BuiltInRules()[1].name);
}

/// A plate of 80 x 50 x 12.
class RulesOnAPlate : public ::testing::Test {
protected:
    RulesOnAPlate() {
        FeatureNode plate;
        plate.type = FeatureType::Box;
        plate.parameters = {{"dx", 80.0}, {"dy", 50.0}, {"dz", 12.0}};
        const auto made = session.AddFeature(plate);
        EXPECT_TRUE(made.ok) << made.error;
        body = made.affectedBodyIds.at(0);
        const PartFeatures part(session);
        for (const auto& face : part.Faces()) {
            if (part.Find(face)->direction.z > 0.99) {
                top = face.item;
            }
        }
    }

    void Drill(double x, double y, std::map<std::string, double> values) {
        FeatureNode hole;
        hole.type = FeatureType::Hole;
        hole.targetBodyId = body;
        hole.targetFaceId = top;
        hole.parameters = std::move(values);
        hole.parameters["offsetU"] = 25.0 - y; // From the middle of the face
        hole.parameters["offsetV"] = x - 40.0;
        const auto made = session.AddFeature(hole);
        EXPECT_TRUE(made.ok) << made.error;
    }

    std::vector<Advice> Run(const RuleSet& rules) { return AnnotateByRules(set, PartFeatures(session), body, rules, {}); }
    std::vector<Advice> Update(const RuleSet& rules) { return UpdateByRules(set, PartFeatures(session), body, rules, {}); }
    void Take(const std::vector<Advice>& all) {
        for (const auto& each : all) {
            Apply(set, each);
        }
    }
    static std::vector<const Size*> Sizes(const std::vector<Advice>& all, SizeKind kind) {
        std::vector<const Size*> out;
        for (const auto& each : all) {
            const auto* size = std::get_if<Size>(&each.item.content);
            if (size && size->kind == kind) {
                out.push_back(size);
            }
        }
        return out;
    }
    static std::vector<std::string> Tolerances(const std::vector<Advice>& all, Characteristic what) {
        std::vector<std::string> out;
        for (const auto& each : all) {
            const auto* sign = std::get_if<drawing::Sign>(&each.item.content);
            const auto* tolerance = sign ? std::get_if<drawing::GeometricTolerance>(sign) : nullptr;
            if (tolerance && tolerance->characteristic == what) {
                out.push_back(tolerance->value);
            }
        }
        return out;
    }

    document::DocumentSession session;
    std::string body;
    std::string top;
    AnnotationSet set;
};

TEST_F(RulesOnAPlate, IsoSetWritesEverythingOnceAndLeavesNoError) {
    Drill(10, 10, {{"diameter", 6.6}, {"throughAll", 1.0}});
    Drill(70, 10, {{"diameter", 6.6}, {"throughAll", 1.0}});
    Drill(40, 25, {{"diameter", 20.0}, {"throughAll", 1.0}});
    const auto& rules = BuiltInRules()[1];
    ApplySettings(set, rules);
    const auto all = Run(rules);
    const auto holes = Sizes(all, SizeKind::Diameter);
    ASSERT_EQ(holes.size(), 2U) << "One for both equal holes";
    const bool isFirstLarge = holes[0]->tolerance != SizeTolerance::Fit;
    EXPECT_EQ(holes[isFirstLarge ? 1 : 0]->fit, "H13");
    EXPECT_TRUE(holes[0]->wholeHole && holes[1]->wholeHole);
    EXPECT_EQ(Sizes(all, SizeKind::Distance).size(), 3U) << "Length, width and height";
    auto positions = Tolerances(all, Characteristic::Position);
    std::sort(positions.begin(), positions.end());
    EXPECT_EQ(positions, (std::vector<std::string>{"0.2", "0.6(M)"}));
    EXPECT_EQ(Tolerances(all, Characteristic::Flatness), std::vector<std::string>{"0.2"});
    EXPECT_EQ(Tolerances(all, Characteristic::Perpendicularity), (std::vector<std::string>{"0.4", "0.4"}));
    EXPECT_EQ(Tolerances(all, Characteristic::Parallelism), std::vector<std::string>{"0.2"});
    const auto pair = std::find_if(all.begin(), all.end(), [](const Advice& each) { return !each.item.also.empty(); });
    ASSERT_NE(pair, all.end());
    EXPECT_EQ(pair->item.also.size(), 1U);
    EXPECT_NE(pair->reason.find("Rule 1, for holes for screws"), std::string::npos) << pair->reason;

    Take(all);
    const PartFeatures part(session);
    for (const auto& finding : Check(set, part)) {
        EXPECT_NE(finding.level, Finding::Level::Error) << finding.text;
    }
    const auto shown = Shown(set, part);
    for (std::size_t i = 0; i < shown.size(); ++i) {
        for (std::size_t k = i + 1; k < shown.size(); ++k) {
            const double apart = std::hypot(shown[i].at.x - shown[k].at.x, shown[i].at.y - shown[k].at.y, shown[i].at.z - shown[k].at.z);
            EXPECT_GT(apart, 2.0 * set.textHeight) << i << " lies on " << k;
        }
    }
    EXPECT_TRUE(Run(rules).empty()) << "A second time there is nothing left to write";
    EXPECT_TRUE(AnnotateByRules({}, part, "no such body", rules, {}).empty());
}

TEST_F(RulesOnAPlate, FirstRuleThatFitsCountsAndRangesEndAtTheirUpperSize) {
    Drill(10, 10, {{"diameter", 5.0}, {"throughAll", 1.0}});
    Drill(30, 10, {{"diameter", 8.0}, {"throughAll", 1.0}});
    Drill(50, 10, {{"diameter", 8.5}, {"throughAll", 1.0}});
    RuleSet rules;
    rules.rules = {{RuleTarget::Holes, 5.0, 8.0, RuleWrites::Size, "H7"}, {RuleTarget::Holes, 0.0, 8.0, RuleWrites::HoleCallout, "+0.1/0"}, {RuleTarget::Holes, 0.0, 0.0, RuleWrites::Position, kByScrew}};
    const auto holes = Run(rules);
    std::map<std::string, int> found;
    for (const auto* size : Sizes(holes, SizeKind::Diameter)) {
        ++found[size->wholeHole ? "callout" : size->fit];
    }
    EXPECT_EQ(found, (std::map<std::string, int>{{"callout", 1}, {"H7", 1}})) << "None for 8.5";
    EXPECT_TRUE(Tolerances(holes, Characteristic::Position).empty()) << "None of these is a usual hole for a screw";
}

TEST_F(RulesOnAPlate, WhatIsWrittenStays) {
    Drill(10, 10, {{"diameter", 6.6}, {"throughAll", 1.0}});
    Drill(70, 10, {{"diameter", 6.6}, {"throughAll", 1.0}});
    RuleSet rules;
    rules.rules = {{RuleTarget::Holes, 0.0, 0.0, RuleWrites::HoleCallout, "H13"}};
    const auto first = Run(rules);
    ASSERT_EQ(first.size(), 1U) << "These rules need no datums";
    Annotation own = first[0].item;
    own.also.clear();
    std::get<Size>(own.content).fit = "H7";
    own.id = set.nextId++;
    set.items = {own};
    const auto rest = Run(rules);
    ASSERT_EQ(rest.size(), 1U) << "The other hole has no size yet";
    EXPECT_TRUE(rest[0].item.also.empty());
    EXPECT_FALSE(rest[0].item.on[0] == own.on[0]);
}

TEST_F(RulesOnAPlate, UpdateFollowsTheRules) {
    Drill(10, 10, {{"diameter", 6.6}, {"throughAll", 1.0}});
    Drill(70, 10, {{"diameter", 6.6}, {"throughAll", 1.0}});
    RuleSet rules;
    rules.rules = {{RuleTarget::Holes, 0.0, 0.0, RuleWrites::HoleCallout, "H13"}, {RuleTarget::FirstDatum, 0.0, 0.0, RuleWrites::Form, "0.2"}, {RuleTarget::Holes, 0.0, 0.0, RuleWrites::Texture, "Ra 3.2"}};
    Take(Update(rules));
    const auto size = std::find_if(set.items.begin(), set.items.end(), [](const auto& item) { return std::holds_alternative<Size>(item.content); });
    ASSERT_NE(size, set.items.end());
    const int id = size->id;
    size->number = 7;
    size->offset = {1.0, 2.0, 3.0};
    std::get<Size>(size->content).suffix = " REAMED";
    set = Parse(Serialize(set)).value;
    EXPECT_TRUE(Update(rules).empty()) << "Texts beside a size are no reason to change it";

    rules.rules[0].value = "H7";
    rules.rules.pop_back();
    const auto all = Update(rules);
    ASSERT_EQ(all.size(), 2U);
    EXPECT_EQ(all[0].kind, Advice::Kind::Change);
    EXPECT_NE(all[0].before.find("H13"), std::string::npos) << all[0].before;
    EXPECT_EQ(all[1].kind, Advice::Kind::Remove);
    Take(all);
    const auto* changed = set.Find(id);
    ASSERT_NE(changed, nullptr);
    EXPECT_EQ(std::get<Size>(changed->content).fit, "H7");
    EXPECT_EQ(std::get<Size>(changed->content).suffix, " REAMED");
    EXPECT_EQ(changed->number, 7);
    EXPECT_DOUBLE_EQ(changed->offset.y, 2.0);
    EXPECT_TRUE(Update(rules).empty());
}

TEST_F(RulesOnAPlate, UpdateFollowsThePart) {
    Drill(10, 10, {{"diameter", 6.6}, {"throughAll", 1.0}});
    Drill(70, 10, {{"diameter", 6.6}, {"throughAll", 1.0}});
    const auto& rules = BuiltInRules()[1];
    Take(Update(rules));
    const auto before = set;
    Drill(70, 40, {{"diameter", 6.6}, {"throughAll", 1.0}});
    Drill(40, 25, {{"diameter", 20.0}, {"throughAll", 1.0}});
    const auto all = Update(rules);
    std::map<Advice::Kind, int> kinds;
    for (const auto& each : all) {
        ++kinds[each.kind];
        EXPECT_FALSE(each.byHand);
    }
    EXPECT_EQ(kinds, (std::map<Advice::Kind, int>{{Advice::Kind::Add, 2}, {Advice::Kind::Change, 2}})) << "Size and position of the large hole, and of three holes instead of two";
    Take(all);
    EXPECT_TRUE(Update(rules).empty());
    for (const auto& item : before.items) {
        ASSERT_NE(set.Find(item.id), nullptr);
        EXPECT_EQ(set.Find(item.id)->on, item.on);
    }

    // Without the new holes, the third one leaves, and what the large one had goes.
    ASSERT_TRUE(session.Undo().ok);
    ASSERT_TRUE(session.Undo().ok);
    Take(Update(rules));
    ASSERT_EQ(set.items.size(), before.items.size());
    for (const auto& item : before.items) {
        EXPECT_TRUE(SayTheSame(*set.Find(item.id), item));
    }
}

TEST_F(RulesOnAPlate, UpdateLeavesWhatAPersonWrote) {
    Drill(10, 10, {{"diameter", 6.6}, {"throughAll", 1.0}});
    RuleSet rules;
    rules.rules = {{RuleTarget::Holes, 0.0, 0.0, RuleWrites::HoleCallout, "H13"}};
    Take(Update(rules));
    ASSERT_EQ(set.items.size(), 1U);
    auto& own = set.items[0];
    own.byRule.clear(); // As the panel does it
    std::get<Size>(own.content).fit = "H9";
    Annotation note;
    note.id = set.nextId++;
    note.on = own.on;
    note.content = Note{"REAM LAST"};
    set.items.push_back(note);
    auto all = Update(rules);
    ASSERT_EQ(all.size(), 1U);
    EXPECT_TRUE(all[0].byHand);
    EXPECT_EQ(std::get<Size>(all[0].item.content).fit, "H13");
    EXPECT_TRUE(Update({}).empty()) << "No rule, and still it stays";
    std::get<Size>(set.items[0].content).tolerance = SizeTolerance::Reference;
    EXPECT_TRUE(Update(rules).empty());
    Take(all); // When the user checks it
    EXPECT_TRUE(Update(rules).empty());
    EXPECT_FALSE(set.items[0].byRule.empty());
}

TEST_F(RulesOnAPlate, InchRulesAreConverted) {
    Drill(40, 25, {{"diameter", 25.4}, {"throughAll", 1.0}});
    RuleSet rules;
    rules.isInch = true;
    rules.rules = {{RuleTarget::Holes, 0.5, 1.0, RuleWrites::HoleCallout, "+0.01/0"}, {RuleTarget::Holes, 0.0, 0.0, RuleWrites::Position, "0.01(M)"}};
    const auto all = Run(rules);
    ASSERT_EQ(Sizes(all, SizeKind::Diameter).size(), 1U);
    EXPECT_NEAR(Sizes(all, SizeKind::Diameter)[0]->upper, 0.254, 1.0e-12);
    EXPECT_EQ(Tolerances(all, Characteristic::Position), std::vector<std::string>{"0.254(M)"}) << "The part is in millimeters";
}

TEST_F(RulesOnAPlate, ThreadsAndStepsHaveRowsOfTheirOwn) {
    Drill(15, 15, {{"kind", 0.0}, {"diameter", 8.0}, {"throughAll", 1.0}, {"tapped", 1.0}, {"pitch", 1.25}, {"threadDepth", 10.0}});
    Drill(60, 30, {{"kind", 1.0}, {"diameter", 9.0}, {"throughAll", 1.0}, {"headDiameter", 15.0}, {"headDepth", 5.0}});
    RuleSet rules;
    rules.rules = {{RuleTarget::ThreadedHoles, 0.0, 0.0, RuleWrites::Position, "0.11"}, {RuleTarget::SteppedHoles, 0.0, 0.0, RuleWrites::Position, "0.22"}, {RuleTarget::Holes, 0.0, 0.0, RuleWrites::Position, "0.33"}, {RuleTarget::SteppedHoles, 0.0, 0.0, RuleWrites::Texture, "Ra 1.6"}};
    const auto all = Run(rules);
    auto positions = Tolerances(all, Characteristic::Position);
    std::sort(positions.begin(), positions.end());
    EXPECT_EQ(positions, (std::vector<std::string>{"0.11", "0.22"})) << "The counterbore is part of its hole";
    EXPECT_EQ(std::count_if(all.begin(), all.end(), [](const Advice& each) {
                  const auto* sign = std::get_if<drawing::Sign>(&each.item.content);
                  return sign && std::holds_alternative<drawing::SurfaceTexture>(*sign);
              }),
              1);
}

TEST(AnnotationRules, ShaftGetsDiametersAndRunout) {
    document::DocumentSession session;
    FeatureNode first;
    first.type = FeatureType::Cylinder;
    first.parameters = {{"radius", 15.0}, {"height", 80.0}};
    const auto made = session.AddFeature(first);
    ASSERT_TRUE(made.ok) << made.error;
    FeatureNode second;
    second.type = FeatureType::Cylinder;
    second.origin = {0.0, 0.0, 80.0};
    second.parameters = {{"radius", 10.0}, {"height", 30.0}};
    const auto other = session.AddFeature(second);
    ASSERT_TRUE(other.ok) << other.error;
    FeatureNode joined;
    joined.type = FeatureType::Boolean;
    joined.targetBodyId = made.affectedBodyIds.at(0);
    joined.toolBodyId = other.affectedBodyIds.at(0);
    const auto body = session.AddFeature(joined);
    ASSERT_TRUE(body.ok) << body.error;
    const PartFeatures part(session);
    std::vector<std::string> texts;
    for (const auto& each : AnnotateByRules({}, part, body.affectedBodyIds.at(0), BuiltInRules()[1], {})) {
        texts.push_back(Describe(each.item, part));
    }
    const auto count = [&](const std::string& wanted) { return std::count_if(texts.begin(), texts.end(), [&](const auto& each) { return each.find(wanted) != std::string::npos; }); };
    EXPECT_EQ(count("30"), 1) << ::testing::PrintToString(texts);
    EXPECT_EQ(count("20"), 1);
    EXPECT_EQ(count("110"), 1) << "The whole length";
}

} // namespace
