#include "spark3d/bim/constraint_solver.hpp"

#include <algorithm>
#include <cmath>

namespace spark3d::bim {

Result<Vec3> BimConstraintSolver::TrimJoinWallsToCorner(
    IfcDocument& doc,
    std::string_view wallAId,
    std::string_view wallBId) {
    auto a = doc.FindElement(wallAId);
    auto b = doc.FindElement(wallBId);
    if (!a || !b) {
        return Result<Vec3>::Failure("One or both walls not found.");
    }
    if (a->type != IfcElementType::Wall || b->type != IfcElementType::Wall) {
        return Result<Vec3>::Failure("Trim/Join requires two Wall elements.");
    }
    const bool aAlongX = a->bounds.SizeX() >= a->bounds.SizeY();
    const bool bAlongX = b->bounds.SizeX() >= b->bounds.SizeY();
    if (aAlongX == bAlongX) {
        return Result<Vec3>::Failure("Walls must be perpendicular to trim/join at a corner.");
    }

    IfcElement& wx = aAlongX ? *a : *b;
    IfcElement& wy = aAlongX ? *b : *a;
    const double ix = wy.bounds.Center().x;
    const double iy = wx.bounds.Center().y;
    const double halfTx = wx.bounds.SizeY() * 0.5;
    const double halfTy = wy.bounds.SizeX() * 0.5;

    // Extend or trim the closer endpoint of wx to align with wy's outer edge
    if (std::abs(wx.bounds.min.x - ix) < std::abs(wx.bounds.max.x - ix)) {
        wx.bounds.min.x = ix - halfTy;
    } else {
        wx.bounds.max.x = ix + halfTy;
    }
    // Extend or trim the closer endpoint of wy to align with wx's outer edge
    if (std::abs(wy.bounds.min.y - iy) < std::abs(wy.bounds.max.y - iy)) {
        wy.bounds.min.y = iy - halfTx;
    } else {
        wy.bounds.max.y = iy + halfTx;
    }

    (void)doc.UpdateElement(wx);
    (void)doc.UpdateElement(wy);
    return Result<Vec3>::Success({ix, iy, wx.bounds.min.z});
}

Result<int> BimConstraintSolver::SolveEqualSpacing(
    IfcDocument& doc,
    const std::vector<std::string>& elementIds,
    ConstraintAxis axis) {
    if (elementIds.size() < 3) {
        return Result<int>::Failure("Equal spacing (EQ) requires at least 3 elements.");
    }
    std::vector<IfcElement> els;
    els.reserve(elementIds.size());
    for (const auto& id : elementIds) {
        auto el = doc.FindElement(id);
        if (!el) return Result<int>::Failure("Element not found: " + id);
        els.push_back(*el);
    }

    auto getC = [&](const IfcElement& e) {
        const auto c = e.bounds.Center();
        if (axis == ConstraintAxis::X) return c.x;
        if (axis == ConstraintAxis::Y) return c.y;
        return c.z;
    };
    const double c0 = getC(els.front());
    const double cN = getC(els.back());
    const double step = (cN - c0) / static_cast<double>(els.size() - 1);

    int moved = 0;
    for (std::size_t i = 1; i + 1 < els.size(); ++i) {
        const double target = c0 + step * static_cast<double>(i);
        const double delta = target - getC(els[i]);
        if (std::abs(delta) < 1e-6) continue;
        if (axis == ConstraintAxis::X) { els[i].bounds.min.x += delta; els[i].bounds.max.x += delta; }
        else if (axis == ConstraintAxis::Y) { els[i].bounds.min.y += delta; els[i].bounds.max.y += delta; }
        else { els[i].bounds.min.z += delta; els[i].bounds.max.z += delta; }
        (void)doc.UpdateElement(els[i]);
        ++moved;
    }
    return Result<int>::Success(moved);
}

Result<bool> BimConstraintSolver::ApplyLockedOffset(
    IfcDocument& doc,
    std::string_view movingId,
    std::string_view anchorId,
    ConstraintAxis axis,
    double offsetM) {
    auto mv = doc.FindElement(movingId);
    const auto an = doc.FindElement(anchorId);
    if (!mv || !an) return Result<bool>::Failure("Moving or anchor element not found.");

    const auto mc = mv->bounds.Center();
    const auto ac = an->bounds.Center();
    double delta = 0.0;
    if (axis == ConstraintAxis::X) {
        delta = (ac.x + offsetM) - mc.x;
        mv->bounds.min.x += delta; mv->bounds.max.x += delta;
    } else if (axis == ConstraintAxis::Y) {
        delta = (ac.y + offsetM) - mc.y;
        mv->bounds.min.y += delta; mv->bounds.max.y += delta;
    } else {
        delta = (ac.z + offsetM) - mc.z;
        mv->bounds.min.z += delta; mv->bounds.max.z += delta;
    }
    return Result<bool>::Success(doc.UpdateElement(*mv));
}

} // namespace spark3d::bim
