#pragma once

#include "spark3d/render/scene.hpp"

#include <atomic>
#include <functional>
#include <memory>
#include <optional>

namespace spark3d::render {

/// A scene that is ready for rays. It never changes, so several renderings can share it.
class PreparedScene {
public:
    explicit PreparedScene(Scene scene);
    /// Reuses what `earlier` has worked out for the same meshes and for the same light.
    PreparedScene(Scene scene, const PreparedScene& earlier);
    ~PreparedScene();

    PreparedScene(const PreparedScene&) = delete;
    PreparedScene& operator=(const PreparedScene&) = delete;

    struct Impl;
    [[nodiscard]] const Impl& Get() const noexcept { return *impl_; }

private:
    std::unique_ptr<Impl> impl_;
};

struct RenderSize {
    int width = 960;
    int height = 640;
};

struct ToneSettings {
    Tone tone = Tone::Natural;
    float exposure = 0.0F; // In stops: each one doubles the brightness
    bool smooth = true;    // Averages the grain away where that loses no detail
    bool automatic = false; // Finds the brightness by itself, as the eye does. `exposure` is added to it

    friend bool operator==(const ToneSettings&, const ToneSettings&) = default;
};

/// Makes a picture by following light through the scene, on all processor cores but one. The picture is
/// grainy at first and gets cleaner with every pass.
class Renderer {
public:
    Renderer();
    ~Renderer(); // Stops

    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    /// Starts from the beginning and returns at once. `passes` is how often each pixel is sampled.
    void Start(std::shared_ptr<const PreparedScene> scene, const Camera& camera, RenderSize size, int passes);
    /// Returns when no thread works on the picture any more. The picture stays.
    void Stop();
    /// Waits until all passes are done.
    void Wait();

    [[nodiscard]] int PassesDone() const noexcept;
    [[nodiscard]] int PassesWanted() const noexcept;
    [[nodiscard]] bool IsRunning() const noexcept;

    /// The picture as it is now. Empty before the first pass is done.
    [[nodiscard]] Picture Snapshot(const ToneSettings& tone) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// Renders one picture and returns it when it is done. `progress` gets the finished passes, on
/// the calling thread. Empty when `cancel` was set.
[[nodiscard]] std::optional<Picture> RenderPicture(
    std::shared_ptr<const PreparedScene> scene, const Camera& camera, RenderSize size, int passes,
    const ToneSettings& tone, const std::atomic<bool>* cancel = nullptr,
    const std::function<void(int)>& progress = {});

/// What a point of the picture shows.
struct PickedFace {
    std::string bodyId;
    int face = 0;
    Vec3f point;
    float distance = 0.0F; // Along the view direction, for focusing
};

/// `x` and `y` run from 0 to 1, from the top left. Empty where there is no body.
[[nodiscard]] std::optional<PickedFace> PickInPicture(
    const PreparedScene& scene, const Camera& camera, double aspect, double x, double y);

} // namespace spark3d::render
