// Video files made of JPEG pictures.
#include "spark3d/io/avi_writer.hpp"

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace {

using spark3d::io::AviWriter;

std::uint32_t At(const std::string& file, std::size_t place) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) {
        value |= static_cast<std::uint32_t>(static_cast<unsigned char>(file.at(place + i))) << (8 * i);
    }
    return value;
}

TEST(AviWriterTest, SizesAndIndexFitTheFrames) {
    const auto path = std::filesystem::temp_directory_path() / "spark3d_avi_writer_test.avi";
    const std::vector<std::vector<std::uint8_t>> frames{{0xff, 0xd8, 1, 2, 3}, {0xff, 0xd8, 4, 5}, {0xff, 0xd8, 6, 7, 8, 9, 10}};
    {
        auto writer = AviWriter::Create(path, 64, 48, 25);
        ASSERT_TRUE(writer.ok) << writer.error;
        for (const auto& frame : frames) {
            EXPECT_EQ(writer.value.AddFrame(frame), "");
        }
        EXPECT_NE(writer.value.AddFrame(std::vector<std::uint8_t>{1, 2, 3, 4}), "") << "not a JPEG";
        EXPECT_EQ(writer.value.Finish(), "");
    }
    std::ifstream in(path, std::ios::binary);
    const std::string file{std::istreambuf_iterator<char>(in), {}};
    in.close();
    std::filesystem::remove(path);

    ASSERT_EQ(file.substr(0, 4), "RIFF");
    EXPECT_EQ(At(file, 4), file.size() - 8);
    EXPECT_EQ(At(file, file.find("avih") + 8), 40000u) << "microseconds for each frame";
    EXPECT_EQ(At(file, file.find("avih") + 8 + 16), frames.size());
    const auto movie = file.find("movi");
    const auto index = file.find("idx1");
    EXPECT_EQ(movie + At(file, movie - 4), index);
    ASSERT_EQ(At(file, index + 4), 16 * frames.size());
    for (std::size_t i = 0; i < frames.size(); ++i) {
        const auto entry = index + 8 + 16 * i;
        const auto chunk = movie + At(file, entry + 8);
        EXPECT_EQ(file.substr(chunk, 4), "00dc");
        ASSERT_EQ(At(file, chunk + 4), frames[i].size());
        EXPECT_EQ(file.substr(chunk + 8, frames[i].size()), std::string(frames[i].begin(), frames[i].end()));
    }
}

TEST(AviWriterTest, SaysWhenItCannotWrite) {
    EXPECT_FALSE(AviWriter::Create(std::filesystem::temp_directory_path() / "no_such_folder" / "a.avi", 64, 48, 25).ok);
    EXPECT_FALSE(AviWriter::Create(std::filesystem::temp_directory_path() / "a.avi", 0, 48, 25).ok);
}

} // namespace
