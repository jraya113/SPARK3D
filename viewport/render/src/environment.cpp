#include "environment.hpp"

#include "sampling.hpp"

#include <cstddef>

namespace spark3d::render {

namespace {

constexpr float kDegree = kPi / 180.0F;

/// A direction given by degrees to the right of straight behind the camera, and above the horizon.
/// The camera of these setups looks along +Y.
Vec3f Toward(float right, float up) {
    const float azimuth = right * kDegree;
    const float height = up * kDegree;
    return {std::sin(azimuth) * std::cos(height), -std::cos(azimuth) * std::cos(height), std::sin(height)};
}

float Smooth(float from, float to, float x) {
    const float t = std::clamp((x - from) / (to - from), 0.0F, 1.0F);
    return t * t * (3.0F - 2.0F * t);
}

/// A flat lamp with a soft border. Its size is given as half angles.
struct SoftBox {
    Vec3f middle;
    float halfWidth = 0.0F;
    float halfHeight = 0.0F;
    Vec3f light;
};

Vec3f LightOf(const SoftBox& box, const Vec3f& direction) {
    const float ahead = Dot(direction, box.middle);
    if (ahead <= 0.0F) {
        return {};
    }
    const Vec3f level = std::abs(box.middle.z) > 0.99F ? Vec3f{1.0F, 0.0F, 0.0F} : Vec3f{0.0F, 0.0F, 1.0F};
    const Vec3f side = Normalized(Cross(level, box.middle));
    const Vec3f up = Cross(box.middle, side);
    const float x = std::abs(Dot(direction, side) / ahead) / std::tan(box.halfWidth * kDegree);
    const float y = std::abs(Dot(direction, up) / ahead) / std::tan(box.halfHeight * kDegree);
    const float inside = (1.0F - Smooth(0.88F, 1.0F, x)) * (1.0F - Smooth(0.88F, 1.0F, y));
    return box.light * (inside * (1.0F - 0.35F * std::min(1.0F, 0.5F * (x * x + y * y))));
}

struct Studio {
    Vec3f above;
    Vec3f horizon;
    Vec3f below;
    std::vector<SoftBox> boxes;
};

Studio StudioFor(Lighting lighting) {
    switch (lighting) {
    case Lighting::ProductTent:
        return {{0.9F, 0.9F, 0.9F}, {0.75F, 0.75F, 0.76F}, {0.35F, 0.35F, 0.35F},
                {{Toward(-65.0F, 40.0F), 30.0F, 35.0F, {2.2F, 2.2F, 2.2F}}, {Toward(75.0F, 35.0F), 25.0F, 35.0F, {1.5F, 1.5F, 1.52F}}}};
    case Lighting::DarkStudio:
        return {{0.03F, 0.03F, 0.035F}, {0.02F, 0.02F, 0.022F}, {0.012F, 0.012F, 0.012F},
                {{Toward(-100.0F, 30.0F), 7.0F, 45.0F, {16.0F, 16.4F, 17.0F}},
                 {Toward(110.0F, 28.0F), 7.0F, 45.0F, {14.0F, 13.6F, 13.0F}},
                 {Toward(180.0F, 62.0F), 38.0F, 9.0F, {12.0F, 12.0F, 12.4F}}}};
    case Lighting::WarmRoom:
        return {{0.32F, 0.27F, 0.22F}, {0.24F, 0.19F, 0.15F}, {0.10F, 0.07F, 0.05F},
                {{Toward(-70.0F, 25.0F), 22.0F, 30.0F, {4.6F, 5.3F, 6.4F}},
                 {Toward(60.0F, 50.0F), 12.0F, 12.0F, {15.0F, 10.0F, 6.0F}},
                 {Toward(160.0F, 45.0F), 11.0F, 11.0F, {13.0F, 8.6F, 5.0F}}}};
    default:
        return {{0.42F, 0.43F, 0.45F}, {0.24F, 0.25F, 0.26F}, {0.12F, 0.12F, 0.12F},
                {{Toward(-55.0F, 42.0F), 27.0F, 27.0F, {7.5F, 7.5F, 7.4F}},
                 {Toward(80.0F, 28.0F), 15.0F, 34.0F, {3.6F, 3.7F, 3.9F}},
                 {Toward(175.0F, 58.0F), 40.0F, 14.0F, {5.0F, 5.0F, 5.0F}}}};
    }
}

/// The sky on a clear day, after Preetham, Shirley and Smits, "A Practical Analytic Model for
/// Daylight" (1999).
class ClearSky {
public:
    explicit ClearSky(float height) : sun_(Toward(-50.0F, height)), zenithAngle_((90.0F - height) * kDegree) {
        const float s = zenithAngle_;
        const float chi = (4.0F / 9.0F - kHaze / 120.0F) * (kPi - 2.0F * s);
        zenith_[0] = std::max(0.2F, (4.0453F * kHaze - 4.9710F) * std::tan(chi) - 0.2155F * kHaze + 2.4192F);
        zenith_[1] = Zenith(s, {0.00166F, -0.00375F, 0.00209F, 0.0F}, {-0.02903F, 0.06377F, -0.03202F, 0.00394F},
                            {0.11693F, -0.21196F, 0.06052F, 0.25886F});
        zenith_[2] = Zenith(s, {0.00275F, -0.00610F, 0.00317F, 0.0F}, {-0.04214F, 0.08970F, -0.04153F, 0.00516F},
                            {0.15346F, -0.26756F, 0.06670F, 0.26688F});
        for (std::size_t i = 0; i < 3; ++i) {
            start_[i] = Spread(kShape[i], 1.0F, s, std::cos(s));
        }
        const float low = Smooth(0.0F, 35.0F, height);
        sunLight_ = Mix(Vec3f{1.0F, 0.42F, 0.14F}, Vec3f{1.0F, 0.94F, 0.85F}, low) * Mix(15000.0F, 130000.0F, low);
    }

    [[nodiscard]] Vec3f At(const Vec3f& direction) const {
        const float toSun = std::clamp(Dot(direction, sun_), -1.0F, 1.0F);
        const float cosine = std::max(0.02F, direction.z);
        const float angle = std::acos(toSun);
        std::array<float, 3> value{};
        for (std::size_t i = 0; i < 3; ++i) {
            value[i] = zenith_[i] * Spread(kShape[i], cosine, angle, toSun) / start_[i];
        }
        const float x = value[1] / value[2] * value[0];
        const float z = (1.0F - value[1] - value[2]) / value[2] * value[0];
        Vec3f color{3.2406F * x - 1.5372F * value[0] - 0.4986F * z, -0.9689F * x + 1.8758F * value[0] + 0.0415F * z,
                    0.0557F * x - 0.2040F * value[0] + 1.0570F * z};
        color = {std::max(0.0F, color.x), std::max(0.0F, color.y), std::max(0.0F, color.z)};
        if (direction.z < 0.0F) {
            color = Mix(color, Vec3f{0.36F, 0.33F, 0.29F} * (0.5F * zenith_[0] + 2.0F), Smooth(0.0F, 0.06F, -direction.z));
        }
        // Wider than the real sun, for shadows that are a little softer.
        return color + sunLight_ * (1.0F - Smooth(0.7F, 1.0F, angle / kDegree));
    }

private:
    static constexpr float kHaze = 2.6F; // Turbidity
    static constexpr std::array<std::array<float, 5>, 3> kShape{{
        {0.1787F * kHaze - 1.4630F, -0.3554F * kHaze + 0.4275F, -0.0227F * kHaze + 5.3251F, 0.1206F * kHaze - 2.5771F, -0.0670F * kHaze + 0.3703F},
        {-0.0193F * kHaze - 0.2592F, -0.0665F * kHaze + 0.0008F, -0.0004F * kHaze + 0.2125F, -0.0641F * kHaze - 0.8989F, -0.0033F * kHaze + 0.0452F},
        {-0.0167F * kHaze - 0.2608F, -0.0950F * kHaze + 0.0092F, -0.0079F * kHaze + 0.2102F, -0.0441F * kHaze - 1.6537F, -0.0109F * kHaze + 0.0529F},
    }};

    static float Spread(const std::array<float, 5>& c, float cosine, float angle, float toSun) {
        return (1.0F + c[0] * std::exp(c[1] / cosine)) * (1.0F + c[2] * std::exp(c[3] * angle) + c[4] * toSun * toSun);
    }
    static float Zenith(float s, const std::array<float, 4>& a, const std::array<float, 4>& b, const std::array<float, 4>& c) {
        const auto cubic = [s](const std::array<float, 4>& k) { return ((k[0] * s + k[1]) * s + k[2]) * s + k[3]; };
        return kHaze * kHaze * cubic(a) + kHaze * cubic(b) + cubic(c);
    }

    Vec3f sun_;
    float zenithAngle_;
    std::array<float, 3> zenith_{};
    std::array<float, 3> start_{};
    Vec3f sunLight_;
};

} // namespace

Environment::Environment(const Scene& scene)
    : lighting_(scene.lighting == Lighting::Photo && (!scene.photo || scene.photo->IsEmpty()) ? Lighting::SoftStudio : scene.lighting),
      photo_(scene.photo),
      turn_(scene.lightTurn),
      strength_(scene.lightStrength),
      sunHeight_(scene.sunHeight) {
    if (lighting_ == Lighting::Dark) {
        return;
    }
    if (lighting_ == Lighting::Photo) {
        map_ = *photo_;
    } else {
        const bool sharp = lighting_ == Lighting::SunAndSky;
        map_.width = sharp ? 2048 : 1024;
        map_.height = map_.width / 2;
        map_.pixels.resize(static_cast<std::size_t>(map_.width) * static_cast<std::size_t>(map_.height));
        const Studio studio = StudioFor(lighting_);
        const ClearSky sky(std::clamp(sunHeight_, 2.0F, 89.0F));
        const float turn = turn_;
        turn_ = 0.0F; // The setups are drawn unturned.
        for (int y = 0; y < map_.height; ++y) {
            for (int x = 0; x < map_.width; ++x) {
                const Vec3f d = DirectionAt((static_cast<float>(x) + 0.5F) / static_cast<float>(map_.width),
                                            (static_cast<float>(y) + 0.5F) / static_cast<float>(map_.height));
                Vec3f light;
                if (sharp) {
                    light = sky.At(d);
                } else if (lighting_ == Lighting::Overcast) {
                    light = d.z >= 0.0F ? Vec3f{0.93F, 0.97F, 1.03F} * ((1.0F + 2.0F * d.z) / 3.0F)
                                        : Mix(Vec3f{0.31F, 0.32F, 0.34F}, Vec3f{0.16F, 0.15F, 0.14F}, Smooth(0.0F, 0.1F, -d.z));
                } else {
                    light = d.z >= 0.0F ? Mix(studio.horizon, studio.above, std::sqrt(d.z))
                                        : Mix(studio.horizon, studio.below, Smooth(0.0F, 0.4F, -d.z));
                    for (const auto& box : studio.boxes) {
                        light += LightOf(box, d);
                    }
                }
                map_.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(map_.width) + static_cast<std::size_t>(x)] = light;
            }
        }
        turn_ = turn;
    }

    // Every setup and every photo lights a white, level surface equally, so that one can be
    // swapped for another without a new exposure.
    Vec3f level;
    const float step = 2.0F * kPi * kPi / (static_cast<float>(map_.width) * static_cast<float>(map_.height));
    for (int y = 0; y < map_.height / 2; ++y) {
        const float theta = kPi * (static_cast<float>(y) + 0.5F) / static_cast<float>(map_.height);
        Vec3f row;
        for (int x = 0; x < map_.width; ++x) {
            row += map_.At(x, y);
        }
        level += row * (step * std::sin(theta) * std::cos(theta));
    }
    const float brightness = Luminance(level) / kPi;
    const float scale = brightness > 1.0e-9F ? strength_ / brightness : strength_;
    for (auto& pixel : map_.pixels) {
        pixel = pixel * scale;
    }
    level_ = level * scale;
    PrepareSampling();
}

bool Environment::Shows(const Scene& scene) const {
    return lighting_ == scene.lighting && photo_ == scene.photo && turn_ == scene.lightTurn && strength_ == scene.lightStrength &&
           sunHeight_ == scene.sunHeight;
}

void Environment::PrepareSampling() {
    const auto width = static_cast<std::size_t>(map_.width);
    const auto height = static_cast<std::size_t>(map_.height);
    float average = 0.0F;
    for (const auto& pixel : map_.pixels) {
        average += Luminance(pixel) / static_cast<float>(map_.pixels.size());
    }
    rows_.assign(height + 1, 0.0F);
    columns_.assign(height * (width + 1), 0.0F);
    for (std::size_t y = 0; y < height; ++y) {
        const float sine = std::sin(kPi * (static_cast<float>(y) + 0.5F) / static_cast<float>(height));
        float* row = &columns_[y * (width + 1)];
        double sum = 0.0;
        for (std::size_t x = 0; x < width; ++x) {
            // The neighbors count too, because the light is blended between pixels.
            const Vec3f* line = &map_.pixels[y * width];
            const float bright = std::max(Luminance(line[x]), 0.5F * std::max(Luminance(line[(x + 1) % width]), Luminance(line[(x + width - 1) % width])));
            sum += static_cast<double>((bright + 0.02F * average) * sine);
            row[x + 1] = static_cast<float>(sum);
        }
        rows_[y + 1] = rows_[y] + static_cast<float>(sum);
    }
    total_ = rows_.back();
}

std::array<float, 2> Environment::PlaceOf(const Vec3f& direction) const {
    const float angle = std::atan2(direction.y, direction.x) - turn_ * kDegree;
    float u = 0.5F - angle / (2.0F * kPi);
    u -= std::floor(u);
    return {std::min(u, 0.9999999F), std::acos(std::clamp(direction.z, -1.0F, 1.0F)) / kPi};
}

Vec3f Environment::DirectionAt(float u, float v) const {
    const float angle = (0.5F - u) * 2.0F * kPi + turn_ * kDegree;
    const float theta = v * kPi;
    const float level = std::sin(theta);
    return {level * std::cos(angle), level * std::sin(angle), std::cos(theta)};
}

Vec3f Environment::Light(const Vec3f& direction) const {
    if (map_.IsEmpty()) {
        return {};
    }
    const auto place = PlaceOf(direction);
    const float x = place[0] * static_cast<float>(map_.width) - 0.5F;
    const float y = std::clamp(place[1] * static_cast<float>(map_.height) - 0.5F, 0.0F, static_cast<float>(map_.height - 1));
    const float left = std::floor(x);
    const int x0 = (static_cast<int>(left) + map_.width) % map_.width;
    const int x1 = (x0 + 1) % map_.width;
    const int y0 = static_cast<int>(y);
    const int y1 = std::min(y0 + 1, map_.height - 1);
    const float fx = x - left;
    const float fy = y - static_cast<float>(y0);
    return Mix(Mix(map_.At(x0, y0), map_.At(x1, y0), fx), Mix(map_.At(x0, y1), map_.At(x1, y1), fx), fy);
}

Environment::Sample Environment::Pick(const std::array<float, 2>& u) const {
    if (map_.IsEmpty()) {
        return {};
    }
    const auto width = static_cast<std::size_t>(map_.width);
    const auto find = [](const float* sums, std::size_t count, float value, float& inside) {
        const float* above = std::upper_bound(sums, sums + count + 1, value);
        const auto index = static_cast<std::size_t>(std::clamp<std::ptrdiff_t>(above - sums - 1, 0, static_cast<std::ptrdiff_t>(count) - 1));
        const float size = sums[index + 1] - sums[index];
        inside = size > 0.0F ? std::clamp((value - sums[index]) / size, 0.0F, 0.9999F) : 0.5F;
        return index;
    };
    float inRow = 0.0F;
    float inColumn = 0.0F;
    const std::size_t y = find(rows_.data(), static_cast<std::size_t>(map_.height), u[0] * total_, inRow);
    const float* row = &columns_[y * (width + 1)];
    const std::size_t x = find(row, width, u[1] * row[width], inColumn);
    Sample sample;
    sample.direction = DirectionAt((static_cast<float>(x) + inColumn) / static_cast<float>(map_.width),
                                   (static_cast<float>(y) + inRow) / static_cast<float>(map_.height));
    sample.light = Light(sample.direction);
    sample.density = Density(sample.direction);
    return sample;
}

float Environment::Density(const Vec3f& direction) const {
    if (map_.IsEmpty()) {
        return 0.0F;
    }
    const auto place = PlaceOf(direction);
    const auto width = static_cast<std::size_t>(map_.width);
    const auto x = std::min(width - 1, static_cast<std::size_t>(place[0] * static_cast<float>(map_.width)));
    const auto y = std::min(static_cast<std::size_t>(map_.height) - 1, static_cast<std::size_t>(place[1] * static_cast<float>(map_.height)));
    const float* row = &columns_[y * (width + 1)];
    const float sine = std::sqrt(std::max(1.0e-8F, 1.0F - direction.z * direction.z));
    const float share = (row[x + 1] - row[x]) / total_;
    return share * static_cast<float>(map_.width) * static_cast<float>(map_.height) / (2.0F * kPi * kPi * sine);
}

} // namespace spark3d::render
