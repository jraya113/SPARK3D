// Gives every file reader good files and then many damaged ones. A reader may refuse a file, but must not
// crash. With SPARK3D_MEMORY_CHECKS, it must not touch memory that is not its own either.
#include "damage.hpp"
#include "file_readers.hpp"
#include "sample_files.hpp"

#include "spark3d/io/file_formats.hpp"
#include "spark3d/io/io_pipeline.hpp"
#include "spark3d/kernel/kernel_adapter.hpp"
#include "spark3d/package/json_numbers.hpp"
#include "spark3d/package/package.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <limits>
#include <ostream>
#include <string>
#include <vector>

namespace spark3d::tests {

/// For the name of the test when it fails
void PrintTo(const FileReader& reader, std::ostream* out) {
    *out << reader.name;
}

namespace {

class DamagedFilesTest : public ::testing::TestWithParam<FileReader> {
protected:
    void SetUp() override {
        folder_ = std::filesystem::temp_directory_path() / ("spark3d_damaged_" + std::string(GetParam().name));
        std::filesystem::remove_all(folder_);
        std::filesystem::create_directories(folder_);
    }
    /// After a failure, the file that caused it stays in the folder. A crash skips this, so it stays then too.
    void TearDown() override {
        if (!HasFailure()) {
            std::error_code ignored;
            std::filesystem::remove_all(folder_, ignored);
        }
    }

    std::filesystem::path folder_;
};

TEST_P(DamagedFilesTest, GiveNoCrash) {
    const FileReader& reader = GetParam();
    const auto samples = reader.samples(folder_);
    ASSERT_FALSE(samples.empty());
    const auto file = folder_ / ("damaged" + std::string(reader.ending));
    const std::uint64_t count = reader.canHang ? 0 : reader.isSlow ? 40 : 400;
    for (std::size_t s = 0; s < samples.size(); ++s) {
        ASSERT_FALSE(samples[s].empty()) << "sample " << s;
        WriteBytes(file, samples[s]);
        ASSERT_TRUE(reader.read(samples[s], file)) << "The undamaged sample " << s << " was refused";
        for (std::uint64_t number = 0; number < count / samples.size(); ++number) {
            const std::string damaged = Damage(samples[s], number);
            WriteBytes(file, damaged);
            try {
                static_cast<void>(reader.read(damaged, file));
            } catch (const std::exception& e) {
                FAIL() << "Damage " << number << " of sample " << s << " gave the exception \"" << e.what() << "\". See " << file;
            }
        }
    }
}

INSTANTIATE_TEST_SUITE_P(Readers, DamagedFilesTest, ::testing::ValuesIn(FileReaders().begin(), FileReaders().end()),
                         [](const auto& reader) { return std::string(reader.param.name); });

/// All of these files made Open CASCADE use an entity that is not there, which ended the program.
TEST(DamagedModelTest, MissingEntityIsAnError) {
    const auto folder = std::filesystem::temp_directory_path() / "spark3d_damaged_model";
    std::filesystem::create_directories(folder);
    std::string step = samples::Step(folder).at(0);
    const std::string vector = "= VECTOR('',#";
    const std::size_t direction = step.find(vector);
    ASSERT_NE(direction, std::string::npos);
    step.insert(direction + vector.size(), "99999");
    std::string iges = samples::Iges(folder).at(0);
    std::size_t surface = std::string::npos; // The last trimmed surface, a line such as "144,97,1,0,99;      0000095P0000048"
    for (std::size_t at = iges.find("\n144,"); at != std::string::npos; at = iges.find("\n144,", at + 1)) {
        surface = at + 1;
    }
    ASSERT_NE(surface, std::string::npos);
    iges.replace(surface + 65, 7, "2147483648");
    std::string brep = samples::Brep(folder).at(0);
    const std::string line = "1 7 8 5 0 0 -1 \nPolygon3D"; // The last curve in space
    const std::size_t curve = brep.find(line);
    ASSERT_NE(curve, std::string::npos);
    brep[curve] = '9'; // Now one with an offset, from a curve that is not there

    for (int i = 0; i < 2; ++i) { // The library must still work after the first time.
        WriteBytes(folder / "damaged.step", step);
        static_cast<void>(io::ReadExactFile(folder / "damaged.step"));
        WriteBytes(folder / "damaged.igs", iges);
        static_cast<void>(io::ReadExactFile(folder / "damaged.igs"));
        WriteBytes(folder / "damaged.brep", brep);
        EXPECT_FALSE(io::ReadExactFile(folder / "damaged.brep").ok);
        WriteBytes(folder / "good.step", samples::Step(folder).at(0));
        EXPECT_TRUE(io::ReadExactFile(folder / "good.step").ok);
        WriteBytes(folder / "good.igs", samples::Iges(folder).at(0));
        EXPECT_TRUE(io::ReadExactFile(folder / "good.igs").ok);
    }
    std::filesystem::remove_all(folder);
}

TEST(DamagedModelTest, StepEdgeThatStandsForItselfIsAnError) {
    const auto folder = std::filesystem::temp_directory_path() / "spark3d_damaged_edge";
    std::filesystem::create_directories(folder);
    std::string step = samples::Step(folder).at(0); // Has lines such as "#17 = ORIENTED_EDGE('',*,*,#18,.F.);"
    const std::string kind = " = ORIENTED_EDGE('',*,*,#";
    const std::size_t at = step.find(kind);
    ASSERT_NE(at, std::string::npos);
    const std::size_t start = step.rfind('#', at) + 1;
    const std::string own = step.substr(start, at - start);
    const std::size_t edge = at + kind.size();
    step.replace(edge, step.find(',', edge) - edge, own);
    WriteBytes(folder / "damaged.step", step);
    EXPECT_EQ(io::ReadExactFile(folder / "damaged.step").error, "ImportStep: the file is damaged. An edge stands for itself");
    std::filesystem::remove_all(folder);
}

TEST(DamagedModelTest, StlWithFarTooManyTrianglesIsAnError) {
    const auto file = std::filesystem::temp_directory_path() / "spark3d_damaged_count.stl";
    std::string stl(84 + 2 * 50, '\0'); // Two triangles
    stl[80] = 2;
    const auto put = [&stl](std::size_t at, float value) { std::memcpy(stl.data() + at, &value, sizeof value); };
    for (std::size_t t = 0; t < 2; ++t) {
        put(84 + 50 * t + 24, 1.7F);                             // X of the second corner
        put(84 + 50 * t + 40, t == 0 ? 2.7F : -2.7F);            // Y of the third one
    }
    stl[0] = '\x80'; // Else the library takes the file for text.
    WriteBytes(file, stl);
    EXPECT_TRUE(io::ReadMeshFile(file).ok) << io::ReadMeshFile(file).error;
    stl[83] = '\x7f'; // Two thousand million
    WriteBytes(file, stl);
    EXPECT_EQ(io::ReadMeshFile(file).error, "ImportStl: the file is damaged. It has fewer triangles than it says");
    const std::string second = stl; // The same after a good solid
    stl[83] = '\0';
    WriteBytes(file, stl + second);
    EXPECT_FALSE(io::ReadMeshFile(file).ok);
    std::filesystem::remove(file);
}

TEST(DamagedModelTest, DxfEllipseWithEndlessTurnsIsOneTurn) {
    const auto file = std::filesystem::temp_directory_path() / "spark3d_damaged_ellipse.dxf";
    WriteBytes(file, "0\nSECTION\n2\nENTITIES\n0\nELLIPSE\n8\n0\n10\n0\n20\n0\n11\n8\n21\n0\n40\n0.5\n41\n0\n42\n1e30\n0\nENDSEC\n0\nEOF\n");
    const auto read = io::IoPipeline::ImportDxf(file);
    ASSERT_TRUE(read.ok) << read.error;
    ASSERT_EQ(read.value.curves.size(), 1U);
    EXPECT_LT(read.value.curves[0].curve.points.size(), 100U);
    std::filesystem::remove(file);
}

TEST(DamagedModelTest, BrepWithAnOverlongWordIsAnError) {
    const auto box = kernel::KernelAdapter::MakeBox(10.0, 20.0, 30.0);
    ASSERT_TRUE(box.ok) << box.error;
    std::string text = kernel::KernelAdapter::SerializeBrep(box.value).value;
    ASSERT_TRUE(kernel::KernelAdapter::DeserializeBrep(text).ok);
    const auto place = text.find("Locations");
    ASSERT_NE(place, std::string::npos);
    text.insert(place, std::string(400, 'x'));
    EXPECT_FALSE(kernel::KernelAdapter::DeserializeBrep(text).ok);
}

/// 3MF files write all sizes in the ZIP64 form.
TEST(DamagedModelTest, ThreeMfWithAnEntryAfterItsEndIsAnError) {
    const auto folder = std::filesystem::temp_directory_path() / "spark3d_damaged_3mf";
    std::filesystem::create_directories(folder);
    std::string file = samples::ThreeMf(folder).at(0);
    const auto zip = package::Reader::Open(file);
    ASSERT_TRUE(zip);
    const auto model = zip->Read("3D/3dmodel.model");
    ASSERT_TRUE(model);
    EXPECT_NE(model->find("<model"), std::string::npos);
    file.replace(26, 2, "\xff\xff"); // The length of the first name
    WriteBytes(folder / "damaged.3mf", file);
    EXPECT_FALSE(io::ReadMeshFile(folder / "damaged.3mf").ok);
    std::filesystem::remove_all(folder);
}

TEST(JsonNumbersTest, NumbersOutOfRangeAreErrors) {
    using nlohmann::json;
    EXPECT_EQ(package::WholeNumber(json(-7)), -7);
    EXPECT_EQ(package::WholeNumber(json(3.9)), 3);
    EXPECT_EQ(package::WholeNumber<std::uint8_t>(json(255)), 255);
    EXPECT_EQ(package::WholeNumber<std::size_t>(json(5000000000)), 5000000000U);
    for (const json& bad : {json(1e300), json(-1e300), json(2147483647), json(std::numeric_limits<double>::quiet_NaN()), json("5"), json()}) {
        EXPECT_THROW(static_cast<void>(package::WholeNumber(bad)), json::exception) << bad;
    }
    EXPECT_THROW(static_cast<void>(package::WholeNumber<std::uint8_t>(json(256))), json::exception);
    EXPECT_THROW(static_cast<void>(package::WholeNumber<std::size_t>(json(-1))), json::exception);
    const json object{{"a", 4}, {"b", "text"}};
    EXPECT_EQ(package::WholeNumber(object, "a", 1), 4);
    EXPECT_EQ(package::WholeNumber(object, "c", 1), 1);
    EXPECT_THROW(static_cast<void>(package::WholeNumber(object, "b", 1)), json::exception);
    EXPECT_EQ(package::WholeNumbers(json::parse("[1, 2]")), (std::vector<int>{1, 2}));
    EXPECT_THROW(static_cast<void>(package::WholeNumbers(json(1))), json::exception);
}

TEST(DamageTest, SameNumberGivesSameDamage) {
    const std::string text = "solid 12.5 3 facet";
    EXPECT_EQ(Damage(text, 3), Damage(text, 3));
    int changed = 0;
    for (std::uint64_t number = 0; number < 100; ++number) {
        changed += Damage(text, number) != text ? 1 : 0;
        static_cast<void>(Damage({}, number));
    }
    EXPECT_GT(changed, 90);
}

} // namespace

} // namespace spark3d::tests
