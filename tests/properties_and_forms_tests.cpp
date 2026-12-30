// Properties of a document, notes about parameters, sizes of the model and forms.
#include "sketch_model_fixture.hpp"
#include "spark3d/document/input_form.hpp"
#include "spark3d/document/parameter_notes.hpp"
#include "spark3d/document/project_properties.hpp"

#include <gtest/gtest.h>

#include <algorithm>

namespace {

using namespace spark3d::document;

class PropertiesReuseTest : public spark3d::tests::SketchModelTest {
protected:
    PropertiesReuseTest() {
        EXPECT_TRUE(session.SetGlobalParameter("width", "40").ok);
        body = Box(10, 20, 30);
        block = session.ListFeatures().back().id;
    }

    [[nodiscard]] ModelValue Value(const std::string& parameter) const {
        const auto all = ModelValues(session);
        const auto found = std::find_if(all.begin(), all.end(), [&](const auto& v) { return v.parameter == parameter; });
        EXPECT_NE(found, all.end()) << parameter;
        return found == all.end() ? ModelValue{} : *found;
    }

    std::string body;
    std::string block;
};

} // namespace

TEST_F(PropertiesReuseTest, PropertiesAreKeptAndUndone) {
    ProjectProperties all;
    for (const auto& field : kPropertyFields) {
        all.*field.text = std::string("Text of ") + field.name;
    }
    all.own = {{"Coating", "Zinc \"A\"\n<b>"}};
    ASSERT_TRUE(StoreProjectProperties(session, all).ok);
    DocumentSession other;
    ASSERT_TRUE(other.LoadState(session.ExportState()).ok);
    EXPECT_EQ(ParseProjectProperties(other.Record(kProjectRecord)), all);
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(ParseProjectProperties(session.Record(kProjectRecord)), ProjectProperties{});
}

TEST_F(PropertiesReuseTest, UnreadablePropertiesCountAsEmpty) {
    for (const char* text : {"", "{", "[]", "7", "{\"vendor\": 7}", "{\"own\": 3}", "{\"own\": [1, {\"name\": 2}]}"}) {
        EXPECT_EQ(ParseProjectProperties(text), ProjectProperties{}) << text;
        EXPECT_TRUE(ParseParameterNotes(text).empty() || std::string_view(text) == "{\"own\": 3}" || text[0] == '{') << text;
        EXPECT_TRUE(ParseForms(text).empty()) << text;
    }
}

TEST_F(PropertiesReuseTest, TwoPropertiesCannotHaveOneName) {
    ProjectProperties p;
    p.own = {{"Coating", "a"}, {"coating", "b"}};
    EXPECT_FALSE(StoreProjectProperties(session, p).ok);
    p.own = {{"vendor", "a"}};
    EXPECT_FALSE(StoreProjectProperties(session, p).ok);
    p.own = {{"", "a"}};
    EXPECT_FALSE(StoreProjectProperties(session, p).ok);
    EXPECT_TRUE(session.Record(kProjectRecord).empty());
}

TEST_F(PropertiesReuseTest, ATextIsMadeOfParametersAndOtherProperties) {
    ProjectProperties p;
    p.vendor = "Acme";
    p.description = "=Plate <WIDTH> x <Vendor> <nothing>";
    p.comments = "Plain <width>";
    ASSERT_TRUE(StoreProjectProperties(session, p).ok);
    EXPECT_EQ(TextOf(PropertiesOf(session), "description"), "Plate 40 x Acme <nothing>");
    EXPECT_EQ(TextOf(PropertiesOf(session), "Comments"), "Plain <width>") << "only a text that starts with = is a formula";
    ASSERT_TRUE(session.SetGlobalParameter("width", "55.5").ok);
    EXPECT_EQ(TextOf(PropertiesOf(session), "Description"), "Plate 55.5 x Acme <nothing>");
    EXPECT_EQ(TextOf(PropertiesOf(session), "Cost"), "");
}

TEST_F(PropertiesReuseTest, PropertiesThatNameEachOtherEnd) {
    ProjectProperties p;
    p.title = "=<Description>";
    p.description = "=a <Title>";
    ASSERT_TRUE(StoreProjectProperties(session, p).ok);
    EXPECT_LT(TextOf(PropertiesOf(session), "Title").size(), 200u);
}

TEST_F(PropertiesReuseTest, AnExportedParameterIsAProperty) {
    EXPECT_EQ(TextOf(PropertiesOf(session), "width"), "");
    ASSERT_TRUE(StoreParameterNotes(session, {{"width", {"", false, true, {}}}}).ok);
    EXPECT_EQ(TextOf(PropertiesOf(session), "Width"), "40");
}

TEST_F(PropertiesReuseTest, LengthsAreWrittenInInchesInADocumentInInches) {
    ASSERT_TRUE(session.SetGlobalParameter("long", "50.8").ok);
    ASSERT_TRUE(session.SetGlobalParameter("slope", "30").ok);
    ASSERT_TRUE(StoreParameterNotes(session, {{"long", {.isExported = true, .kind = ValueKind::Length}},
                                              {"slope", {.isExported = true, .kind = ValueKind::Angle}},
                                              {"width", {.isExported = true}}}).ok);
    ProjectProperties p;
    p.title = "=<Long> long, <Long> mm, <long> in, <Long>\", <Slope> deg, <Width>, <Long> middle";
    ASSERT_TRUE(StoreProjectProperties(session, p).ok);
    EXPECT_EQ(TextOf(PropertiesOf(session), "Title"), "50.8 long, 50.8 mm, 50.8 in, 50.8\", 30 deg, 40, 50.8 middle");
    ASSERT_TRUE(SetUnit(session, LengthUnit::Inch).ok);
    EXPECT_EQ(TextOf(PropertiesOf(session), "Title"), "2 in long, 50.8 mm, 2 in, 2\", 30 deg, 40, 2 in middle");
    EXPECT_EQ(TextOf(PropertiesOf(session), "long"), "2 in");
    EXPECT_EQ(TextOf(PropertiesOf(session), "slope"), "30");
    EXPECT_EQ(TextOf(PropertiesOf(session), "width"), "40") << "nobody has said that it is a length";
}

TEST_F(PropertiesReuseTest, NotesFollowTheirParameter) {
    const ParameterNote note{"Outside", true, false, {"40", "width_2 * 2"}};
    ASSERT_TRUE(StoreParameterNotes(session, {{"width", note}, {"gone", note}}).ok);
    EXPECT_EQ(ReadParameterNotes(session), (ParameterNotes{{"width", note}})) << "not those of parameters that are gone";
    InputForm form{"Sizes", {}, true};
    FormItem item;
    item.kind = FormItem::Kind::Value;
    item.target = "width";
    form.items.push_back(item);
    ASSERT_TRUE(StoreForms(session, {form}).ok);
    ASSERT_TRUE(session.RenameGlobalParameter("width", "wide").ok);
    EXPECT_EQ(ReadParameterNotes(session), (ParameterNotes{{"wide", note}}));
    EXPECT_EQ(ReadForms(session).at(0).items.at(0).target, "wide");
    ASSERT_TRUE(session.Undo().ok);
    EXPECT_EQ(ReadForms(session).at(0).items.at(0).target, "width") << "the new name is one step";
    EXPECT_TRUE(ReadParameterNotes(session).contains("width"));
}

TEST_F(PropertiesReuseTest, TheSizesOfTheModelAreListedAndChanged) {
    const auto dx = Value("dx");
    EXPECT_EQ(dx.featureId, block);
    EXPECT_DOUBLE_EQ(dx.value, 10.0);
    EXPECT_EQ(dx.kind, ValueKind::Length);
    EXPECT_TRUE(dx.formula.empty());
    ASSERT_TRUE(session.ChangeParameters({{}, {}, {{block, "dx", "width / 2"}}}).ok);
    EXPECT_EQ(Value("dx").formula, "width / 2");
    EXPECT_DOUBLE_EQ(Value("dx").value, 20.0);
    EXPECT_NEAR(session.ListBodies().at(0).volume, 20.0 * 20 * 30, 1e-6);
    EXPECT_EQ(UsesOf(session, "width").size(), 1u);
    ASSERT_TRUE(session.ChangeParameters({{}, {}, {{block, "dx", "12"}}}).ok);
    EXPECT_TRUE(Value("dx").formula.empty()) << "a number is no formula";
    EXPECT_TRUE(UsesOf(session, "width").empty());
}

TEST_F(PropertiesReuseTest, ASizeGetsAName) {
    ASSERT_TRUE(NameModelValue(session, Value("dz"), "height").ok);
    EXPECT_EQ(Value("dz").formula, "height");
    EXPECT_NEAR(session.ListBodies().at(0).volume, 6000.0, 1e-6) << "nothing moves";
    ASSERT_TRUE(session.SetGlobalParameter("height", "60").ok);
    EXPECT_NEAR(session.ListBodies().at(0).volume, 12000.0, 1e-6);
    EXPECT_FALSE(NameModelValue(session, Value("dx"), "height").ok) << "the name is taken";
    EXPECT_FALSE(NameModelValue(session, Value("dx"), "2 much").ok);
    EXPECT_DOUBLE_EQ(Value("dx").value, 10.0);
}

TEST_F(PropertiesReuseTest, FormsAreKept) {
    InputForm form{"Sizes", {}, true};
    for (const auto kind : {FormItem::Kind::Text, FormItem::Kind::Value, FormItem::Kind::Slider, FormItem::Kind::Switch,
                            FormItem::Kind::Property, FormItem::Kind::Button, FormItem::Kind::Include}) {
        FormItem item;
        item.kind = kind;
        item.target = "width";
        item.label = "Label";
        item.low = -2.5;
        item.high = 12.0;
        item.step = 0.5;
        item.set = {{"width", "50"}};
        form.items.push_back(item);
    }
    ASSERT_TRUE(StoreForms(session, {form}).ok);
    const auto kept = ReadForms(session);
    ASSERT_EQ(kept.size(), 1u);
    ASSERT_EQ(kept[0].items.size(), form.items.size());
    EXPECT_TRUE(kept[0].opensWithDocument);
    EXPECT_EQ(kept[0].items[2].low, -2.5);
    EXPECT_EQ(kept[0].items[5].set, form.items[5].set);
    EXPECT_EQ(ParseForms(FormsText(kept)), kept);
    EXPECT_FALSE(StoreForms(session, {form, form}).ok) << "two with one name";
    form.name.clear();
    EXPECT_FALSE(StoreForms(session, {form}).ok);
}

TEST_F(PropertiesReuseTest, WhatAButtonSetsIsReadFromText) {
    const auto read = ParseSettings(" width = 40;height= width / 2 ; ");
    ASSERT_TRUE(read);
    EXPECT_EQ(*read, (std::vector<ParameterInput>{{"width", "40"}, {"height", "width / 2"}}));
    EXPECT_EQ(SettingsText(*read), "width = 40; height = width / 2");
    EXPECT_FALSE(ParseSettings("width"));
    EXPECT_FALSE(ParseSettings("= 4"));
    EXPECT_FALSE(ParseSettings("width ="));
    EXPECT_TRUE(ParseSettings("")->empty());
}
