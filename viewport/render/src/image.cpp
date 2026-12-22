#include "spark3d/render/image.hpp"

#include <array>
#include <cmath>
#include <fstream>
#include <sstream>
#include <string>

namespace spark3d::render {

namespace {

constexpr int kLargestSide = 16384;

using Rgbe = std::array<std::uint8_t, 4>;

Vec3f ToLinear(const Rgbe& c) {
    if (c[3] == 0) {
        return {};
    }
    const float scale = std::ldexp(1.0F, static_cast<int>(c[3]) - 136);
    return Vec3f{static_cast<float>(c[0]), static_cast<float>(c[1]), static_cast<float>(c[2])} * scale;
}

bool ReadPixel(std::istream& in, Rgbe& out) {
    std::array<char, 4> raw{};
    if (!in.read(raw.data(), 4)) {
        return false;
    }
    for (std::size_t i = 0; i < 4; ++i) {
        out[i] = static_cast<std::uint8_t>(raw[i]);
    }
    return true;
}

/// One row whose four channels are packed one after the other.
bool ReadPackedRow(std::istream& in, std::vector<Rgbe>& row) {
    for (std::size_t channel = 0; channel < 4; ++channel) {
        std::size_t x = 0;
        while (x < row.size()) {
            const int code = in.get();
            if (code < 0) {
                return false;
            }
            const bool repeats = code > 128;
            const auto count = static_cast<std::size_t>(repeats ? code - 128 : code);
            if (count == 0 || x + count > row.size()) {
                return false;
            }
            int value = repeats ? in.get() : 0;
            for (std::size_t i = 0; i < count; ++i) {
                if (!repeats) {
                    value = in.get();
                }
                if (value < 0) {
                    return false;
                }
                row[x++][channel] = static_cast<std::uint8_t>(value);
            }
        }
    }
    return true;
}

/// One row of whole pixels. Red, green and blue of 1 repeat the pixel before.
bool ReadPlainRow(std::istream& in, const Rgbe& first, std::vector<Rgbe>& row) {
    std::size_t x = 0;
    int shift = 0;
    Rgbe pixel = first;
    while (x < row.size()) {
        if (pixel[0] == 1 && pixel[1] == 1 && pixel[2] == 1) {
            if (x == 0 || shift > 16) {
                return false;
            }
            const std::size_t count = static_cast<std::size_t>(pixel[3]) << shift;
            if (x + count > row.size()) {
                return false;
            }
            for (std::size_t i = 0; i < count; ++i, ++x) {
                row[x] = row[x - 1];
            }
            shift += 8;
        } else {
            row[x++] = pixel;
            shift = 0;
        }
        if (x < row.size() && !ReadPixel(in, pixel)) {
            return false;
        }
    }
    return true;
}

} // namespace

kernel::Result<Image> ReadHdr(std::istream& in) {
    using Out = kernel::Result<Image>;
    std::string line;
    if (!std::getline(in, line) || line.rfind("#?", 0) != 0) {
        return Out::Failure("This is not a Radiance HDR picture");
    }
    while (std::getline(in, line) && !line.empty() && line != "\r") {
        if (line.rfind("FORMAT=", 0) == 0 && line.find("32-bit_rle_rgbe") == std::string::npos) {
            return Out::Failure("This HDR picture uses a color format that cannot be read");
        }
    }
    std::string vertical;
    std::string horizontal;
    Image image;
    std::getline(in, line);
    std::istringstream size(line);
    if (!(size >> vertical >> image.height >> horizontal >> image.width) || vertical != "-Y" || horizontal != "+X" ||
        image.width < 1 || image.height < 1 || image.width > kLargestSide || image.height > kLargestSide) {
        return Out::Failure("The size of this HDR picture cannot be read");
    }

    const auto width = static_cast<std::size_t>(image.width);
    std::vector<Rgbe> row(width);
    for (int y = 0; y < image.height; ++y) {
        Rgbe first{};
        if (!ReadPixel(in, first)) {
            return Out::Failure("This HDR picture is cut short");
        }
        const bool packed = width >= 8 && width < 32768 && first[0] == 2 && first[1] == 2 && first[2] < 128;
        if (packed && ((static_cast<std::size_t>(first[2]) << 8U) | first[3]) != width) {
            return Out::Failure("This HDR picture is damaged");
        }
        if (!(packed ? ReadPackedRow(in, row) : ReadPlainRow(in, first, row))) {
            return Out::Failure("This HDR picture is cut short or damaged");
        }
        for (const Rgbe& pixel : row) {
            image.pixels.push_back(ToLinear(pixel));
        }
    }
    return Out::Success(std::move(image));
}

kernel::Result<Image> ReadHdr(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        return kernel::Result<Image>::Failure("The file cannot be opened");
    }
    return ReadHdr(in);
}

float SrgbToLinear(float value) {
    return value <= 0.04045F ? value / 12.92F : std::pow((value + 0.055F) / 1.055F, 2.4F);
}

float LinearToSrgb(float value) {
    return value <= 0.0031308F ? 12.92F * value : 1.055F * std::pow(value, 1.0F / 2.4F) - 0.055F;
}

} // namespace spark3d::render
