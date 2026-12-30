// Numbers and file names that read the same on every computer
#include "spark3d/bim/bim_types.hpp"
#include "spark3d/bim/export_formats.hpp"
#include "spark3d/bim/plain_text.hpp"

#include <gtest/gtest.h>

#include <charconv>
#include <cmath>
#include <random>
#include <string>

namespace {

using namespace spark3d::bim;

TEST(PlainText, NumbersAreReadAsTheStandardLibraryReadsThem) {
    std::mt19937_64 random(7);
    std::uniform_real_distribution<double> size(-1.0, 1.0);
    std::uniform_int_distribution<int> power(-300, 300);
    for (int i = 0; i < 20000; ++i) {
        const double value = i % 2 == 0 ? size(random) * 1000.0 : size(random) * std::pow(10.0, power(random));
        const std::string text = NumberText(value) + ",";
        double read = 0.0;
        const char* stop = ReadNumber(text.data(), text.data() + text.size(), read);
        ASSERT_EQ(stop, text.data() + text.size() - 1) << text;
        ASSERT_EQ(read, value) << text;
    }
}

TEST(PlainText, OddNumbers) {
    const auto rest = [](const std::string& text, double expected) {
        double value = 0.0;
        const char* stop = ReadNumber(text.data(), text.data() + text.size(), value);
        EXPECT_EQ(value, expected) << text;
        return stop ? std::string(stop, text.data() + text.size()) : std::string("none");
    };
    EXPECT_EQ(rest("1.", 1.0), "");
    EXPECT_EQ(rest("1.E-05)", 1e-5), ")");
    EXPECT_EQ(rest("-.5", -0.5), "");
    EXPECT_EQ(rest("2e", 2.0), "e");
    EXPECT_EQ(rest("1.5.2", 1.5), ".2");
    EXPECT_EQ(rest("0.1234567890123456789", 0.1234567890123456789), "");
    EXPECT_EQ(rest("-", 0.0), "none");
    EXPECT_EQ(rest("nan", 0.0), "none");
    EXPECT_EQ(rest("", 0.0), "none");
    EXPECT_EQ(NumberOr("8,3", 1.0), 8.0);
    EXPECT_EQ(NumberOr("wide", 1.0), 1.0);
}

TEST(PlainText, FileNamesKeepEveryLetter) {
    const std::filesystem::path name(u8"\u5bb6-\u0434\u043e\u043c-h\u00fctte.stl");
    const auto wanted = std::u8string(u8"\u5bb6-\u0434\u043e\u043c-h\u00fctte.stl");
    EXPECT_EQ(PathText(name), std::string(wanted.begin(), wanted.end()));
    const auto folder = std::filesystem::temp_directory_path() / "spark3d-plain-text" / name;
    std::filesystem::create_directories(folder);
    const auto written = BimExportFormats::WriteBinaryFile({1, 2}, folder); // A folder is no file.
    std::filesystem::remove_all(folder.parent_path());
    EXPECT_FALSE(written.ok) << "a message, and no crash";
    EXPECT_NE(written.error.find(PathText(name)), std::string::npos) << written.error;
}

} // namespace
