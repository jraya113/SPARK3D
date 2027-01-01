// Parameters across an assembly, and parts that are newer in memory than in their files.
#include "spark3d/document/component.hpp"
#include "spark3d/document/document_file.hpp"
#include "spark3d/document/document_session.hpp"
#include "spark3d/document/part_parameters.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <filesystem>

using namespace spark3d::document;
namespace fs = std::filesystem;

namespace {

class PartParametersTest : public ::testing::Test {
protected:
    void SetUp() override {
        folder = fs::temp_directory_path() / ("spark3d_part_parameters_" + std::string(::testing::UnitTest::GetInstance()->current_test_info()->name()));
        fs::remove_all(folder);
        fs::create_directories(folder);
    }
    void TearDown() override { fs::remove_all(folder); }

    /// A box with the parameters width and half = width / 2 as its first two sizes. The third is a plain number.
    fs::path SaveBox(const std::string& name, const std::string& width) {
        DocumentSession part;
        FeatureNode box;
        box.type = FeatureType::Box;
        box.name = "Block";
        box.parameters = {{"dx", 10}, {"dy", 10}, {"dz", 5}};
        EXPECT_TRUE(part.AddFeature(box).ok);
        EXPECT_TRUE(part.SetGlobalParameters({{"width", width}, {"half", "width / 2"}}).ok);
        const std::string id = part.ListFeatures().front().id;
        const auto linked = part.ChangeParameters({{}, {}, {{id, "dx", "width"}, {id, "dy", "half"}}});
        EXPECT_TRUE(linked.ok) << linked.error;
        const auto path = folder / (name + ".SPARK");
        EXPECT_TRUE(SaveDocument(part.ExportState(), path));
        return path;
    }

    std::string Place(const fs::path& path) {
        FeatureNode f;
        f.type = FeatureType::Component;
        f.componentFile = ComponentFileName(path);
        f.component = library.Load(f);
        const auto added = assembly.AddFeature(f);
        EXPECT_TRUE(added.ok) << added.error;
        return assembly.ListFeatures().back().id;
    }

    PlacedParameter Get(const std::string& name) {
        const auto all = PlacedParameters(assembly, library);
        EXPECT_TRUE(all) << all.error;
        const auto found = std::find_if(all.value.begin(), all.value.end(), [&](const auto& p) { return p.name == name; });
        EXPECT_NE(found, all.value.end()) << name;
        return found == all.value.end() ? PlacedParameter{} : *found;
    }

    /// As the window does it
    std::string Type(const std::string& name, const std::string& formula) {
        const auto plan = PlanPartEdit(assembly, library, name, formula);
        if (!plan) {
            return plan.error;
        }
        if (const auto kept = WritePartDrivers(assembly, library, plan.value.drivers); !kept.ok) {
            return kept.error;
        }
        if (plan.value.change) {
            if (const auto done = ChangeDraft(*plan.value.change, library); !done) {
                return done.error;
            }
        }
        return Follow();
    }
    std::string Follow() {
        const auto changes = ChangesFromDrivers(assembly, library);
        if (!changes) {
            return changes.error;
        }
        for (const auto& change : changes.value) {
            if (const auto done = ChangeDraft(change, library); !done) {
                return done.error;
            }
        }
        return assembly.ReloadComponents(library).error;
    }
    double Width(std::size_t body) const {
        const auto bounds = assembly.ListBodies()[body].bounds;
        return bounds.SizeX();
    }

    fs::path folder;
    ComponentLibrary library;
    DocumentSession assembly;
};

} // namespace

TEST(PartParameterNamesTest, NamesFitIntoFormulas) {
    EXPECT_EQ(NameForFormula("Side plate (left)"), "Side_plate_left");
    EXPECT_EQ(NameForFormula("2-way"), "p2_way");
    EXPECT_EQ(NameForFormula("--"), "part");
    EXPECT_EQ(NamesInFormula("Box_d1 / 2 + sin(a) - 2e3"), (std::vector<std::string>{"box_d1", "a"}));
}

TEST_F(PartParametersTest, EveryPartIsListedOnce) {
    const auto box = SaveBox("Box", "20");
    Place(box);
    Place(box);
    Place(SaveBox("Side plate", "30"));
    EXPECT_DOUBLE_EQ(Get("Box_width").value, 20.0);
    EXPECT_EQ(Get("Box_half").own.expression, "width / 2");
    EXPECT_DOUBLE_EQ(Get("Side_plate_half").value, 15.0);
    const auto all = PlacedParameters(assembly, library);
    ASSERT_TRUE(all);
    EXPECT_EQ(std::count_if(all.value.begin(), all.value.end(), [](const auto& p) { return p.name == "Box_width"; }), 1);
    // The sizes that only repeat a parameter are left out, the plain one is there.
    EXPECT_EQ(std::count_if(all.value.begin(), all.value.end(), [](const auto& p) { return p.partName == "Box" && !p.own.featureId.empty(); }), 1);
}

TEST_F(PartParametersTest, ANumberGoesIntoThePart) {
    const auto file = SaveBox("Box", "20");
    Place(file);
    const auto before = fs::last_write_time(file);
    EXPECT_EQ(Type("Box_width", "44"), "");
    EXPECT_NEAR(Width(0), 44.0, 1e-6);
    EXPECT_TRUE(ReadPartDrivers(assembly).empty());
    EXPECT_DOUBLE_EQ(Get("Box_half").value, 22.0);
    EXPECT_EQ(fs::last_write_time(file), before) << "only the memory changes until the assembly is saved";
    EXPECT_EQ(DraftsUsedBy(assembly, library), std::vector<std::string>{ComponentFileName(file)});
}

TEST_F(PartParametersTest, AFormulaOfTheSamePartGoesIntoThePart) {
    Place(SaveBox("Box", "20"));
    EXPECT_EQ(Type("Box_half", "Box_width / 4"), "");
    EXPECT_TRUE(ReadPartDrivers(assembly).empty());
    EXPECT_EQ(Get("Box_half").own.expression, "width / 4");
    EXPECT_DOUBLE_EQ(Get("Box_half").value, 5.0);
}

TEST_F(PartParametersTest, TheAssemblyDrivesOnePartWithAnother) {
    Place(SaveBox("Box", "20"));
    Place(SaveBox("Plate", "60"));
    EXPECT_EQ(Type("Box_width", "plate_width / 2"), "");
    EXPECT_NEAR(Width(0), 30.0, 1e-6);
    EXPECT_EQ(Get("Box_width").own.expression, "30") << "the part only gets the number";
    ASSERT_EQ(ReadPartDrivers(assembly).size(), 1u);

    EXPECT_EQ(Type("Plate_width", "80"), "");
    EXPECT_NEAR(Width(0), 40.0, 1e-6);
    EXPECT_DOUBLE_EQ(Get("Box_half").value, 20.0);

    ASSERT_TRUE(assembly.SetGlobalParameter("gap", "3").ok);
    EXPECT_EQ(Type("Box_width", "Plate_width - gap"), "");
    EXPECT_NEAR(Width(0), 77.0, 1e-6);
    ASSERT_TRUE(assembly.SetGlobalParameter("gap", "10").ok);
    EXPECT_EQ(Follow(), "");
    EXPECT_NEAR(Width(0), 70.0, 1e-6);

    EXPECT_EQ(Type("Box_width", "12"), "") << "a number ends the formula";
    EXPECT_TRUE(ReadPartDrivers(assembly).empty());
    EXPECT_NEAR(Width(0), 12.0, 1e-6);
}

TEST_F(PartParametersTest, SizesOfFeaturesCanFollowToo) {
    Place(SaveBox("Box", "20"));
    Place(SaveBox("Plate", "60"));
    const auto all = PlacedParameters(assembly, library);
    ASSERT_TRUE(all);
    const auto size = std::find_if(all.value.begin(), all.value.end(), [](const auto& p) { return !p.own.featureId.empty(); });
    ASSERT_NE(size, all.value.end());
    EXPECT_EQ(Type(size->name, "Plate_width / 3"), "");
    EXPECT_NEAR(assembly.ListBodies()[0].bounds.SizeZ(), 20.0, 1e-6);
}

TEST_F(PartParametersTest, CirclesAreRefused) {
    Place(SaveBox("Box", "20"));
    Place(SaveBox("Plate", "60"));
    EXPECT_EQ(Type("Box_width", "Plate_width / 2"), "");
    // half follows width inside of the part.
    const auto error = Type("Plate_width", "Box_half * 2");
    EXPECT_NE(error, "");
    EXPECT_NE(error.find("width"), std::string::npos) << error;
    EXPECT_EQ(ReadPartDrivers(assembly).size(), 1u);
    EXPECT_NEAR(Width(1), 60.0, 1e-6);
}

TEST_F(PartParametersTest, TheFormulasAreSavedWithTheAssembly) {
    const auto box = SaveBox("Box", "20");
    Place(box);
    Place(SaveBox("Plate", "60"));
    ASSERT_EQ(Type("Box_width", "Plate_width / 2"), "");
    const auto draft = library.Drafts().Find(ComponentFileName(box));
    ASSERT_TRUE(draft);
    ASSERT_TRUE(SaveDocument(*draft, box));
    library.DraftWasSaved(ComponentFileName(box));
    EXPECT_FALSE(library.HasChanged(*assembly.ListFeatures().front().component)) << "the file has what the assembly shows";
    library.ReadSavedDrafts();
    ASSERT_TRUE(assembly.ReloadComponents(library).ok);
    const auto file = folder / "Whole.SPARK";
    ASSERT_TRUE(SaveDocument(assembly.ExportState(), file));

    ComponentLibrary fresh;
    const auto read = LoadDocument(file, &fresh);
    ASSERT_TRUE(read) << read.error;
    DocumentSession again;
    ASSERT_TRUE(again.LoadState(read.value).ok);
    EXPECT_NEAR(again.ListBodies()[0].bounds.SizeX(), 30.0, 1e-6);
    ASSERT_EQ(ReadPartDrivers(again).size(), 1u);
    EXPECT_EQ(ReadPartDrivers(again).front().formula, "Plate_width / 2");
    const auto changes = ChangesFromDrivers(again, fresh);
    ASSERT_TRUE(changes) << changes.error;
    EXPECT_TRUE(changes.value.empty());
}

TEST_F(PartParametersTest, TwoPartsWithTheSameNameHaveTwoNames) {
    Place(SaveBox("Box", "20"));
    fs::create_directories(folder / "other");
    const auto second = folder / "other" / "Box.SPARK";
    fs::copy_file(SaveBox("Temporary", "50"), second);
    const auto id = Place(second);
    EXPECT_DOUBLE_EQ(Get("Box2_width").value, 50.0);
    Place(SaveBox("Plate", "60"));
    ASSERT_EQ(Type("Plate_width", "Box2_width"), "");
    ASSERT_TRUE(assembly.RemoveFeature(assembly.ListFeatures().front().id).ok);
    EXPECT_EQ(Get("Box2_width").componentId, id) << "the name stays, because a formula has it";
}

TEST_F(PartParametersTest, ADraftTakesThePlaceOfTheFile) {
    const auto file = SaveBox("Box", "20");
    Place(file);
    const auto part = assembly.ListFeatures().front().component;
    EXPECT_FALSE(library.HasChanged(*part));
    auto state = LoadDocument(file, &library);
    ASSERT_TRUE(state);
    library.Drafts().Put(ComponentFileName(file), state.value);
    EXPECT_TRUE(library.HasChanged(*part));
    ASSERT_TRUE(assembly.ReloadComponents(library).ok);
    EXPECT_FALSE(library.HasChanged(*assembly.ListFeatures().front().component));
    EXPECT_FALSE(IsAsRead(*assembly.ListFeatures().front().component));
    library.Drafts().Drop(ComponentFileName(file));
    EXPECT_TRUE(library.HasChanged(*assembly.ListFeatures().front().component));
}

TEST_F(PartParametersTest, ADraftKnowsWhenItsFileWasChangedMeanwhile) {
    const auto file = SaveBox("Box", "20");
    const auto name = ComponentFileName(file);
    auto state = LoadDocument(file, &library);
    ASSERT_TRUE(state);
    EXPECT_FALSE(library.Drafts().HasFileChanged(name)) << "there is no draft";
    library.Drafts().Put(name, state.value);
    EXPECT_FALSE(library.Drafts().HasFileChanged(name));
    SaveBox("Box", "25"); // As another program does
    EXPECT_TRUE(library.Drafts().HasFileChanged(name));
    library.Drafts().Put(name, state.value);
    EXPECT_TRUE(library.Drafts().HasFileChanged(name)) << "a further change here is still based on the old file";
    library.Drafts().Drop(name);
    EXPECT_FALSE(library.Drafts().HasFileChanged(name));
}
