#include "smoothing.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <thread>

namespace spark3d::render {

namespace {

std::size_t At(int x, int y, int width) {
    return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x);
}

/// Calls `work` for each line, on several threads.
template <typename Work>
void ForLines(int height, const Work& work) {
    std::atomic<int> next{0};
    const auto run = [&] {
        for (int y = next++; y < height; y = next++) {
            work(y);
        }
    };
    std::vector<std::thread> helpers;
    const unsigned count = height < 64 ? 0U : std::min(8U, std::max(1U, std::thread::hardware_concurrency()) - 1U);
    for (unsigned i = 0; i < count; ++i) {
        helpers.emplace_back(run);
    }
    run();
    for (auto& helper : helpers) {
        helper.join();
    }
}

Vec3f Base(const Vec3f& color) { return {std::max(color.x, 0.05F), std::max(color.y, 0.05F), std::max(color.z, 0.05F)}; }
Vec3f Without(const Vec3f& light, const Vec3f& base) { return {light.x / base.x, light.y / base.y, light.z / base.z}; }

} // namespace

void RemoveDots(std::vector<PixelFacts>& pixels, int width, int height, int passes) {
    if (width < 3 || height < 3) {
        return;
    }
    const float allowance = 1.15F + static_cast<float>(passes) / 128.0F;
    std::vector<float> before(pixels.size());
    std::transform(pixels.begin(), pixels.end(), before.begin(), [](const PixelFacts& pixel) { return Luminance(pixel.light); });
    ForLines(height, [&](int y) {
        for (int x = 0; x < width; ++x) {
            float first = 0.0F;
            float second = 0.0F;
            for (int ny = std::max(0, y - 1); ny <= std::min(height - 1, y + 1); ++ny) {
                for (int nx = std::max(0, x - 1); nx <= std::min(width - 1, x + 1); ++nx) {
                    if (nx == x && ny == y) {
                        continue;
                    }
                    const float value = before[At(nx, ny, width)];
                    if (value > first) {
                        second = first;
                        first = value;
                    } else {
                        second = std::max(second, value);
                    }
                }
            }
            const float here = before[At(x, y, width)];
            const float most = allowance * second;
            if (here > most && here > 0.0F) {
                PixelFacts& pixel = pixels[At(x, y, width)];
                pixel.light = pixel.light * (most / here);
                pixel.variance *= (most / here) * (most / here);
            }
        }
    });
}

void RemoveGrain(std::vector<PixelFacts>& pixels, int width, int height) {
    struct Value {
        Vec3f light;
        float variance = 0.0F;
    };
    // Works on the light alone, so that the pattern of a material stays sharp.
    std::vector<Value> from(pixels.size());
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        const Vec3f base = Base(pixels[i].color);
        const float scale = 1.0F / Luminance(base);
        from[i] = {Without(pixels[i].light, base), pixels[i].variance * scale * scale};
    }
    std::vector<Value> to(pixels.size());
    constexpr std::array<float, 3> kKernel{0.375F, 0.25F, 0.0625F};
    constexpr float kTolerance = 9.0F; // Three times the expected grain, squared
    for (const int step : {1, 2, 4, 8}) {
        ForLines(height, [&](int y) {
            for (int x = 0; x < width; ++x) {
                const std::size_t here = At(x, y, width);
                const PixelFacts& facts = pixels[here];
                // One pixel knows its own grain badly. Its neighbors help.
                float variance = 0.0F;
                float weights = 0.0F;
                for (int ny = std::max(0, y - 1); ny <= std::min(height - 1, y + 1); ++ny) {
                    for (int nx = std::max(0, x - 1); nx <= std::min(width - 1, x + 1); ++nx) {
                        const float weight = (nx == x ? 2.0F : 1.0F) * (ny == y ? 2.0F : 1.0F);
                        variance += weight * from[At(nx, ny, width)].variance;
                        weights += weight;
                    }
                }
                const float grain = kTolerance * variance / weights + 1.0e-8F;
                const float brightness = Luminance(from[here].light);
                Vec3f sum;
                float sumVariance = 0.0F;
                float total = 0.0F;
                for (int dy = -2; dy <= 2; ++dy) {
                    const int ny = y + dy * step;
                    if (ny < 0 || ny >= height) {
                        continue;
                    }
                    for (int dx = -2; dx <= 2; ++dx) {
                        const int nx = x + dx * step;
                        if (nx < 0 || nx >= width) {
                            continue;
                        }
                        const std::size_t there = At(nx, ny, width);
                        const PixelFacts& other = pixels[there];
                        const Vec3f turn = facts.normal - other.normal;
                        const Vec3f tint = facts.color - other.color;
                        const float difference = brightness - Luminance(from[there].light);
                        const float unlike = 40.0F * Dot(turn, turn) + 60.0F * Dot(tint, tint) + difference * difference / grain;
                        if (unlike > 8.0F) {
                            continue;
                        }
                        const float weight = kKernel[static_cast<std::size_t>(std::abs(dx))] * kKernel[static_cast<std::size_t>(std::abs(dy))] *
                                             std::exp(-unlike);
                        sum += from[there].light * weight;
                        sumVariance += from[there].variance * weight * weight;
                        total += weight;
                    }
                }
                to[here] = {sum / total, sumVariance / (total * total)};
            }
        });
        from.swap(to);
    }
    for (std::size_t i = 0; i < pixels.size(); ++i) {
        pixels[i].light = from[i].light * Base(pixels[i].color);
        pixels[i].variance = from[i].variance;
    }
}

} // namespace spark3d::render
