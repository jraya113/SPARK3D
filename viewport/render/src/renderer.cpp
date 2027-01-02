#include "spark3d/render/renderer.hpp"

#include "denoiser.hpp"
#include "path_tracer.hpp"
#include "smoothing.hpp"

#include <algorithm>
#include <atomic>
#include <barrier>
#include <cctype>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

namespace spark3d::render {

namespace {

constexpr int kTile = 32;

Vec3f WithTone(Vec3f c, const ToneSettings& settings) {
    c = c * std::exp2(settings.exposure);
    switch (settings.tone) {
    case Tone::Straight: return c;
    case Tone::Film: {
        const auto curve = [](float x) {
            // An S curve with its middle at 18 % gray.
            const float t = std::pow(std::max(0.0F, x) / 0.18F, 1.25F);
            return t / (t + 4.2F) * 1.04F;
        };
        const Vec3f single{curve(c.x), curve(c.y), curve(c.z)};
        return single;
    }
    case Tone::Natural: break;
    }
    // Khronos "PBR Neutral": materials keep their color up to 80 %, and highlights fade to white.
    constexpr float kStart = 0.8F - 0.04F;
    constexpr float kFade = 0.15F;
    const float least = std::min(c.x, std::min(c.y, c.z));
    const float shift = least < 0.08F ? least - 6.25F * least * least : 0.04F;
    c = c - Vec3f{shift, shift, shift};
    const float peak = MaxOf(c);
    if (peak < kStart) {
        return c;
    }
    constexpr float kRoom = 1.0F - kStart;
    const float softened = 1.0F - kRoom * kRoom / (peak + kRoom - kStart);
    c = c * (softened / peak);
    const float toWhite = 1.0F - 1.0F / (kFade * (peak - softened) + 1.0F);
    return Mix(c, Vec3f{softened, softened, softened}, toWhite);
}

/// How many stops make the picture as bright as the eye would see it. For each pixel, it gets the brightness and how much of
/// it is not background. The average is one of the logarithms, so that a bright window does not count for more than its size.
float ExposureFor(const std::vector<std::pair<float, float>>& pixels) {
    constexpr float kMiddle = 0.24F; // Of the finished picture, between gray and white walls
    double sum = 0.0;
    double weight = 0.0;
    for (const auto& [brightness, share] : pixels) {
        sum += static_cast<double>(share * std::log2(std::max(1.0e-5F, brightness)));
        weight += static_cast<double>(share);
    }
    return weight > 0.0 ? std::clamp(std::log2(kMiddle) - static_cast<float>(sum / weight), -4.0F, 10.0F) : 0.0F;
}

struct Pixel {
    Vec3f light;
    Vec3f backdrop;
    float opacity = 0.0F;
    float squares = 0.0F;      // Of the brightness, to judge the grain
    float shadeSquares = 0.0F; // The same for the backdrop, or for the opacity without one
    Vec3f color;
    Vec3f normal;
};

} // namespace

struct Renderer::Impl {
    std::shared_ptr<const PreparedScene> scene;
    RenderSize size;
    int wanted = 0;
    std::vector<Pixel> sums;

    mutable std::mutex mutex; // For what follows
    std::vector<Pixel> shown;
    int shownPasses = 0;
    std::condition_variable finished;
    int working = 0;

    std::atomic<int> done{0};
    std::atomic<bool> running{false};
    std::atomic<bool> stop{false};
    std::vector<std::thread> threads;

    void Join() {
        for (auto& thread : threads) {
            thread.join();
        }
        threads.clear();
    }
};

Renderer::Renderer() : impl_(std::make_unique<Impl>()) {}

Renderer::~Renderer() {
    Stop();
}

void Renderer::Stop() {
    impl_->stop = true;
    impl_->Join();
    impl_->running = false;
}

void Renderer::Wait() {
    impl_->Join();
}

int Renderer::PassesDone() const noexcept {
    return impl_->done;
}

int Renderer::PassesWanted() const noexcept {
    return impl_->wanted;
}

bool Renderer::IsRunning() const noexcept {
    return impl_->running;
}

void Renderer::Start(std::shared_ptr<const PreparedScene> scene, const Camera& camera, RenderSize size, int passes) {
    Stop();
    Impl& r = *impl_;
    r.scene = std::move(scene);
    r.size = {std::max(1, size.width), std::max(1, size.height)};
    r.wanted = std::max(1, passes);
    r.sums.assign(static_cast<std::size_t>(r.size.width) * static_cast<std::size_t>(r.size.height), {});
    r.done = 0;
    r.stop = false;
    r.running = true;
    const int count = std::max(1, static_cast<int>(std::thread::hardware_concurrency()) - 1);
    {
        const std::lock_guard lock(r.mutex);
        r.shown.reserve(r.sums.size()); // So that showing a pass needs no memory, where running out would end the program
        r.shownPasses = 0;
        r.working = count;
    }

    struct Shared {
        std::atomic<int> nextTile{0};
        int pass = 0;
        bool over = false;
        std::chrono::steady_clock::time_point lastShown{};
    };
    auto shared = std::make_shared<Shared>();
    // Runs on one thread while the others wait, after each pass.
    const auto endPass = [&r, shared]() noexcept {
        if (r.stop) {
            shared->over = true;
            return;
        }
        ++shared->pass;
        shared->nextTile = 0;
        shared->over = shared->pass >= r.wanted;
        const auto now = std::chrono::steady_clock::now();
        if (shared->over || shared->pass == 1 || now - shared->lastShown > std::chrono::milliseconds(200)) {
            const std::lock_guard lock(r.mutex);
            r.shown = r.sums;
            r.shownPasses = shared->pass;
            shared->lastShown = now;
        }
        r.done = shared->pass;
    };
    auto barrier = std::make_shared<std::barrier<decltype(endPass)>>(count, endPass);

    const auto work = [&r, shared, barrier, camera]() {
        const PreparedScene::Impl& prepared = r.scene->Get();
        const float width = static_cast<float>(r.size.width);
        const float height = static_cast<float>(r.size.height);
        const Lens lens(camera, width / height, prepared.geometry->Radius());
        const Tracer tracer(prepared);
        const bool transparent = prepared.scene.backdrop == Backdrop::Transparent;
        const int columns = (r.size.width + kTile - 1) / kTile;
        const int tiles = columns * ((r.size.height + kTile - 1) / kTile);
        while (!shared->over) {
            for (int tile = shared->nextTile++; tile < tiles && !r.stop; tile = shared->nextTile++) {
                const int left = tile % columns * kTile;
                const int top = tile / columns * kTile;
                for (int y = top; y < std::min(top + kTile, r.size.height); ++y) {
                    for (int x = left; x < std::min(left + kTile, r.size.width); ++x) {
                        const int index = y * r.size.width + x;
                        Sampler random(static_cast<std::uint32_t>(index), static_cast<std::uint32_t>(shared->pass));
                        const auto tent = [](float u) { return u < 0.5F ? std::sqrt(2.0F * u) - 1.0F : 1.0F - std::sqrt(2.0F - 2.0F * u); };
                        const auto place = random.Next2();
                        const float px = (static_cast<float>(x) + 0.5F + tent(place[0])) / width;
                        const float py = (static_cast<float>(y) + 0.5F + tent(place[1])) / height;
                        const Ray ray = lens.Toward(2.0F * px - 1.0F, 1.0F - 2.0F * py, random.Next2());
                        const Sight sight = tracer.Follow(ray, std::clamp(1.0F - py, 0.0F, 1.0F), random);
                        Pixel& pixel = r.sums[static_cast<std::size_t>(index)];
                        const float sum = sight.light.x + sight.light.y + sight.light.z;
                        if (std::isfinite(sum)) {
                            pixel.light += sight.light;
                            pixel.backdrop += sight.backdrop;
                            pixel.opacity += sight.opacity;
                            const float brightness = Luminance(sight.light);
                            pixel.squares += brightness * brightness;
                            const float shade = transparent ? sight.opacity : Luminance(sight.backdrop);
                            pixel.shadeSquares += shade * shade;
                            pixel.color += sight.color;
                            pixel.normal += sight.normal;
                        }
                    }
                }
            }
            barrier->arrive_and_wait();
        }
        const std::lock_guard lock(r.mutex);
        if (--r.working == 0) {
            r.running = false;
            r.finished.notify_all();
        }
    };
    for (int i = 0; i < count; ++i) {
        r.threads.emplace_back(work);
    }
}

Picture Renderer::Snapshot(const ToneSettings& tone) const {
    const Impl& r = *impl_;
    std::vector<Pixel> sums;
    int passes = 0;
    {
        const std::lock_guard lock(r.mutex);
        if (r.shownPasses == 0) {
            return {};
        }
        sums = r.shown;
        passes = r.shownPasses;
    }
    const float scale = 1.0F / static_cast<float>(passes);
    const PreparedScene::Impl& prepared = r.scene->Get();
    const bool transparent = prepared.scene.backdrop == Backdrop::Transparent;
    const auto factsOf = [&](const auto& lightOf, const auto& squaresOf, bool colored) {
        std::vector<PixelFacts> facts(sums.size());
        std::transform(sums.begin(), sums.end(), facts.begin(), [&](const Pixel& pixel) {
            const Vec3f light = lightOf(pixel) * scale;
            const float mean = Luminance(light);
            // With a single pass nothing is known about the grain, so it could be anything.
            const float variance = passes < 2 ? mean * mean : std::max(0.0F, squaresOf(pixel) * scale - mean * mean) / static_cast<float>(passes - 1);
            return PixelFacts{light, variance, colored ? pixel.color * scale : kWhite, pixel.normal * scale};
        });
        return facts;
    };
    std::vector<PixelFacts> facts = factsOf([](const Pixel& p) { return p.light; }, [](const Pixel& p) { return p.squares; }, true);
    if (!tone.smooth || !Denoise(facts, r.size.width, r.size.height)) {
        RemoveDots(facts, r.size.width, r.size.height, passes);
        if (tone.smooth) {
            RemoveGrain(facts, r.size.width, r.size.height);
        }
    }
    if (tone.smooth) {
        // The backdrop is grainy in the shadow on an invisible floor, and where glass shows it.
        if ((prepared.scene.ground == Ground::Shadow || prepared.hasGlass) && prepared.scene.backdrop != Backdrop::Surroundings) {
            const auto shades = factsOf([transparent](const Pixel& p) { return transparent ? kWhite * p.opacity : p.backdrop; },
                                        [](const Pixel& p) { return p.shadeSquares; }, false);
            auto smooth = shades;
            if (!Denoise(smooth, r.size.width, r.size.height)) {
                RemoveGrain(smooth, r.size.width, r.size.height);
            }
            for (std::size_t i = 0; i < sums.size(); ++i) {
                if (transparent) {
                    sums[i].opacity = smooth[i].light.x / scale;
                } else {
                    sums[i].backdrop = smooth[i].light / scale;
                }
            }
        }
    }
    ToneSettings used = tone;
    if (tone.automatic) {
        std::vector<std::pair<float, float>> seen(sums.size());
        std::transform(sums.begin(), sums.end(), facts.begin(), seen.begin(),
                       [scale](const Pixel& sum, const PixelFacts& fact) { return std::pair{Luminance(fact.light), sum.opacity * scale}; });
        used.exposure += ExposureFor(seen);
    }
    Picture picture{r.size.width, r.size.height, {}};
    picture.rgba.resize(4 * sums.size());
    for (std::size_t i = 0; i < sums.size(); ++i) {
        Vec3f c = WithTone(facts[i].light, used) + sums[i].backdrop * scale;
        const float opacity = transparent ? std::clamp(sums[i].opacity * scale, 0.0F, 1.0F) : 1.0F;
        if (transparent) {
            c = opacity > 0.0F ? c / opacity : Vec3f{};
        }
        const auto toByte = [](float v) { return static_cast<std::uint8_t>(std::clamp(v, 0.0F, 1.0F) * 255.0F + 0.5F); };
        picture.rgba[4 * i] = toByte(LinearToSrgb(std::max(0.0F, c.x)));
        picture.rgba[4 * i + 1] = toByte(LinearToSrgb(std::max(0.0F, c.y)));
        picture.rgba[4 * i + 2] = toByte(LinearToSrgb(std::max(0.0F, c.z)));
        picture.rgba[4 * i + 3] = toByte(opacity);
    }
    return picture;
}

std::optional<Picture> RenderPicture(std::shared_ptr<const PreparedScene> scene, const Camera& camera, RenderSize size, int passes,
                                     const ToneSettings& tone, const std::atomic<bool>* cancel, const std::function<void(int)>& progress) {
    Renderer renderer;
    renderer.Start(std::move(scene), camera, size, passes);
    int reported = -1;
    while (renderer.IsRunning()) {
        if (cancel && *cancel) {
            return std::nullopt;
        }
        if (progress && renderer.PassesDone() != reported) {
            reported = renderer.PassesDone();
            progress(reported);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    renderer.Wait();
    if (cancel && *cancel) {
        return std::nullopt;
    }
    return renderer.Snapshot(tone);
}

std::optional<PickedFace> PickInPicture(const PreparedScene& scene, const Camera& camera, double aspect, double x, double y) {
    const PreparedScene::Impl& prepared = scene.Get();
    Camera sharp = camera;
    sharp.aperture = 0.0F;
    const Lens lens(sharp, static_cast<float>(aspect), prepared.geometry->Radius());
    const Ray ray = lens.Toward(static_cast<float>(2.0 * x - 1.0), static_cast<float>(1.0 - 2.0 * y), {0.5F, 0.5F});
    const Hit hit = prepared.geometry->FirstHit(ray, kFar);
    if (!hit.found) {
        return std::nullopt;
    }
    const auto place = prepared.geometry->PlaceOf(ray, hit);
    return PickedFace{prepared.geometry->MeshAt(place.mesh).bodyId, place.face, place.point, lens.Depth(place.point)};
}

} // namespace spark3d::render
