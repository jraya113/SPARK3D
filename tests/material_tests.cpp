#include "spark3d/materials/material_library.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <set>
#include <string>

namespace {

using namespace spark3d::materials;

const Material& Get(const char* name) {
    const auto* found = Find(name);
    EXPECT_NE(found, nullptr) << name;
    static const Material kNone;
    return found ? *found : kNone;
}

TEST(MaterialLibraryTest, HasEveryMaterialOfTheTable) {
    EXPECT_GE(Library().size(), 1000u);
    EXPECT_GE(Categories().size(), 20u);
    EXPECT_EQ(Categories().front(), "Generic");
    std::set<std::string> categories(Categories().begin(), Categories().end());
    EXPECT_EQ(categories.size(), Categories().size()) << "a category is in two places";
}

TEST(MaterialLibraryTest, NamesAreUniqueAndValuesPossible) {
    std::set<std::string> names;
    for (const auto& m : Library()) {
        EXPECT_EQ(Problem(m), "") << m.name;
        EXPECT_FALSE(m.id.empty()) << m.name;
        EXPECT_EQ(Find(m.name), &m) << m.name;
        EXPECT_EQ(Find(m.id), &m) << m.id << " also stands for something else";
        for (const auto& alias : m.aliases) {
            EXPECT_EQ(Find(alias), &m) << alias << " is used twice";
        }
        EXPECT_TRUE(names.insert(m.name).second) << m.name;
        EXPECT_LT(m.density, 23000.0) << m.name;
        if (m.yieldStrength && m.tensileStrength) {
            EXPECT_LE(*m.yieldStrength, *m.tensileStrength) << m.name;
        }
        if (m.youngsModulus && m.category != "Wood") {
            // Foam cores and rubber are the softest, diamond is the stiffest
            const bool soft = m.category == "Foam" || m.category == "Rubber";
            EXPECT_GT(*m.youngsModulus, soft ? 10.0 : 500.0) << m.name << " is in MPa";
            EXPECT_LT(*m.youngsModulus, 1100000.0) << m.name << " is in MPa";
        }
        if (m.expansion) {
            EXPECT_LT(*m.expansion, 3.0e-4) << m.name << " is per kelvin";
        }
    }
}

TEST(MaterialLibraryTest, EveryMaterialNamesItsSource) {
    std::set<std::string> used;
    for (const auto& m : Library()) {
        if (m.name == "Generic") {
            continue;
        }
        EXPECT_FALSE(m.source.empty()) << m.name;
        EXPECT_NE(SourceText(m), m.source) << m.name << " has a source that is not in the list: " << m.source;
        for (const auto& source : Sources()) {
            if (m.source.find(source.key) != std::string::npos) {
                used.insert(source.key);
            }
        }
    }
    EXPECT_EQ(used.size(), Sources().size());
}

TEST(MaterialLibraryTest, ValuesHaveTheUnitsOfTheInterface) {
    const auto& m = Get("Aluminum 6061-T6");
    EXPECT_NEAR(m.density, 2700.0, 20.0);
    EXPECT_NEAR(m.youngsModulus.value_or(0), 68900.0, 1000.0);
    EXPECT_NEAR(m.poissonRatio.value_or(0), 0.33, 0.01);
    EXPECT_NEAR(m.yieldStrength.value_or(0), 276.0, 10.0);
    EXPECT_NEAR(m.conductivity.value_or(0), 160.0, 15.0);
    EXPECT_NEAR(m.specificHeat.value_or(0), 896.0, 10.0);
    EXPECT_NEAR(m.expansion.value_or(0), 23.4e-6, 0.5e-6);
    EXPECT_NEAR(Get("Aluminum 7075-T6").resistivity.value_or(0), 5.15e-8, 0.1e-8);
    EXPECT_NEAR(m.meltingPoint.value_or(0), 585.0, 5.0);
}

TEST(MaterialLibraryTest, SteelsHaveTheHeatValuesOfTheEurocode) {
    const auto& m = Get("Steel S355JR");
    EXPECT_NEAR(m.conductivity.value_or(0), 53.3, 0.1);
    EXPECT_NEAR(m.specificHeat.value_or(0), 440.0, 5.0);
}

TEST(MaterialLibraryTest, HasAerospaceMetalsAndPlastics) {
    const auto& nickel = Get("Inconel 718, Aged Bar");
    EXPECT_NEAR(nickel.density, 8220.0, 10.0);
    EXPECT_NEAR(nickel.youngsModulus.value_or(0), 202700.0, 500.0);
    EXPECT_NEAR(nickel.yieldStrength.value_or(0), 1034.0, 5.0);
    const auto& plastic = Get("Polymethylpentene (PMP)");
    EXPECT_NEAR(plastic.conductivity.value_or(0), 0.167, 0.002);
    EXPECT_NEAR(plastic.specificHeat.value_or(0), 2180.0, 10.0);
    EXPECT_NEAR(plastic.expansion.value_or(0), 117.0e-6, 1.0e-6);
}

TEST(MaterialLibraryTest, SaysWhichValuesAreOnlyTypical) {
    for (const auto& m : Library()) {
        if (m.source.find("agentcad") != std::string::npos) {
            EXPECT_NE(m.note.find("typical"), std::string::npos) << m.name;
        }
    }
}

TEST(MaterialLibraryTest, MostMetalsAndWoodsCanBeStudied) {
    int metals = 0, stiff = 0, heat = 0, woods = 0, woodHeat = 0;
    for (const auto& m : Library()) {
        if (m.category == "Steel" || m.category == "Aluminum" || m.category == "Titanium and Nickel") {
            ++metals;
            stiff += m.youngsModulus && m.density > 0.0;
            heat += m.conductivity.has_value();
        } else if (m.category == "Wood") {
            ++woods;
            woodHeat += m.conductivity && m.specificHeat;
        }
    }
    EXPECT_GT(stiff, metals * 95 / 100);
    EXPECT_GT(heat, metals * 3 / 4);
    EXPECT_GT(woodHeat, woods * 9 / 10);
}

TEST(MaterialLibraryTest, OlderDocumentsKeepTheirMaterial) {
    // The six materials of the first versions, with the density that they had
    EXPECT_DOUBLE_EQ(Get("Generic").density, 1000.0);
    EXPECT_DOUBLE_EQ(Get("Aluminum 6061").density, 2700.0);
    EXPECT_DOUBLE_EQ(Get("Steel, Mild").density, 7850.0);
    EXPECT_DOUBLE_EQ(Get("Stainless Steel").density, 8000.0);
    EXPECT_DOUBLE_EQ(Get("Polycarbonate").density, 1200.0);
    EXPECT_DOUBLE_EQ(Get("Clear Glass").density, 2500.0);
    EXPECT_EQ(Find("Unobtainium"), nullptr);
    EXPECT_EQ(Find(""), nullptr);
}

TEST(MaterialLibraryTest, SearchFindsNumbersAndSeveralWords) {
    EXPECT_TRUE(Matches(Get("Stainless Steel 304"), "1.4301"));
    EXPECT_TRUE(Matches(Get("Stainless Steel 304"), "steel  AISI 304"));
    EXPECT_TRUE(Matches(Get("Acrylic (PMMA)"), "plexiglass"));
    EXPECT_FALSE(Matches(Get("Stainless Steel 304"), "steel 316"));
    EXPECT_TRUE(Matches(Get("Generic"), ""));
}

TEST(MaterialLibraryTest, OwnMaterialsSurviveAFile) {
    Material m;
    m.name = "Shop \"A\", soft";
    m.category = "Mine";
    m.note = "Two\nlines";
    m.density = 1234.5;
    m.youngsModulus = 2100.25;
    m.expansion = 0.0000781;
    m.poissonRatio = 0.0;
    m.source = "Supplier, sheet 7";
    m.aliases = {"one", "two"};
    const Material copy[] = {m, Get("Aluminum 6061-T6")};
    const auto read = ReadCsv(WriteCsv(copy));
    ASSERT_EQ(read.size(), 2u);
    EXPECT_NEAR(read[0].expansion.value_or(0), 0.0000781, 1.0e-15);
    m.expansion = read[0].expansion;
    EXPECT_EQ(read[0], m);
    EXPECT_FALSE(read[0].tensileStrength.has_value());
    EXPECT_EQ(SourceText(read[0]), "Supplier, sheet 7");
}

TEST(MaterialLibraryTest, DamagedTablesGiveOnlyWhatIsUsable) {
    EXPECT_TRUE(ReadCsv("").empty());
    EXPECT_TRUE(ReadCsv("name,density\n").empty());
    const auto read = ReadCsv("name,density,youngs,other\nNo density,,5\nBad,-3,5\n,5,5\nGood,5,abc,x,y,z\nInfinite,inf,5\n\"Open,7");
    ASSERT_EQ(read.size(), 1u);
    EXPECT_EQ(read[0].name, "Good");
    EXPECT_FALSE(read[0].youngsModulus.has_value());
}

TEST(MaterialLibraryTest, ImpossibleValuesAreRefusedWithAReason) {
    Material m;
    EXPECT_NE(Problem(m), "");
    m.name = "X";
    EXPECT_NE(Problem(m).find("density"), std::string::npos);
    m.density = 1.0;
    EXPECT_EQ(Problem(m), "");
    m.poissonRatio = 0.7;
    EXPECT_NE(Problem(m).find("Poisson"), std::string::npos);
    m.poissonRatio = 0.3;
    m.youngsModulus = 0.0;
    EXPECT_NE(Problem(m).find("Young"), std::string::npos);
    m.youngsModulus = 1.0;
    m.expansion = -1.0e-6; // Shrinks in the heat
    EXPECT_EQ(Problem(m), "");
    m.meltingPoint = -300.0;
    EXPECT_NE(Problem(m), "");
}

TEST(MaterialLibraryTest, EveryMaterialKeepsItsDigitsInADocument) {
    for (const auto& m : spark3d::materials::Library()) {
        EXPECT_EQ(spark3d::materials::ReadCsv(spark3d::materials::WriteCsv({&m, 1}), m.name), m) << m.name;
    }
    EXPECT_FALSE(spark3d::materials::ReadCsv("name,density\nA,5\n", "B"));
    EXPECT_FALSE(spark3d::materials::ReadCsv("", ""));
}

} // namespace
