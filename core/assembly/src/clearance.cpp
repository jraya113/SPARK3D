#include "spark3d/assembly/clearance.hpp"

#include "spark3d/assembly/contact.hpp"
#include "spark3d/kernel/mesh_shape.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepAlgoAPI_Common.hxx>
#include <BRepBndLib.hxx>
#include <BRepExtrema_DistShapeShape.hxx>
#include <BRepGProp.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <Standard_Failure.hxx>
#include <TopoDS_Shape.hxx>
#include <gp_Pnt.hxx>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <optional>
#include <tuple>

namespace spark3d::assembly {

namespace {

constexpr double kTouching = 1.0e-5;    // mm
constexpr double kLeastVolume = 1.0e-6; // mm³. Less comes from rounding

kernel::Vec3 ToVec(const gp_Pnt& p) { return {p.X(), p.Y(), p.Z()}; }

struct Prepared {
    const CheckedPart* part = nullptr;
    TopoDS_Shape shape;
    Bnd_Box box;
    bool isMesh = false;
    std::shared_ptr<const ContactSurface> surface; // Made when it is needed
    std::string error;

    void NeedSurface() {
        if (!surface && error.empty()) {
            auto made = ContactSurface::Make(part->shape);
            surface = std::move(made.value);
            error = std::move(made.error);
        }
    }
};

/// The part of the room that both take, when there is any.
void MeasureOverlap(PairCheck& pair, const TopoDS_Shape& a, const TopoDS_Shape& b) {
    BRepAlgoAPI_Common common(a, b);
    if (!common.IsDone() || common.Shape().IsNull()) {
        return;
    }
    GProp_GProps mass;
    BRepGProp::VolumeProperties(common.Shape(), mass);
    if (const double volume = std::abs(mass.Mass()); volume > kLeastVolume) {
        pair.state = PairState::Overlap;
        pair.volume = volume;
        pair.overlap = kernel::FromOcctShape(common.Shape());
        pair.atA = pair.atB = ToVec(mass.CentreOfMass());
    }
}

/// Nothing when the parts are far enough apart.
std::optional<PairCheck> Check(Prepared& a, Prepared& b, double least) {
    PairCheck pair;
    pair.a = a.part->id;
    pair.b = b.part->id;
    a.NeedSurface();
    b.NeedSurface();
    if (!a.surface || !b.surface) {
        pair.state = PairState::NotChecked;
        pair.note = a.surface ? b.error : a.error;
        return pair;
    }
    // The triangles are close to the real surfaces, so they rule out most pairs quickly.
    const bool overlaps = FindOverlap(*a.surface, {}, *b.surface, {}).has_value();
    const double unsure = a.surface->Deviation() + b.surface->Deviation();
    const auto gap = FindGap(*a.surface, {}, *b.surface, {}, least + unsure + 1.0e-3);
    if (!overlaps && !gap) {
        return std::nullopt;
    }
    if (gap) {
        pair.distance = gap->distance;
        pair.atA = gap->atA;
        pair.atB = gap->atB;
    }
    if (a.isMesh || b.isMesh) {
        if (overlaps) {
            pair.state = PairState::Overlap;
            pair.distance = 0.0;
        } else if (pair.distance > std::max(least - kTouching, kTouching)) {
            return std::nullopt;
        } else {
            pair.state = pair.distance <= kTouching ? PairState::Touch : PairState::TooClose;
        }
        return pair;
    }
    if (!overlaps) {
        BRepExtrema_DistShapeShape nearest(a.shape, b.shape);
        if (!nearest.IsDone() || nearest.NbSolution() == 0) {
            pair.state = PairState::NotChecked;
            pair.note = "The distance could not be measured";
            return pair;
        }
        pair.distance = nearest.Value();
        pair.atA = ToVec(nearest.PointOnShape1(1));
        pair.atB = ToVec(nearest.PointOnShape2(1));
        if (pair.distance > kTouching) {
            pair.state = PairState::TooClose;
            return pair.distance < least - kTouching ? std::optional(pair) : std::nullopt;
        }
    }
    pair.distance = 0.0;
    pair.state = PairState::Touch;
    try {
        MeasureOverlap(pair, a.shape, b.shape);
    } catch (const Standard_Failure&) {
        pair.volume = 0.0;
    }
    if (overlaps && pair.volume == 0.0) {
        pair.state = PairState::Overlap; // The surfaces are sure, only the size of it is not known.
    }
    return pair;
}

} // namespace

std::pair<std::string, std::string> PairKey(const std::string& a, const std::string& b) {
    return a < b ? std::pair(a, b) : std::pair(b, a);
}

ClearanceReport CheckClearances(const std::vector<CheckedPart>& parts, const ClearanceOptions& options,
                                const std::function<bool(double)>& goesOn) {
    ClearanceReport report;
    const double least = std::max(0.0, options.least);
    std::vector<Prepared> all;
    for (const auto& part : parts) {
        Prepared one;
        one.part = &part;
        if (!part.shape.IsNull()) {
            one.shape = kernel::OcctShape(part.shape);
            one.isMesh = kernel::IsMesh(part.shape);
            BRepBndLib::AddOptimal(one.shape, one.box, false, false);
        }
        if (!one.box.IsVoid()) {
            all.push_back(std::move(one));
        }
    }
    std::vector<std::pair<std::size_t, std::size_t>> near;
    for (std::size_t i = 0; i < all.size(); ++i) {
        for (std::size_t j = i + 1; j < all.size(); ++j) {
            if (all[i].box.Distance(all[j].box) <= least + kTouching &&
                !options.ignored.contains(PairKey(all[i].part->id, all[j].part->id))) {
                near.emplace_back(i, j);
            }
        }
    }
    for (const auto& [i, j] : near) {
        if (goesOn && !goesOn(static_cast<double>(report.checked) / static_cast<double>(near.size()))) {
            report.wasStopped = true;
            break;
        }
        std::optional<PairCheck> pair;
        try {
            pair = Check(all[i], all[j], least);
        } catch (const Standard_Failure& ex) {
            pair = PairCheck{};
            pair->a = all[i].part->id;
            pair->b = all[j].part->id;
            pair->state = PairState::NotChecked;
            pair->note = ex.what() ? ex.what() : "geometry kernel error";
        }
        ++report.checked;
        if (pair && (pair->state != PairState::Touch || options.withTouching)) {
            report.pairs.push_back(std::move(*pair));
        }
    }
    std::stable_sort(report.pairs.begin(), report.pairs.end(), [](const auto& a, const auto& b) {
        return std::tuple(a.state, -a.volume, a.distance) < std::tuple(b.state, -b.volume, b.distance);
    });
    return report;
}

} // namespace spark3d::assembly
