#include "spark3d/sketch/sketch_solver.hpp"

#include <slvs.h>

#include <algorithm>
#include <unordered_map>
#include <vector>

namespace spark3d::sketch {

namespace {

constexpr Slvs_hGroup kDefaultGroup = 1;

SolveStatus MapStatus(int slvsResult) {
    switch (slvsResult) {
    case SLVS_RESULT_OKAY:
        return SolveStatus::Okay;
    case SLVS_RESULT_REDUNDANT_OKAY:
        return SolveStatus::RedundantOkay;
    case SLVS_RESULT_INCONSISTENT:
        return SolveStatus::Inconsistent;
    case SLVS_RESULT_DIDNT_CONVERGE:
        return SolveStatus::DidntConverge;
    case SLVS_RESULT_TOO_MANY_UNKNOWNS:
        return SolveStatus::TooManyUnknowns;
    default:
        return SolveStatus::Inconsistent;
    }
}

const char* StatusMessage(SolveStatus status) {
    switch (status) {
    case SolveStatus::Okay:
        return "Constraint system solved successfully";
    case SolveStatus::RedundantOkay:
        return "Constraint system solved (with redundant constraints)";
    case SolveStatus::Inconsistent:
        return "Constraint system is inconsistent / over-constrained";
    case SolveStatus::DidntConverge:
        return "Constraint solver failed to converge";
    case SolveStatus::TooManyUnknowns:
        return "Too many unknowns in constraint system";
    }
    return "Unknown solver status";
}

} // namespace

struct SketchSolver::Impl {
    Slvs_hParam nextParam = 1;
    Slvs_hEntity nextEntity = 1;
    Slvs_hConstraint nextConstraint = 1;

    std::vector<Slvs_Param> params;
    std::vector<Slvs_Entity> entities;
    std::vector<Slvs_Constraint> constraints;

    std::unordered_map<Slvs_hParam, std::size_t> paramIndex;
    std::unordered_map<Slvs_hEntity, std::size_t> entityIndex;

    Slvs_hParam AddParam(double value) {
        const Slvs_hParam h = nextParam++;
        paramIndex[h] = params.size();
        params.push_back(Slvs_MakeParam(h, kDefaultGroup, value));
        return h;
    }

    Slvs_hEntity PushEntity(const Slvs_Entity& e) {
        entityIndex[e.h] = entities.size();
        entities.push_back(e);
        return e.h;
    }

    double GetParam(Slvs_hParam h) const {
        const auto it = paramIndex.find(h);
        if (it == paramIndex.end()) {
            return 0.0;
        }
        return params[it->second].val;
    }

    void SetParam(Slvs_hParam h, double val) {
        const auto it = paramIndex.find(h);
        if (it != paramIndex.end()) {
            params[it->second].val = val;
        }
    }

    const Slvs_Entity* FindEntity(Slvs_hEntity h) const {
        const auto it = entityIndex.find(h);
        if (it == entityIndex.end()) {
            return nullptr;
        }
        return &entities[it->second];
    }

    bool IsPointEntity(Slvs_hEntity h) const {
        const Slvs_Entity* e = FindEntity(h);
        return e != nullptr &&
               (e->type == SLVS_E_POINT_IN_2D || e->type == SLVS_E_POINT_IN_3D);
    }

    Slvs_hEntity EnsureNormal2D(Slvs_hEntity workplane) {
        const Slvs_hEntity nh = nextEntity++;
        return PushEntity(Slvs_MakeNormal2d(nh, kDefaultGroup, workplane));
    }

    void Clear() {
        nextParam = 1;
        nextEntity = 1;
        nextConstraint = 1;
        params.clear();
        entities.clear();
        constraints.clear();
        paramIndex.clear();
        entityIndex.clear();
    }
};

SketchSolver::SketchSolver()
    : impl_(new Impl()) {}

SketchSolver::~SketchSolver() {
    delete impl_;
}

SketchSolver::SketchSolver(SketchSolver&& other) noexcept
    : impl_(other.impl_) {
    other.impl_ = nullptr;
}

SketchSolver& SketchSolver::operator=(SketchSolver&& other) noexcept {
    if (this != &other) {
        delete impl_;
        impl_ = other.impl_;
        other.impl_ = nullptr;
    }
    return *this;
}

void SketchSolver::Clear() {
    impl_->Clear();
}

EntityId SketchSolver::AddWorkplane(
    const kernel::Vec3& origin,
    const kernel::Vec3& uDir,
    const kernel::Vec3& vDir) {
    const EntityId originPt = AddPoint3D(origin.x, origin.y, origin.z);

    double qw = 1.0;
    double qx = 0.0;
    double qy = 0.0;
    double qz = 0.0;
    Slvs_MakeQuaternion(uDir.x, uDir.y, uDir.z, vDir.x, vDir.y, vDir.z, &qw, &qx, &qy, &qz);

    const Slvs_hParam pqw = impl_->AddParam(qw);
    const Slvs_hParam pqx = impl_->AddParam(qx);
    const Slvs_hParam pqy = impl_->AddParam(qy);
    const Slvs_hParam pqz = impl_->AddParam(qz);

    const Slvs_hEntity nh = impl_->nextEntity++;
    impl_->PushEntity(Slvs_MakeNormal3d(nh, kDefaultGroup, pqw, pqx, pqy, pqz));

    const Slvs_hEntity wh = impl_->nextEntity++;
    return impl_->PushEntity(Slvs_MakeWorkplane(wh, kDefaultGroup, originPt, nh));
}

EntityId SketchSolver::AddPoint2D(EntityId workplane, double u, double v) {
    const Slvs_hParam pu = impl_->AddParam(u);
    const Slvs_hParam pv = impl_->AddParam(v);
    const Slvs_hEntity h = impl_->nextEntity++;
    return impl_->PushEntity(Slvs_MakePoint2d(h, kDefaultGroup, workplane, pu, pv));
}

EntityId SketchSolver::AddPoint3D(double x, double y, double z) {
    const Slvs_hParam px = impl_->AddParam(x);
    const Slvs_hParam py = impl_->AddParam(y);
    const Slvs_hParam pz = impl_->AddParam(z);
    const Slvs_hEntity h = impl_->nextEntity++;
    return impl_->PushEntity(Slvs_MakePoint3d(h, kDefaultGroup, px, py, pz));
}

EntityId SketchSolver::AddLine2D(EntityId workplane, EntityId ptA, EntityId ptB) {
    const Slvs_hEntity h = impl_->nextEntity++;
    return impl_->PushEntity(Slvs_MakeLineSegment(h, kDefaultGroup, workplane, ptA, ptB));
}

EntityId SketchSolver::AddLine3D(EntityId ptA, EntityId ptB) {
    const Slvs_hEntity h = impl_->nextEntity++;
    return impl_->PushEntity(Slvs_MakeLineSegment(h, kDefaultGroup, SLVS_FREE_IN_3D, ptA, ptB));
}

EntityId SketchSolver::AddCircle2D(EntityId workplane, EntityId centerPt, double radius) {
    const Slvs_hEntity normal = impl_->EnsureNormal2D(workplane);
    const Slvs_hParam pr = impl_->AddParam(radius);
    const Slvs_hEntity distEntity = impl_->nextEntity++;
    impl_->PushEntity(Slvs_MakeDistance(distEntity, kDefaultGroup, workplane, pr));

    const Slvs_hEntity h = impl_->nextEntity++;
    return impl_->PushEntity(
        Slvs_MakeCircle(h, kDefaultGroup, workplane, centerPt, normal, distEntity));
}

EntityId SketchSolver::AddArc2D(
    EntityId workplane,
    EntityId centerPt,
    EntityId startPt,
    EntityId endPt) {
    const Slvs_hEntity normal = impl_->EnsureNormal2D(workplane);
    const Slvs_hEntity h = impl_->nextEntity++;
    return impl_->PushEntity(
        Slvs_MakeArcOfCircle(h, kDefaultGroup, workplane, normal, centerPt, startPt, endPt));
}

ConstraintId SketchSolver::AddCoincident(EntityId entityA, EntityId entityB, EntityId workplane) {
    const Slvs_hConstraint h = impl_->nextConstraint++;
    const bool aIsPt = impl_->IsPointEntity(entityA);
    const bool bIsPt = impl_->IsPointEntity(entityB);

    if (aIsPt && bIsPt) {
        impl_->constraints.push_back(Slvs_MakeConstraint(
            h, kDefaultGroup, SLVS_C_POINTS_COINCIDENT, workplane, 0.0, entityA, entityB, 0, 0));
    } else if (aIsPt) {
        const Slvs_Entity* target = impl_->FindEntity(entityB);
        const int type = (target && (target->type == SLVS_E_CIRCLE ||
                                     target->type == SLVS_E_ARC_OF_CIRCLE))
                             ? SLVS_C_PT_ON_CIRCLE
                             : SLVS_C_PT_ON_LINE;
        impl_->constraints.push_back(
            Slvs_MakeConstraint(h, kDefaultGroup, type, workplane, 0.0, entityA, 0, entityB, 0));
    } else if (bIsPt) {
        const Slvs_Entity* target = impl_->FindEntity(entityA);
        const int type = (target && (target->type == SLVS_E_CIRCLE ||
                                     target->type == SLVS_E_ARC_OF_CIRCLE))
                             ? SLVS_C_PT_ON_CIRCLE
                             : SLVS_C_PT_ON_LINE;
        impl_->constraints.push_back(
            Slvs_MakeConstraint(h, kDefaultGroup, type, workplane, 0.0, entityB, 0, entityA, 0));
    } else {
        impl_->constraints.push_back(Slvs_MakeConstraint(
            h, kDefaultGroup, SLVS_C_POINTS_COINCIDENT, workplane, 0.0, entityA, entityB, 0, 0));
    }
    return h;
}

ConstraintId SketchSolver::AddPointOnLine(EntityId pt, EntityId line, EntityId workplane) {
    const Slvs_hConstraint h = impl_->nextConstraint++;
    impl_->constraints.push_back(Slvs_MakeConstraint(
        h, kDefaultGroup, SLVS_C_PT_ON_LINE, workplane, 0.0, pt, 0, line, 0));
    return h;
}

ConstraintId SketchSolver::AddParallel(EntityId lineA, EntityId lineB, EntityId workplane) {
    const Slvs_hConstraint h = impl_->nextConstraint++;
    impl_->constraints.push_back(Slvs_MakeConstraint(
        h, kDefaultGroup, SLVS_C_PARALLEL, workplane, 0.0, 0, 0, lineA, lineB));
    return h;
}

ConstraintId SketchSolver::AddPerpendicular(EntityId lineA, EntityId lineB, EntityId workplane) {
    const Slvs_hConstraint h = impl_->nextConstraint++;
    impl_->constraints.push_back(Slvs_MakeConstraint(
        h, kDefaultGroup, SLVS_C_PERPENDICULAR, workplane, 0.0, 0, 0, lineA, lineB));
    return h;
}

ConstraintId SketchSolver::AddTangent(EntityId entityA, EntityId entityB, EntityId workplane) {
    const Slvs_hConstraint h = impl_->nextConstraint++;
    const Slvs_Entity* a = impl_->FindEntity(entityA);
    const Slvs_Entity* b = impl_->FindEntity(entityB);

    int type = SLVS_C_ARC_LINE_TANGENT;
    Slvs_hEntity entA = entityA;
    Slvs_hEntity entB = entityB;

    const bool aArc = a && a->type == SLVS_E_ARC_OF_CIRCLE;
    const bool bArc = b && b->type == SLVS_E_ARC_OF_CIRCLE;
    const bool aCirc = a && a->type == SLVS_E_CIRCLE;
    const bool bCirc = b && b->type == SLVS_E_CIRCLE;
    const bool aLine = a && a->type == SLVS_E_LINE_SEGMENT;
    const bool bLine = b && b->type == SLVS_E_LINE_SEGMENT;

    if ((aArc || aCirc) && (bArc || bCirc)) {
        type = SLVS_C_CURVE_CURVE_TANGENT;
    } else if (aArc && bLine) {
        type = SLVS_C_ARC_LINE_TANGENT;
    } else if (aLine && bArc) {
        type = SLVS_C_ARC_LINE_TANGENT;
        entA = entityB;
        entB = entityA;
    } else if (aCirc && bLine) {
        const double radius = GetCircleRadius(entityA);
        impl_->constraints.push_back(Slvs_MakeConstraint(
            h, kDefaultGroup, SLVS_C_PT_LINE_DISTANCE, workplane, radius, a->point[0], 0, entityB, 0));
        return h;
    } else if (aLine && bCirc) {
        const double radius = GetCircleRadius(entityB);
        impl_->constraints.push_back(Slvs_MakeConstraint(
            h, kDefaultGroup, SLVS_C_PT_LINE_DISTANCE, workplane, radius, b->point[0], 0, entityA, 0));
        return h;
    } else if ((a && a->type == SLVS_E_CUBIC) || (b && b->type == SLVS_E_CUBIC)) {
        type = SLVS_C_CUBIC_LINE_TANGENT;
    }

    impl_->constraints.push_back(
        Slvs_MakeConstraint(h, kDefaultGroup, type, workplane, 0.0, 0, 0, entA, entB));
    return h;
}

ConstraintId SketchSolver::AddDistance(
    EntityId entityA,
    EntityId entityB,
    double value,
    EntityId workplane) {
    const Slvs_hConstraint h = impl_->nextConstraint++;
    const bool aIsPt = impl_->IsPointEntity(entityA);
    const bool bIsPt = impl_->IsPointEntity(entityB);
    if (aIsPt && bIsPt) {
        impl_->constraints.push_back(Slvs_MakeConstraint(
            h, kDefaultGroup, SLVS_C_PT_PT_DISTANCE, workplane, value, entityA, entityB, 0, 0));
    } else if (aIsPt) {
        impl_->constraints.push_back(Slvs_MakeConstraint(
            h, kDefaultGroup, SLVS_C_PT_LINE_DISTANCE, workplane, value, entityA, 0, entityB, 0));
    } else if (bIsPt) {
        impl_->constraints.push_back(Slvs_MakeConstraint(
            h, kDefaultGroup, SLVS_C_PT_LINE_DISTANCE, workplane, value, entityB, 0, entityA, 0));
    } else {
        impl_->constraints.push_back(Slvs_MakeConstraint(
            h, kDefaultGroup, SLVS_C_PT_PT_DISTANCE, workplane, value, entityA, entityB, 0, 0));
    }
    return h;
}

ConstraintId SketchSolver::AddPointLineDistance(
    EntityId pt,
    EntityId line,
    double value,
    EntityId workplane) {
    const Slvs_hConstraint h = impl_->nextConstraint++;
    impl_->constraints.push_back(Slvs_MakeConstraint(
        h, kDefaultGroup, SLVS_C_PT_LINE_DISTANCE, workplane, value, pt, 0, line, 0));
    return h;
}

ConstraintId SketchSolver::AddAngle(
    EntityId lineA,
    EntityId lineB,
    double angleDegrees,
    EntityId workplane,
    bool supplementary) {
    const Slvs_hConstraint h = impl_->nextConstraint++;
    Slvs_Constraint c = Slvs_MakeConstraint(
        h, kDefaultGroup, SLVS_C_ANGLE, workplane, angleDegrees, 0, 0, lineA, lineB);
    c.other = supplementary ? 1 : 0;
    impl_->constraints.push_back(c);
    return h;
}

ConstraintId SketchSolver::AddHorizontal(EntityId line, EntityId workplane) {
    const Slvs_hConstraint h = impl_->nextConstraint++;
    impl_->constraints.push_back(
        Slvs_MakeConstraint(h, kDefaultGroup, SLVS_C_HORIZONTAL, workplane, 0.0, 0, 0, line, 0));
    return h;
}

ConstraintId SketchSolver::AddVertical(EntityId line, EntityId workplane) {
    const Slvs_hConstraint h = impl_->nextConstraint++;
    impl_->constraints.push_back(
        Slvs_MakeConstraint(h, kDefaultGroup, SLVS_C_VERTICAL, workplane, 0.0, 0, 0, line, 0));
    return h;
}

ConstraintId SketchSolver::AddFixedPoint(EntityId pt, EntityId workplane) {
    const Slvs_hConstraint h = impl_->nextConstraint++;
    impl_->constraints.push_back(
        Slvs_MakeConstraint(h, kDefaultGroup, SLVS_C_WHERE_DRAGGED, workplane, 0.0, pt, 0, 0, 0));
    return h;
}

ConstraintId SketchSolver::AddDiameter(EntityId circleOrArc, double diameter, EntityId workplane) {
    const Slvs_hConstraint h = impl_->nextConstraint++;
    impl_->constraints.push_back(Slvs_MakeConstraint(
        h, kDefaultGroup, SLVS_C_DIAMETER, workplane, diameter, 0, 0, circleOrArc, 0));
    return h;
}

SolveResult SketchSolver::Solve(bool findFailedConstraints) {
    SolveResult out;

    Slvs_System sys{};
    sys.param = impl_->params.empty() ? nullptr : impl_->params.data();
    sys.params = static_cast<int>(impl_->params.size());
    sys.entity = impl_->entities.empty() ? nullptr : impl_->entities.data();
    sys.entities = static_cast<int>(impl_->entities.size());
    sys.constraint = impl_->constraints.empty() ? nullptr : impl_->constraints.data();
    sys.constraints = static_cast<int>(impl_->constraints.size());
    sys.dragged = nullptr;
    sys.ndragged = 0;

    std::vector<Slvs_hConstraint> failedBuf(std::max<std::size_t>(1, impl_->constraints.size()), 0);
    sys.calculateFaileds = findFailedConstraints ? 1 : 0;
    sys.failed = failedBuf.data();
    sys.faileds = static_cast<int>(failedBuf.size());

    Slvs_Solve(&sys, kDefaultGroup);

    out.status = MapStatus(sys.result);
    out.dof = sys.dof;
    out.message = StatusMessage(out.status);
    if (!out.Ok() && sys.faileds > 0) {
        const int count = std::min(sys.faileds, static_cast<int>(failedBuf.size()));
        out.failedConstraints.assign(failedBuf.begin(), failedBuf.begin() + count);
    }
    return out;
}

kernel::Vec2 SketchSolver::GetPoint2D(EntityId pt) const {
    const Slvs_Entity* e = impl_->FindEntity(pt);
    if (!e || e->type != SLVS_E_POINT_IN_2D) {
        return {};
    }
    return kernel::Vec2{impl_->GetParam(e->param[0]), impl_->GetParam(e->param[1])};
}

kernel::Vec3 SketchSolver::GetPoint3D(EntityId pt) const {
    const Slvs_Entity* e = impl_->FindEntity(pt);
    if (!e || e->type != SLVS_E_POINT_IN_3D) {
        return {};
    }
    return kernel::Vec3{
        impl_->GetParam(e->param[0]),
        impl_->GetParam(e->param[1]),
        impl_->GetParam(e->param[2]),
    };
}

double SketchSolver::GetCircleRadius(EntityId circle) const {
    const Slvs_Entity* e = impl_->FindEntity(circle);
    if (!e || e->type != SLVS_E_CIRCLE) {
        return 0.0;
    }
    const Slvs_Entity* dist = impl_->FindEntity(e->distance);
    if (!dist) {
        return 0.0;
    }
    return impl_->GetParam(dist->param[0]);
}

void SketchSolver::SetPoint2D(EntityId pt, double u, double v) {
    const Slvs_Entity* e = impl_->FindEntity(pt);
    if (!e || e->type != SLVS_E_POINT_IN_2D) {
        return;
    }
    impl_->SetParam(e->param[0], u);
    impl_->SetParam(e->param[1], v);
}

void SketchSolver::SetPoint3D(EntityId pt, double x, double y, double z) {
    const Slvs_Entity* e = impl_->FindEntity(pt);
    if (!e || e->type != SLVS_E_POINT_IN_3D) {
        return;
    }
    impl_->SetParam(e->param[0], x);
    impl_->SetParam(e->param[1], y);
    impl_->SetParam(e->param[2], z);
}

} // namespace spark3d::sketch
