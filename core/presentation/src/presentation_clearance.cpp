// Whether parts meet others on their way into place.
#include "spark3d/presentation/presentation_engine.hpp"

#include "spark3d/kernel/occt_shape.hpp"

#include <BRepAlgoAPI_Common.hxx>
#include <BRepBndLib.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <NCollection_List.hxx>
#include <Standard_Failure.hxx>
#include <TopLoc_Location.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>
#include <gp_Trsf.hxx>
#include <gp_Vec.hxx>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <map>
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <iomanip>
#include <map>
#include <random>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace spark3d::presentation {

namespace {

/// True when the solids share volume. Parts that only touch, such as a pin sliding in its
/// hole, share none.
bool Overlap(const TopoDS_Shape& a, const TopoDS_Shape& b) {
    NCollection_List<TopoDS_Shape> objects;
    objects.Append(a);
    NCollection_List<TopoDS_Shape> tools;
    tools.Append(b);
    BRepAlgoAPI_Common common;
    common.SetArguments(objects);
    common.SetTools(tools);
    common.SetNonDestructive(true); // The document uses these shapes too.
    common.Build();
    if (!common.IsDone()) {
        return true; // Unknown, so assume that the part is blocked.
    }
    GProp_GProps volume;
    GProp_GProps area;
    BRepGProp::VolumeProperties(common.Shape(), volume);
    BRepGProp::SurfaceProperties(common.Shape(), area);
    // Faces in contact can share a sliver as thin as the modelling tolerance. Twice the
    // volume over the area is the thickness of such a sliver.
    constexpr double kMinDepthMm = 1.0e-4;
    return area.Mass() > 0.0 && 2.0 * std::abs(volume.Mass()) / area.Mass() > kMinDepthMm;
}

kernel::Result<CollisionResult> MeasureClearance(
    const TopoDS_Shape& moving,
    const TopoDS_Shape& obstacle,
    const std::string& movingPartId,
    const std::string& obstaclePartId,
    double clearanceThreshold) {
    if (moving.IsNull() || obstacle.IsNull()) {
        return kernel::Result<CollisionResult>::Failure("CheckClearance: null input shape");
    }
    try {
        BRepExtrema_DistShapeShape distCalc(moving, obstacle);
        distCalc.Perform();
        if (!distCalc.IsDone() || distCalc.NbSolution() == 0) {
            return kernel::Result<CollisionResult>::Failure(
                "CheckClearance: BRepExtrema_DistShapeShape found no solution");
        }
        CollisionResult res;
        res.minClearance = distCalc.Value();
        res.movingPartId = movingPartId;
        res.obstaclePartId = obstaclePartId;
        constexpr double kContactTolMm = 1.0e-5;
        const bool meets = res.minClearance <= kContactTolMm;
        const bool overlaps = meets && Overlap(moving, obstacle);
        res.isContact = meets && !overlaps;
        res.hasCollision = overlaps || (clearanceThreshold > 0.0 &&
                                        res.minClearance < clearanceThreshold - kContactTolMm);

        const gp_Pnt p1 = distCalc.PointOnShape1(1);
        const gp_Pnt p2 = distCalc.PointOnShape2(1);
        res.nearestPointOnMoving = {p1.X(), p1.Y(), p1.Z()};
        res.nearestPointOnObstacle = {p2.X(), p2.Y(), p2.Z()};

        std::ostringstream oss;
        if (res.hasCollision) {
            oss << "Interference between '" << movingPartId << "' and '" << obstaclePartId
                << "' (clearance=" << res.minClearance << " mm)";
        } else if (res.isContact) {
            oss << "Contact without overlap between '" << movingPartId << "' and '"
                << obstaclePartId << "'";
        } else {
            oss << "Clear between '" << movingPartId << "' and '" << obstaclePartId
                << "' (clearance=" << res.minClearance << " mm)";
        }
        res.message = oss.str();
        return kernel::Result<CollisionResult>::Success(std::move(res));
    } catch (const Standard_Failure& ex) {
        return kernel::Result<CollisionResult>::Failure(
            std::string("CheckClearance failed: ") + (ex.what() ? ex.what() : "unknown"));
    }
}

/// A part prepared once for many clearance checks.
struct SweepPart {
    TopoDS_Shape shape;
    Bnd_Box box;
};

SweepPart MakeSweepPart(const kernel::Shape& shape) {
    SweepPart part;
    part.shape = kernel::OcctShape(shape);
    if (!part.shape.IsNull()) {
        BRepBndLib::Add(part.shape, part.box);
    }
    return part;
}

gp_Trsf Translation(const gp_Vec& offset) {
    gp_Trsf trsf;
    trsf.SetTranslation(offset);
    return trsf;
}

/// True when the boxes are further apart than `clearance`, so the parts must be as well.
bool BoxesClear(const Bnd_Box& a, const Bnd_Box& b, double clearance) {
    return a.IsVoid() || b.IsVoid() || a.Distance(b) > clearance;
}

bool IsCancelled(const std::atomic<bool>* cancelToken) {
    return cancelToken != nullptr && cancelToken->load();
}

/// True when `moving` runs into `obstacle` at any sampled position along `sweep`.
bool SweepIsBlocked(
    const SweepPart& moving,
    const SweepPart& obstacle,
    const gp_Vec& sweep,
    int samples,
    const std::atomic<bool>* cancelToken) {
    constexpr double kContactMm = 1.0e-3;
    if (moving.shape.IsNull() || obstacle.shape.IsNull()) {
        return false;
    }
    // One box around the whole path rules out most pairs without any exact geometry.
    Bnd_Box path = moving.box.Transformed(Translation(sweep / samples));
    path.Add(moving.box.Transformed(Translation(sweep)));
    if (BoxesClear(path, obstacle.box, kContactMm)) {
        return false;
    }
    for (int i = 1; i <= samples && !IsCancelled(cancelToken); ++i) {
        const gp_Trsf trsf = Translation(sweep * (static_cast<double>(i) / samples));
        if (BoxesClear(moving.box.Transformed(trsf), obstacle.box, kContactMm)) {
            continue;
        }
        try {
            const TopoDS_Shape moved = moving.shape.Moved(TopLoc_Location(trsf));
            const auto check = MeasureClearance(moved, obstacle.shape, {}, {}, 0.0);
            if (!check || check.value.hasCollision) {
                return true; // Also when unknown, so assume that the part is blocked.
            }
        } catch (const Standard_Failure&) {
            return true; // Unknown, so assume that the part is blocked.
        }
    }
    return false;
}

} // namespace

kernel::Result<CollisionResult> PresentationEngine::CheckClearance(
    const kernel::Shape& movingShape,
    const kernel::Shape& obstacleShape,
    const std::string& movingPartId,
    const std::string& obstaclePartId,
    double clearanceThreshold) {
    return MeasureClearance(
        kernel::OcctShape(movingShape), kernel::OcctShape(obstacleShape), movingPartId, obstaclePartId, clearanceThreshold);
}

std::vector<CollisionResult> PresentationEngine::CheckInsertionSweep(
    const kernel::Shape& movingShape,
    const std::string& movingPartId,
    const kernel::Vec3& direction,
    double distance,
    int samples,
    const std::map<std::string, kernel::Shape>& obstacles,
    double clearanceThreshold) {
    std::vector<CollisionResult> collisions;
    const double len = std::sqrt(
        direction.x * direction.x + direction.y * direction.y + direction.z * direction.z);
    if (len <= 1.0e-9 || samples <= 0) {
        return collisions;
    }
    const double dx = direction.x / len;
    const double dy = direction.y / len;
    const double dz = direction.z / len;

    const SweepPart moving = MakeSweepPart(movingShape);
    if (moving.shape.IsNull()) {
        return collisions;
    }
    std::vector<std::pair<std::string, SweepPart>> prepared;
    prepared.reserve(obstacles.size());
    for (const auto& [obsId, obsShape] : obstacles) {
        if (obsId != movingPartId) {
            prepared.emplace_back(obsId, MakeSweepPart(obsShape));
        }
    }

    for (int i = 1; i <= samples; ++i) {
        const double d = distance * (static_cast<double>(i) / samples);
        const gp_Trsf trsf = Translation(gp_Vec(dx * d, dy * d, dz * d));
        const TopoDS_Shape moved = moving.shape.Moved(TopLoc_Location(trsf));
        const Bnd_Box movedBox = moving.box.Transformed(trsf);
        for (const auto& [obsId, obstacle] : prepared) {
            if (BoxesClear(movedBox, obstacle.box, clearanceThreshold)) {
                continue;
            }
            const auto check = MeasureClearance(
                moved, obstacle.shape, movingPartId, obsId, clearanceThreshold);
            if (check && check.value.hasCollision) {
                CollisionResult hit = check.value;
                hit.sampleDistance = d;
                collisions.push_back(std::move(hit));
            }
        }
    }
    return collisions;
}

std::vector<std::string> PresentationEngine::AutoSequenceParts(
    const std::map<std::string, kernel::Shape>& parts,
    const kernel::Vec3& extractionDirection,
    double sweepDistance,
    int samples,
    const std::atomic<bool>* cancelToken) {
    std::vector<std::string> ids;
    std::vector<SweepPart> prepared;
    ids.reserve(parts.size());
    prepared.reserve(parts.size());
    for (const auto& [id, shape] : parts) {
        if (IsCancelled(cancelToken)) {
            return {};
        }
        ids.push_back(id);
        prepared.push_back(MakeSweepPart(shape));
    }

    gp_Vec sweep(extractionDirection.x, extractionDirection.y, extractionDirection.z);
    const bool canSweep = sweep.Magnitude() > 1.0e-9 && samples > 0;
    if (canSweep) {
        sweep = sweep.Normalized() * sweepDistance;
    }

    // Whether one part blocks another does not depend on which other parts remain, so each
    // pair is measured at most once.
    enum class Blocked : char { Unknown, No, Yes };
    const std::size_t count = ids.size();
    std::vector<Blocked> known(count * count, Blocked::Unknown);
    const auto isBlockedBy = [&](std::size_t moving, std::size_t obstacle) {
        Blocked& entry = known[moving * count + obstacle];
        if (entry == Blocked::Unknown) {
            const bool hit =
                canSweep && SweepIsBlocked(prepared[moving], prepared[obstacle], sweep, samples, cancelToken);
            entry = hit ? Blocked::Yes : Blocked::No;
        }
        return entry == Blocked::Yes;
    };

    std::vector<std::size_t> remaining;
    remaining.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        remaining.push_back(i);
    }
    std::vector<std::string> sequence;
    sequence.reserve(count);
    while (!remaining.empty()) {
        auto chosen = std::find_if(remaining.begin(), remaining.end(), [&](std::size_t candidate) {
            return std::none_of(remaining.begin(), remaining.end(), [&](std::size_t other) {
                return other != candidate && !IsCancelled(cancelToken) && isBlockedBy(candidate, other);
            });
        });
        if (IsCancelled(cancelToken)) {
            return {};
        }
        if (chosen == remaining.end()) {
            // Fall back to first remaining part if all paths remain blocked.
            chosen = remaining.begin();
        }
        sequence.push_back(ids[*chosen]);
        remaining.erase(chosen);
    }
    return sequence;
}

} // namespace spark3d::presentation
