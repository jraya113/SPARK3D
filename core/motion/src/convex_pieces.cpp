#include "spark3d/motion/study_scene.hpp"

#include "spark3d/kernel/mesh_shape.hpp"

#define ENABLE_VHACD_IMPLEMENTATION 1
#include <VHACD.h>

#include <memory>

namespace spark3d::motion {

std::vector<std::vector<Vec3>> ConvexPieces(const kernel::Shape& shape) {
    constexpr std::uint32_t kMostPieces = 24;
    constexpr std::uint32_t kMostCorners = 48;
    const auto meshed = kernel::MeshFromShape(shape);
    if (!meshed || meshed.value.corners.empty()) {
        return {};
    }
    const auto mesh = kernel::JoinCorners(meshed.value);
    std::vector<double> points;
    points.reserve(mesh.points.size() * 3);
    for (const auto& p : mesh.points) {
        points.insert(points.end(), {p.x, p.y, p.z});
    }
    std::vector<std::uint32_t> corners;
    corners.reserve(mesh.corners.size() * 3);
    for (const auto& t : mesh.corners) {
        corners.insert(corners.end(), t.begin(), t.end());
    }
    const auto release = [](VHACD::IVHACD* tool) { tool->Release(); };
    const std::unique_ptr<VHACD::IVHACD, decltype(release)> tool(VHACD::CreateVHACD(), release);
    VHACD::IVHACD::Parameters wanted;
    wanted.m_maxConvexHulls = kMostPieces;
    wanted.m_maxNumVerticesPerCH = kMostCorners;
    wanted.m_resolution = 100000;
    wanted.m_minimumVolumePercentErrorAllowed = 2.0;
    wanted.m_asyncACD = false;
    std::vector<std::vector<Vec3>> out;
    if (!tool->Compute(points.data(), static_cast<std::uint32_t>(mesh.points.size()), corners.data(), static_cast<std::uint32_t>(mesh.corners.size()),
                       wanted)) {
        return out;
    }
    for (std::uint32_t i = 0; i < tool->GetNConvexHulls(); ++i) {
        VHACD::IVHACD::ConvexHull hull;
        if (!tool->GetConvexHull(i, hull)) {
            continue;
        }
        std::vector<Vec3> piece;
        piece.reserve(hull.m_points.size());
        for (const auto& p : hull.m_points) {
            piece.push_back({p.mX, p.mY, p.mZ});
        }
        out.push_back(std::move(piece));
    }
    return out;
}

} // namespace spark3d::motion
