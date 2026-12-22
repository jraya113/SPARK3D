#include "ray_tree.hpp"

#include "geometry.hpp"

#ifdef SPARK3D_HAS_EMBREE
#include <embree4/rtcore.h>
#endif

#include <algorithm>
#include <utility>

namespace spark3d::render {

#ifdef SPARK3D_HAS_EMBREE

struct RayTree::Impl {
    RTCDevice device = nullptr;
    RTCScene scene = nullptr;

    Impl() = default;
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;
    ~Impl() {
        if (scene) {
            rtcReleaseScene(scene);
        }
        if (device) {
            rtcReleaseDevice(device);
        }
    }
};

std::unique_ptr<RayTree> RayTree::Make(const std::vector<std::array<Vec3f, 3>>& triangles) {
    auto impl = std::make_unique<Impl>();
    impl->device = rtcNewDevice(nullptr);
    if (!impl->device) {
        return nullptr;
    }
    impl->scene = rtcNewScene(impl->device);
    // Without this, rays slip through between two triangles now and then.
    rtcSetSceneFlags(impl->scene, RTC_SCENE_FLAG_ROBUST);
    const RTCGeometry geometry = rtcNewGeometry(impl->device, RTC_GEOMETRY_TYPE_TRIANGLE);
    auto* corners = static_cast<float*>(rtcSetNewGeometryBuffer(geometry, RTC_BUFFER_TYPE_VERTEX, 0, RTC_FORMAT_FLOAT3,
                                                                3 * sizeof(float), 3 * triangles.size()));
    auto* order = static_cast<unsigned*>(rtcSetNewGeometryBuffer(geometry, RTC_BUFFER_TYPE_INDEX, 0, RTC_FORMAT_UINT3,
                                                                 3 * sizeof(unsigned), triangles.size()));
    if (corners && order) {
        for (const auto& triangle : triangles) {
            for (const Vec3f& corner : triangle) {
                *corners++ = corner.x;
                *corners++ = corner.y;
                *corners++ = corner.z;
            }
        }
        for (unsigned i = 0; i < 3 * triangles.size(); ++i) {
            order[i] = i;
        }
        rtcCommitGeometry(geometry);
        rtcAttachGeometryByID(impl->scene, geometry, 0);
    }
    rtcReleaseGeometry(geometry); // The scene keeps it.
    rtcCommitScene(impl->scene);
    if (rtcGetDeviceError(impl->device) != RTC_ERROR_NONE) {
        return nullptr;
    }
    return std::unique_ptr<RayTree>(new RayTree(std::move(impl)));
}

namespace {

RTCRay ToEmbree(const Ray& ray, float limit) {
    RTCRay r{};
    r.org_x = ray.from.x;
    r.org_y = ray.from.y;
    r.org_z = ray.from.z;
    r.dir_x = ray.direction.x;
    r.dir_y = ray.direction.y;
    r.dir_z = ray.direction.z;
    r.tnear = std::numeric_limits<float>::min(); // A surface at distance 0 doesn't count.
    r.tfar = limit;
    r.mask = ~0U;
    return r;
}

} // namespace

Hit RayTree::FirstHit(const Ray& ray, float limit) const {
    RTCRayHit found{};
    found.ray = ToEmbree(ray, limit);
    found.hit.geomID = RTC_INVALID_GEOMETRY_ID;
    rtcIntersect1(impl_->scene, &found);
    Hit hit;
    hit.distance = limit;
    if (found.hit.geomID != RTC_INVALID_GEOMETRY_ID) {
        hit = {found.ray.tfar, found.hit.u, found.hit.v, found.hit.primID, true};
    }
    return hit;
}

bool RayTree::IsBlocked(const Ray& ray, float limit) const {
    RTCRay r = ToEmbree(ray, limit);
    rtcOccluded1(impl_->scene, &r);
    return r.tfar < 0.0F;
}

#else

struct RayTree::Impl {};

std::unique_ptr<RayTree> RayTree::Make(const std::vector<std::array<Vec3f, 3>>& /*triangles*/) {
    return nullptr;
}
Hit RayTree::FirstHit(const Ray& /*ray*/, float /*limit*/) const {
    return {};
}
bool RayTree::IsBlocked(const Ray& /*ray*/, float /*limit*/) const {
    return false;
}

#endif

RayTree::RayTree(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
RayTree::~RayTree() = default;

} // namespace spark3d::render
