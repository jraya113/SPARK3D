#include "spark3d/electronics/kicad_libraries.hpp"

#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace fs = std::filesystem;

namespace {

using namespace spark3d::electronics;

void SetVariable(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    value.empty() ? unsetenv(name) : setenv(name, value.c_str(), 1);
#endif
}

class KicadLibraryTest : public ::testing::Test {
protected:
    KicadLibraryTest() {
        const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
        root_ = fs::temp_directory_path() / (std::string("spark3d_libraries_") + test->name());
        fs::remove_all(root_);
        places_ = {root_ / "kicad" / "10.0", root_ / "spark3d", {}, root_ / "My parts"};
        fs::create_directories(places_.folder);
    }
    ~KicadLibraryTest() override {
        std::error_code ec;
        fs::remove_all(root_, ec);
    }

    static void Write(const fs::path& file, const std::string& text = {}) {
        fs::create_directories(file.parent_path());
        std::ofstream(file, std::ios::binary) << text;
    }

    static std::string Read(const fs::path& file) {
        std::ifstream in(file, std::ios::binary);
        return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    }

    static bool Has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

    KicadLibraryReport List() const {
        const auto report = ListKicadLibraries(places_);
        EXPECT_TRUE(report) << report.error;
        return report.value;
    }

    [[nodiscard]] fs::path Symbols() const { return places_.settings / "sym-lib-table"; }
    [[nodiscard]] fs::path Footprints() const { return places_.settings / "fp-lib-table"; }

    fs::path root_;
    KicadLibraryPlaces places_;
};

TEST_F(KicadLibraryTest, FindsLibrariesInFoldersBelow) {
    Write(places_.folder / "b" / "Motors.kicad_sym");
    Write(places_.folder / "Batteries.kicad_symdir" / "Pack.kicad_sym"); // One library, not two
    Write(places_.folder / "Motors.pretty" / "Small.kicad_mod");
    Write(places_.folder / ".git" / "Old.kicad_sym");
    Write(places_.folder / "notes.txt");
    const auto symbols = FindKicadLibraries(places_.folder, KicadLibraryKind::Symbols);
    ASSERT_EQ(symbols.size(), 2u);
    EXPECT_EQ(symbols[0].name, "Batteries");
    EXPECT_EQ(symbols[1].name, "Motors");
    const auto footprints = FindKicadLibraries(places_.folder, KicadLibraryKind::Footprints);
    ASSERT_EQ(footprints.size(), 1u);
    EXPECT_EQ(footprints[0].path, places_.folder / "Motors.pretty");
    EXPECT_TRUE(FindKicadLibraries(root_ / "missing", KicadLibraryKind::Symbols).empty());
}

TEST_F(KicadLibraryTest, ANewListKeepsTheLibrariesOfKicad) {
    Write(places_.folder / "Motors.kicad_sym");
    const auto report = List();
    EXPECT_EQ(report.symbols, 1u);
    EXPECT_EQ(report.footprints, 0u);
    EXPECT_TRUE(Has(Read(Symbols()), "(uri \"${KICAD10_TEMPLATE_DIR}/sym-lib-table\")"));
    EXPECT_TRUE(Has(Read(Symbols()), "(lib (name \"Spark Designer\")(type \"Table\")"));
    EXPECT_TRUE(Has(Read(places_.tables / "sym-lib-table"), "(name \"Motors\")(type \"KiCad\")(uri \"" + (places_.folder / "Motors.kicad_sym").generic_string()));
    EXPECT_FALSE(fs::exists(Footprints())) << "without footprints, KiCad makes its own list";
}

TEST_F(KicadLibraryTest, WhatTheUserListedStaysAsItIs) {
    const std::string before = "(sym_lib_table\n  (version 7)\n  (lib (name \"A (b\\\") c\")(type \"KiCad\")(uri \"${X}/a.kicad_sym\")(options \"\")(descr \"\")(disabled))\n";
    Write(Symbols(), before + ")\n");
    Write(places_.folder / "Motors.kicad_sym");
    List();
    const auto with = Read(Symbols());
    EXPECT_EQ(with.substr(0, before.size()), before);
    List();
    EXPECT_EQ(Read(Symbols()), with) << "the line comes only once";

    fs::remove_all(places_.folder);
    List();
    EXPECT_EQ(Read(Symbols()), before + ")\n") << "without libraries, the line goes away";
}

TEST_F(KicadLibraryTest, ALineThatWasSwitchedOffInKicadStaysOff) {
    Write(places_.folder / "Motors.kicad_sym");
    List();
    auto text = Read(Symbols());
    const auto end = text.find("))", text.find("Spark Designer\")"));
    text.insert(end + 1, "(disabled)");
    Write(Symbols(), text);
    List();
    EXPECT_EQ(Read(Symbols()), text);
}

TEST_F(KicadLibraryTest, TheLineWithTheEarlierNameIsReplaced) {
    Write(places_.folder / "Motors.kicad_sym");
    List();
    const auto now = Read(Symbols());
    auto before = now;
    const auto name = before.find("(name \"Spark Designer\")");
    ASSERT_NE(name, std::string::npos);
    before.replace(name, 23, "(name \"SPARK3D\")");
    Write(Symbols(), before);
    List();
    EXPECT_EQ(Read(Symbols()), now) << "one line, not two";
}

TEST_F(KicadLibraryTest, AMovedListGetsItsNewAddress) {
    Write(places_.folder / "Motors.kicad_sym");
    List();
    places_.tables = root_ / "other";
    List();
    const auto text = Read(Symbols());
    EXPECT_TRUE(Has(text, (root_ / "other" / "sym-lib-table").generic_string()));
    EXPECT_FALSE(Has(text, (root_ / "spark3d" / "sym-lib-table").generic_string()));
}

TEST_F(KicadLibraryTest, ADamagedListIsNotTouched) {
    Write(places_.folder / "Motors.kicad_sym");
    for (const std::string damaged : {"", "(sym_lib_table (lib (name \"a\")", "(fp_lib_table)", "(sym_lib_table (lib (name \"a)))", "(sym_lib_table) x"}) {
        Write(Symbols(), damaged);
        EXPECT_FALSE(ListKicadLibraries(places_)) << damaged;
        EXPECT_EQ(Read(Symbols()), damaged);
    }
}

TEST_F(KicadLibraryTest, ANameThatIsTakenIsReported) {
    Write(places_.folder / "Device.kicad_sym"); // KiCad has one.
    Write(places_.folder / "Mine.kicad_sym");
    Write(places_.folder / "Same.kicad_sym");
    Write(places_.folder / "x" / "Twice.kicad_sym");
    Write(places_.folder / "y" / "Twice.kicad_sym");
    // The user has listed "Same" in KiCad already, and another library with the name "Mine".
    Write(Symbols(), "(sym_lib_table (lib (name \"Mine\")(type \"KiCad\")(uri \"/else/Mine.kicad_sym\"))(lib (name \"Same\")(type \"KiCad\")(uri \"" +
                         (places_.folder / "Same.kicad_sym").generic_string() + "\")))");
    const auto report = List();
    EXPECT_EQ(report.symbols, 2u); // Same and Twice
    EXPECT_EQ(report.taken, (std::vector<std::string>{"Device.kicad_sym", "Mine.kicad_sym", "Twice.kicad_sym"}));
    const auto own = Read(places_.tables / "sym-lib-table");
    EXPECT_TRUE(Has(own, "/x/Twice.kicad_sym"));
    EXPECT_FALSE(Has(own, "Same"));
}

TEST_F(KicadLibraryTest, AnotherLibraryWithTheNameOfSpark3dIsAnError) {
    Write(places_.folder / "Motors.kicad_sym");
    Write(Symbols(), "(sym_lib_table (lib (name \"Spark Designer\")(type \"KiCad\")(uri \"a.kicad_sym\")))");
    EXPECT_FALSE(ListKicadLibraries(places_));
}

TEST_F(KicadLibraryTest, TheShippedLibrariesHaveTheNamesThatTheirSymbolsAskFor) {
    places_.shipped = root_ / "kicad-libraries";
    Write(places_.shipped / "espressif" / "footprints" / "Espressif.pretty" / "a.kicad_mod");
    Write(places_.shipped / "sparkfun" / "footprints" / "SparkFun-LED.pretty" / "a.kicad_mod");
    const auto report = List();
    EXPECT_EQ(report.footprints, 0u) << "only the user's own are counted";
    const auto own = Read(places_.tables / "fp-lib-table");
    EXPECT_TRUE(Has(own, "(name \"PCM_Espressif\")"));
    EXPECT_TRUE(Has(own, "(name \"SparkFun-LED\")"));
}

TEST_F(KicadLibraryTest, KicadGetsTheVariablesOfThe3dModels) {
    const char* before = std::getenv("SPARK3D_TOOLCHAINS_DIR");
    const std::string toolchains = before ? before : "";
    SetVariable("SPARK3D_TOOLCHAINS_DIR", root_.string());
    SetVariable("SPARKFUN_KICAD_LIBRARY", {});
    SetKicadLibraryFolder({});
    EXPECT_TRUE(KicadLibraryVariables().empty());
    fs::create_directories(root_ / "kicad-libraries");
    SetKicadLibraryFolder(places_.folder);
    const auto variables = KicadLibraryVariables();
    ASSERT_EQ(variables.size(), 3u);
    EXPECT_EQ(variables[1].first, "SPARKFUN_KICAD_LIBRARY");
    EXPECT_EQ(variables[1].second, (root_ / "kicad-libraries" / "sparkfun").generic_string());
    EXPECT_EQ(variables[2].second, places_.folder.generic_string());
    SetVariable("SPARKFUN_KICAD_LIBRARY", "/mine");
    EXPECT_EQ(KicadLibraryVariables().size(), 2u) << "the user's own copy counts";
    SetVariable("SPARKFUN_KICAD_LIBRARY", {});
    SetKicadLibraryFolder({});
    SetVariable("SPARK3D_TOOLCHAINS_DIR", toolchains);
}

TEST_F(KicadLibraryTest, TheSettingsOfKicadCanBeElsewhere) {
    SetVariable("KICAD_CONFIG_HOME", root_.string());
    EXPECT_EQ(KicadSettingsFolder(), root_ / "10.0");
    SetVariable("KICAD_CONFIG_HOME", {});
    EXPECT_EQ(KicadSettingsFolder().filename(), "10.0");
}

} // namespace
