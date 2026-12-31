#include "spark3d/bim_engines/requirements.hpp"

#include "sample_house.hpp"

using namespace spark3d::bim;
using spark3d::bim_engines::CheckRequirements;
using spark3d::bim_engines::RequirementResult;

namespace {

std::string Simple(const std::string& tag, const std::string& text) {
    return "<" + tag + "><simpleValue>" + text + "</simpleValue></" + tag + ">";
}

std::string Entity(const std::string& name) {
    return "<entity>" + Simple("name", name) + "</entity>";
}

RequirementResult Checked(const IfcDocument& building, const std::string& about, const std::string& wanted, const std::string& occurs = "minOccurs=\"0\"") {
    const auto results = CheckRequirements(building, "<?xml version=\"1.0\"?><ids xmlns=\"http://standards.buildingsmart.org/IDS\" "
                                                     "xmlns:xs=\"http://www.w3.org/2001/XMLSchema\"><info><title>T</title></info><specifications>"
                                                     "<specification name=\"One\" ifcVersion=\"IFC4\"><applicability " + occurs + ">" + about +
                                                     "</applicability><requirements>" + wanted + "</requirements></specification></specifications></ids>");
    EXPECT_TRUE(results) << results.error;
    EXPECT_EQ(results.value.size(), 1U);
    return results.value.empty() ? RequirementResult{} : results.value.front();
}

std::string FireRating(const std::string& value, const std::string& more = "") {
    return "<property dataType=\"IFCLABEL\" " + more + ">" + Simple("propertySet", "Pset_WallCommon") + Simple("baseName", "FireRating") + value + "</property>";
}

} // namespace

TEST(Requirements, NamesTheWallsWithoutAFireRating) {
    auto house = SampleHouse();
    const auto before = Checked(house, Entity("IFCWALL"), FireRating(""));
    EXPECT_EQ(before.name, "One");
    EXPECT_EQ(before.checked, 9U);
    ASSERT_EQ(before.failures.size(), 9U);
    EXPECT_EQ(before.failures[0].part, "WALL_11");
    EXPECT_EQ(before.failures[0].reason, "Pset_WallCommon.FireRating is missing");

    auto cavity = *house.FindFamilyType("TYPE_CAVITY");
    cavity.fireRating = "REI 60";
    house.UpdateFamilyType(cavity);
    EXPECT_EQ(Checked(house, Entity("IFCWALL"), FireRating("")).failures.size(), 1U); // The partition
    EXPECT_EQ(Checked(house, Entity("IFCWALL"), FireRating(Simple("value", "REI 60"))).failures.size(), 1U);
    const auto wrong = Checked(house, Entity("IFCWALL"), FireRating(Simple("value", "REI 90")));
    ASSERT_EQ(wrong.failures.size(), 9U);
    EXPECT_EQ(wrong.failures[0].reason, "Pset_WallCommon.FireRating is REI 60 and not REI 90");
    EXPECT_TRUE(Checked(house, Entity("IFCWALL"), FireRating(Simple("value", "REI 60"), "cardinality=\"optional\"")).IsMet());
    EXPECT_EQ(Checked(house, Entity("IFCWALL"), FireRating("", "cardinality=\"prohibited\"")).failures.size(), 8U);

    // Another program finds the same in the IFC file.
    const auto text = house.SerializeIfc4();
    ASSERT_TRUE(text);
    EXPECT_NE(text.value.find("'Pset_WallCommon'"), std::string::npos);
    const auto again = IfcDocument::ParseIfc4(text.value);
    ASSERT_TRUE(again);
    EXPECT_EQ(again.value.FindFamilyType("TYPE_CAVITY")->fireRating, "REI 60");
    EXPECT_TRUE(again.value.FindFamilyType("TYPE_CAVITY")->properties.empty());
    EXPECT_EQ(Checked(again.value, Entity("IFCWALL"), FireRating(Simple("value", "REI 60"))).failures.size(), 1U);
}

TEST(Requirements, ComparesAmountsWithLimits) {
    const auto house = SampleHouse();
    const auto width = [&](const std::string& rule) {
        return Checked(house, Entity("IFCWALL"), "<property dataType=\"IFCLENGTHMEASURE\">" + Simple("propertySet", "Qto_WallBaseQuantities") + Simple("baseName", "Width") +
                                                     "<value><xs:restriction base=\"xs:double\">" + rule + "</xs:restriction></value></property>");
    };
    EXPECT_TRUE(width("<xs:minInclusive value=\"0.1\"/><xs:maxInclusive value=\"0.3\"/>").IsMet());
    EXPECT_EQ(width("<xs:minExclusive value=\"0.1\"/>").failures.size(), 1U);
    EXPECT_EQ(width("<xs:maxExclusive value=\"0.3\"/>").failures.size(), 8U);
    EXPECT_FALSE(width("<xs:whiteSpace value=\"collapse\"/>").open.empty());
}

TEST(Requirements, ChecksNamesMaterialsAndPlaces) {
    const auto house = SampleHouse();
    const auto pattern = [](const std::string& tag, const std::string& text) {
        return "<" + tag + "><xs:restriction base=\"xs:string\"><xs:pattern value=\"" + text + "\"/></xs:restriction></" + tag + ">";
    };
    EXPECT_EQ(Checked(house, Entity("IFCWALL"), "<attribute>" + Simple("name", "Name") + pattern("value", "WALL_[0-9]{2}") + "</attribute>").failures.size(), 1U);
    EXPECT_FALSE(Checked(house, Entity("IFCWALL"), "<attribute>" + Simple("name", "Name") + pattern("value", "([") + "</attribute>").open.empty());
    EXPECT_EQ(Checked(house, Entity("IFCWALL"), "<material>" + Simple("value", "Mineral Wool") + "</material>").failures.size(), 1U);
    EXPECT_TRUE(Checked(house, Entity("IFCDOOR"), "<partOf>" + Entity("IFCWALL") + "</partOf>").IsMet());
    EXPECT_TRUE(Checked(house, Entity("IFCWALL"), "<partOf>" + Entity("IFCBUILDINGSTOREY") + "</partOf>").IsMet());
    EXPECT_FALSE(Checked(house, Entity("IFCWALL"), "<partOf>" + Entity("IFCSYSTEM") + "</partOf>").IsMet());
}

TEST(Requirements, SaysWhatItCannotCheck) {
    const auto house = SampleHouse();
    const auto open = Checked(house, Entity("IFCWALL"), "<classification>" + Simple("system", "Uniclass") + "</classification>" + FireRating(""));
    EXPECT_NE(open.open.find("classifications"), std::string::npos);
    EXPECT_EQ(open.failures.size(), 9U);
    EXPECT_FALSE(Checked(house, Entity("IFCPROJECT"), "", "minOccurs=\"1\"").open.empty());
    EXPECT_EQ(Checked(house, Entity("IFCBOILER"), "", "minOccurs=\"1\"").failures.size(), 1U);
    EXPECT_EQ(Checked(house, Entity("IFCDOOR"), "", "minOccurs=\"0\" maxOccurs=\"0\"").failures.size(), 2U);
    EXPECT_TRUE(Checked(house, Entity("IFCBOILER"), FireRating("")).IsMet());

    for (const char* text : {"", "<ids>", "<ids></ids>", "<html></html>", "<ids><a></ids></a>", "<ids><!-- <specification name='x'/> --></ids>"}) {
        EXPECT_FALSE(CheckRequirements(house, text)) << text;
    }
}

TEST(Requirements, ACheckCanBeStopped) {
    const std::atomic<bool> stop{true};
    const auto results = CheckRequirements(SampleHouse(), "<ids><specifications><specification name=\"S\"><applicability>" + Entity("IFCWALL") +
                                                              "</applicability></specification></specifications></ids>", &stop);
    EXPECT_FALSE(results);
    EXPECT_EQ(results.error, "The check was stopped.");
}
