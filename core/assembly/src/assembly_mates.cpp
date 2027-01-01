#include "assembly_engine_impl.hpp"

#include <gp_Ax1.hxx>
#include <gp_Ax2.hxx>
#include <gp_Dir.hxx>
#include <gp_Mat.hxx>
#include <gp_Pnt.hxx>
#include <gp_Quaternion.hxx>
#include <gp_Vec.hxx>
#include <gp_XYZ.hxx>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>
#include <string>
#include <string_view>
#include <vector>

// Joints and mates, and how they move the parts.
namespace spark3d::assembly {

namespace {

int JointDofCost(JointType type) {
    switch (type) {
    case JointType::Rigid:       return 6;
    case JointType::Rotational:  return 5;
    case JointType::Slider:      return 5;
    case JointType::Cylindrical: return 4;
    }
    return 6;
}

int MateDofCost(MateType type) {
    switch (type) {
    case MateType::Mate:    return 3;
    case MateType::Flush:   return 3;
    case MateType::Angle:   return 1;
    case MateType::Tangent: return 1;
    }
    return 1;
}

Transform3D FromGpTrsf(const gp_Trsf& trsf) {
    // Inverse of ToGpTrsf: the rotation is Rz * Ry * Rx.
    const gp_Mat m = trsf.VectorialPart();
    const gp_XYZ& t = trsf.TranslationPart();
    double rx = 0.0;
    double rz = 0.0;
    const double ry = std::asin(std::clamp(-m.Value(3, 1), -1.0, 1.0));
    if (std::abs(m.Value(3, 1)) < 1.0 - 1.0e-12) {
        rx = std::atan2(m.Value(3, 2), m.Value(3, 3));
        rz = std::atan2(m.Value(2, 1), m.Value(1, 1));
    } else {
        rz = std::atan2(-m.Value(1, 2), m.Value(2, 2)); // rx and rz share an axis here
    }
    return {{t.X(), t.Y(), t.Z()}, {rx / kDegToRad, ry / kDegToRad, rz / kDegToRad}};
}

constexpr double kAngularTol = 1.0e-7; // rad

gp_Dir AnyPerpendicular(const gp_Dir& d) {
    return gp_Ax2(gp_Pnt(), d).XDirection();
}

/// Rotation about `pivot` that turns `from` towards `to`, stopping `gap` radians short.
gp_Trsf RotateTowards(const gp_Pnt& pivot, const gp_Dir& from, const gp_Dir& to, double gap = 0.0) {
    const double angle = from.Angle(to);
    gp_Trsf rotation;
    if (std::abs(angle - gap) <= kAngularTol * 0.1) {
        return rotation;
    }
    const bool parallel = angle < 1.0e-9 || angle > kPi - 1.0e-9;
    const gp_Dir axis = parallel ? AnyPerpendicular(from) : from.Crossed(to);
    rotation.SetRotation(gp_Ax1(pivot, axis), angle - gap);
    return rotation;
}

gp_Trsf Translation(const gp_Vec& v) {
    gp_Trsf t;
    t.SetTranslation(v);
    return t;
}

/// How far a constraint is from being met.
struct Mismatch {
    double linear = 0.0;
    double angular = 0.0;

    [[nodiscard]] bool Ok() const { return linear <= kLinearTol && angular <= kAngularTol * 10.0; }
};

/// One constraint, seen from the part that will move.
struct SolverConstraint {
    const AssemblyConstraint* source = nullptr;
    std::string moving;
    std::string fixed;
    kernel::Axis3 movingAxis{};
    kernel::Axis3 fixedAxis{};
    bool canMove = true;
    bool locked = false;     // `relative` holds the pose to keep
    gp_Trsf relative;        // moving part relative to the fixed one, for Rigid and Slider

    [[nodiscard]] bool KeepsRotation() const {
        return source->isJoint && (source->jointType == JointType::Rigid ||
                                   source->jointType == JointType::Slider);
    }
    [[nodiscard]] bool SlidesAlongAxis() const {
        return source->isJoint && (source->jointType == JointType::Slider ||
                                   source->jointType == JointType::Cylindrical);
    }
};

using Poses = std::map<std::string, gp_Trsf>;

gp_Ax1 ToWorld(const kernel::Axis3& axis, const gp_Trsf& pose) {
    const gp_Ax1 local(gp_Pnt(axis.origin.x, axis.origin.y, axis.origin.z),
                       gp_Dir(axis.direction.x, axis.direction.y, axis.direction.z));
    return local.Transformed(pose);
}

/// Translation still needed to bring the moving axis into place.
gp_Vec MissingTranslation(const SolverConstraint& c, const gp_Ax1& moving, const gp_Ax1& fixed) {
    const gp_Vec gap(moving.Location(), fixed.Location());
    const gp_Vec along(fixed.Direction());
    if (!c.source->isJoint) {
        if (c.source->mateType == MateType::Angle) {
            return gp_Vec();
        }
        return along * (gap.Dot(along) + c.source->value); // planes only fix the normal distance
    }
    return c.SlidesAlongAxis() ? gap - along * gap.Dot(along) : gap;
}

gp_Dir TargetDirection(const SolverConstraint& c, const gp_Ax1& fixed) {
    const bool opposed = !c.source->isJoint && c.source->mateType == MateType::Mate;
    return opposed ? fixed.Direction().Reversed() : fixed.Direction();
}

double TargetAngle(const SolverConstraint& c) {
    const bool isAngle = !c.source->isJoint && c.source->mateType == MateType::Angle;
    return isAngle ? std::abs(c.source->value) * kDegToRad : 0.0;
}

Mismatch Measure(const SolverConstraint& c, const Poses& poses) {
    const gp_Trsf& movingPose = poses.at(c.moving);
    const gp_Trsf& fixedPose = poses.at(c.fixed);
    const gp_Ax1 moving = ToWorld(c.movingAxis, movingPose);
    const gp_Ax1 fixed = ToWorld(c.fixedAxis, fixedPose);
    Mismatch m;
    m.linear = MissingTranslation(c, moving, fixed).Magnitude();
    m.angular = std::abs(moving.Direction().Angle(TargetDirection(c, fixed)) - TargetAngle(c));
    if (c.locked) {
        const gp_Trsf drift = (fixedPose * c.relative).Inverted() * movingPose;
        gp_Vec axis;
        double angle = 0.0;
        drift.GetRotation().GetVectorAndAngle(axis, angle);
        m.angular = std::max(m.angular, std::min(std::abs(angle), 2.0 * kPi - std::abs(angle)));
    }
    return m;
}

void Apply(SolverConstraint& c, Poses& poses) {
    gp_Trsf& pose = poses.at(c.moving);
    const gp_Trsf& fixedPose = poses.at(c.fixed);
    if (c.locked) {
        // Restore the rotation that the joint keeps, leaving the part where it is.
        gp_Trsf target = fixedPose * c.relative;
        target.SetTranslationPart(gp_Vec(pose.TranslationPart()));
        pose = target;
    }
    const gp_Ax1 fixed = ToWorld(c.fixedAxis, fixedPose);
    gp_Ax1 moving = ToWorld(c.movingAxis, pose);
    pose = RotateTowards(moving.Location(), moving.Direction(), TargetDirection(c, fixed),
                         TargetAngle(c)) * pose;
    moving = ToWorld(c.movingAxis, pose);
    pose = Translation(MissingTranslation(c, moving, fixed)) * pose;
    if (c.KeepsRotation() && !c.locked) {
        c.relative = fixedPose.Inverted() * pose;
        c.locked = true;
    }
}

} // namespace

void AssemblyEngine::AddJoint(
    const std::string& id,
    JointType type,
    const std::string& instanceA,
    const std::string& instanceB,
    const kernel::Axis3& axisA,
    const kernel::Axis3& axisB) {
    impl_->constraints.push_back({id, true, type, MateType::Mate, instanceA, instanceB, axisA, axisB, 0.0});
}

void AssemblyEngine::AddMate(
    const std::string& id,
    MateType type,
    const std::string& instanceA,
    const std::string& instanceB,
    const kernel::Axis3& axisA,
    const kernel::Axis3& axisB,
    double value) {
    impl_->constraints.push_back({id, false, JointType::Rigid, type, instanceA, instanceB, axisA, axisB, value});
}

int AssemblyEngine::ComputeRemainingDof() const {
    std::map<std::string, int> dof;
    for (const auto& [id, inst] : impl_->instances) {
        dof[id] = inst.grounded ? 0 : 6;
    }
    for (const auto& c : impl_->constraints) {
        const auto itA = dof.find(c.instanceA);
        const auto itB = dof.find(c.instanceB);
        if (itA == dof.end() || itB == dof.end()) {
            continue;
        }
        const int cost = c.isJoint ? JointDofCost(c.jointType) : MateDofCost(c.mateType);
        const auto instBIt = impl_->instances.find(c.instanceB);
        const bool bGrounded = (instBIt != impl_->instances.end() && instBIt->second.grounded);
        if (!bGrounded) {
            itB->second = std::max(0, itB->second - cost);
        } else {
            itA->second = std::max(0, itA->second - cost);
        }
    }
    int total = 0;
    for (const auto& [id, d] : dof) {
        total += d;
    }
    return total;
}

SolveAssemblyResult AssemblyEngine::SolveConstraints() {
    SolveAssemblyResult res;
    res.totalRemainingDof = ComputeRemainingDof();
    const auto fail = [&res](const std::string& reason) {
        res.ok = false;
        res.message = reason + ":";
        for (const auto& id : res.failedConstraints) {
            res.message += " '" + id + "'";
        }
        return res;
    };

    // 1. Refuse what cannot be solved before moving anything.
    const auto isZero = [](const kernel::Vec3& v) {
        return v.x * v.x + v.y * v.y + v.z * v.z <= 1.0e-18;
    };
    for (const auto& c : impl_->constraints) {
        if (!impl_->instances.contains(c.instanceA) || !impl_->instances.contains(c.instanceB) ||
            c.instanceA == c.instanceB || isZero(c.axisA.direction) || isZero(c.axisB.direction)) {
            res.failedConstraints.push_back(c.id);
        }
    }
    if (!res.failedConstraints.empty()) {
        return fail("Constraints need two different existing parts and valid axes");
    }
    for (const auto& c : impl_->constraints) {
        if (!c.isJoint && (c.mateType == MateType::Tangent ||
                           (c.mateType == MateType::Angle && std::abs(c.value) > 180.0))) {
            res.failedConstraints.push_back(c.id);
        }
    }
    if (!res.failedConstraints.empty()) {
        return fail("Not supported yet (tangent mates, and angles above 180 degrees)");
    }

    // 2. In each pair, the part further from the ground moves.
    const auto distance = impl_->DistanceFromGround();
    const auto distanceOf = [&distance](const std::string& id) {
        const auto it = distance.find(id);
        return it == distance.end() ? std::numeric_limits<int>::max() : it->second;
    };
    std::vector<SolverConstraint> solver;
    solver.reserve(impl_->constraints.size());
    for (const auto& c : impl_->constraints) {
        SolverConstraint sc;
        sc.source = &c;
        const bool moveA = distanceOf(c.instanceA) > distanceOf(c.instanceB);
        sc.moving = moveA ? c.instanceA : c.instanceB;
        sc.fixed = moveA ? c.instanceB : c.instanceA;
        sc.movingAxis = moveA ? c.axisA : c.axisB;
        sc.fixedAxis = moveA ? c.axisB : c.axisA;
        sc.canMove = !impl_->instances.at(sc.moving).grounded;
        solver.push_back(sc);
    }
    std::stable_sort(solver.begin(), solver.end(), [&](const auto& a, const auto& b) {
        return distanceOf(a.moving) < distanceOf(b.moving);
    });

    // 3. Meet the constraints one by one, and repeat while meeting one disturbs another.
    Poses poses;
    for (const auto& [id, inst] : impl_->instances) {
        poses[id] = ToGpTrsf(inst.transform);
    }
    constexpr int kMaxPasses = 200;
    bool solved = false;
    for (int pass = 0; pass < kMaxPasses && !solved; ++pass) {
        for (auto& c : solver) {
            if (c.canMove && (!Measure(c, poses).Ok() || (c.KeepsRotation() && !c.locked))) {
                Apply(c, poses);
            }
        }
        solved = std::all_of(solver.begin(), solver.end(), [&](const auto& c) {
            return Measure(c, poses).Ok();
        });
    }
    if (!solved) {
        for (const auto& c : solver) {
            if (!Measure(c, poses).Ok()) {
                res.failedConstraints.push_back(c.source->id);
            }
        }
        return fail("These constraints cannot be met together with the others");
    }

    for (const auto& c : solver) {
        if (c.canMove) {
            SetInstanceTransform(c.moving, FromGpTrsf(poses.at(c.moving)));
        }
    }
    res.ok = true;
    res.constrainedPairs = static_cast<int>(solver.size());
    res.message = "Solved " + std::to_string(res.constrainedPairs) +
                  " constraint(s); remaining DOF = " + std::to_string(res.totalRemainingDof);
    return res;
}

kernel::Result<bool> AssemblyEngine::AlignFaceToFace(
    std::string_view movingInstanceId,
    const kernel::Vec3& movingPoint,
    const kernel::Vec3& movingNormal,
    const kernel::Vec3& targetPoint,
    const kernel::Vec3& targetNormal,
    bool flip) {
    const auto tfOpt = GetInstanceTransform(movingInstanceId);
    if (!tfOpt) {
        return kernel::Result<bool>::Failure("AlignFaceToFace: unknown instance ID");
    }
    try {
        const gp_Pnt from(movingPoint.x, movingPoint.y, movingPoint.z);
        const gp_Pnt to(targetPoint.x, targetPoint.y, targetPoint.z);
        const gp_Dir fromDir(movingNormal.x, movingNormal.y, movingNormal.z);
        gp_Dir toDir(targetNormal.x, targetNormal.y, targetNormal.z);
        if (flip) {
            toDir.Reverse();
        }
        const gp_Trsf pose = Translation(gp_Vec(from, to)) * RotateTowards(from, fromDir, toDir) *
                             ToGpTrsf(*tfOpt);
        return SetInstanceTransform(movingInstanceId, FromGpTrsf(pose));
    } catch (const Standard_Failure&) {
        return kernel::Result<bool>::Failure("AlignFaceToFace: normals must not be zero");
    }
}

kernel::Result<bool> AssemblyEngine::AlignAxisToAxis(
    std::string_view movingInstanceId,
    const kernel::Axis3& movingAxis,
    const kernel::Axis3& targetAxis) {
    return AlignFaceToFace(
        movingInstanceId,
        movingAxis.origin,
        movingAxis.direction,
        targetAxis.origin,
        targetAxis.direction,
        false);
}

} // namespace spark3d::assembly
