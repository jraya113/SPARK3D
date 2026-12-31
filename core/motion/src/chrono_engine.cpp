#include "spark3d/motion/motion_engine.hpp"

#include "chrono_joints.hpp"
#include "spark3d/motion/holds.hpp"
#include "vectors.hpp"

#include <chrono/collision/ChCollisionSystem.h>
#include <chrono/motion_functions/ChFunction_Const.h>
#include <chrono/physics/ChLinkMotorLinearSpeed.h>
#include <chrono/physics/ChLinkMotorRotationSpeed.h>
#include <chrono/physics/ChLinkTSDA.h>
#include <chrono/solver/ChDirectSolverLS.h>
#include <chrono/solver/ChSolverPSOR.h>

#include <algorithm>
#include <cmath>
#include <exception>
#include <set>

namespace spark3d::motion {

namespace {

using chrono::ChVector;
using kernel::Result;

constexpr double kStep = 0.0005;           // Seconds, without collisions
constexpr double kStepTouching = 0.002;    // The rounds of the solver cost more there.
constexpr double kShortestStep = 0.00001; // However fast something spins
constexpr double kTurnPerStep = 0.035;    // 2 degrees. With more, a part that spins gets faster by itself.
constexpr double kTurnTouching = 0.1;
constexpr double kFarAway = 1.0e6;        // In sizes of a part
constexpr int kRounds = 200;
constexpr double kRampSeconds = 0.05; // A motor needs this long to its full speed

/// From 0 to 1 and gently at both ends
double Smooth(double s) {
    s = std::clamp(s, 0.0, 1.0);
    return s * s * (3.0 - 2.0 * s);
}

/// Which bodies stop each other. The parts of a joint never do, nor do those that are in each other from the beginning.
class Touching final : public chrono::collision::ChCollisionSystem::BroadphaseCallback {
public:
    bool all = false;
    std::set<std::pair<int, int>> only;  // Also without `all`
    std::set<std::pair<int, int>> never;
    int floor = -1;

    static std::pair<int, int> Pair(int a, int b) { return std::minmax({a, b}); }
    bool OnBroadphase(chrono::collision::ChCollisionModel* a, chrono::collision::ChCollisionModel* b) override {
        const auto pair = Pair(a->GetPhysicsItem()->GetIdentifier(), b->GetPhysicsItem()->GetIdentifier());
        return pair.first != pair.second && !never.contains(pair) && (all || pair.second == floor || only.contains(pair));
    }
};

/// Finds the bodies that reach into each other.
class Overlaps final : public chrono::ChContactContainer::ReportContactCallback {
public:
    std::set<std::pair<int, int>> found;
    double deeper = 0.0;

    bool OnReportContact(const ChVector<>&, const ChVector<>&, const chrono::ChMatrix33<>&, const double& distance, const double&, const ChVector<>&,
                         const ChVector<>&, chrono::ChContactable* a, chrono::ChContactable* b) override {
        if (distance < -deeper) {
            found.insert(Touching::Pair(a->GetPhysicsItem()->GetIdentifier(), b->GetPhysicsItem()->GetIdentifier()));
        }
        return true;
    }
};

/// Chrono writes notes to the standard output, where SPARK3D talks to AI programs.
class SilentLog final : public chrono::ChLog {
public:
    void Output(const char*, std::size_t) override {}
};

void KeepQuiet() {
    static const bool isDone = []() {
        static SilentLog log;
        chrono::SetLog(log);
        return true;
    }();
    static_cast<void>(isDone);
}

struct RunningMotor {
    Motor source;
    std::shared_ptr<chrono::ChLink> link; // Null for one that pushes with a limited force
    std::shared_ptr<chrono::ChFunction_Const> speed;
    double effort = 0.0; // Of the last step, in the units of Chrono
};

class ChronoEngine final : public IMotionEngine {
public:
    explicit ChronoEngine(Scene scene) : scene_(std::move(scene)) {}

    Result<bool> Build();
    Result<bool> Advance(double seconds) override;
    [[nodiscard]] Moment Now() const override;
    [[nodiscard]] int Freedom() const override { return freedom_; }
    void SetGravity(const Vec3& g) override {
        scene_.gravity = g;
        system_.Set_G_acc(units_.Length(g));
    }
    void SetCollides(bool collides) override {
        scene_.collides = collides;
        touching_->all = collides;
        ChooseSolver();
    }
    void Grab(std::size_t body, const Vec3& point) override {
        held_ = body;
        const auto& b = *bodies_[body];
        heldPoint_ = b.TransformPointParentToLocal(units_.Length(point));
        pullTo_ = units_.Length(point);
    }
    void PullTo(const Vec3& target) override { pullTo_ = units_.Length(target); }
    void Release() override { held_.reset(); }

private:
    void AddBodies();
    void AddFloor();
    void SkipOverlaps();
    Result<bool> AddJoints();
    void AddMotorLink(RunningMotor& motor);
    void AddSprings();
    void ChooseSolver();
    [[nodiscard]] bool Touches() const { return scene_.collides || !scene_.contacts.empty() || scene_.floor.has_value(); }
    void PushAll();
    void Drive(RunningMotor& motor);
    void Pull();
    [[nodiscard]] double SpeedOf(const Motor& motor, double seconds) const;
    [[nodiscard]] double StepLength() const;

    Scene scene_;
    Units units_;
    chrono::ChSystemNSC system_;
    std::shared_ptr<Touching> touching_ = std::make_shared<Touching>();
    std::shared_ptr<chrono::ChMaterialSurfaceNSC> surface_;
    std::vector<std::shared_ptr<chrono::ChBody>> bodies_;
    std::vector<Joint> joints_;
    std::vector<RunningMotor> motors_;
    std::vector<std::shared_ptr<chrono::ChLinkTSDA>> springs_;
    std::vector<ChVector<>> pushPoints_; // In the bodies
    std::vector<ChVector<>> pushWays_;   // In the bodies, for those that turn with them
    std::optional<std::size_t> held_;
    ChVector<> heldPoint_;
    ChVector<> pullTo_;
    int freedom_ = 0;
    double fastest_ = 0.0; // Radians per second of the motors
};

void ChronoEngine::AddBodies() {
    std::vector<double> sizes;
    for (const auto& b : scene_.bodies) {
        sizes.push_back(std::max(b.size, 1.0e-3));
    }
    std::nth_element(sizes.begin(), sizes.begin() + static_cast<std::ptrdiff_t>(sizes.size() / 2), sizes.end());
    units_.mm = sizes[sizes.size() / 2];
    surface_ = chrono_types::make_shared<chrono::ChMaterialSurfaceNSC>();
    surface_->SetFriction(static_cast<float>(scene_.friction));
    surface_->SetRestitution(static_cast<float>(scene_.bounce));
    chrono::collision::ChCollisionModel::SetDefaultSuggestedEnvelope(0.005);
    chrono::collision::ChCollisionModel::SetDefaultSuggestedMargin(0.002);
    int number = 0;
    for (const auto& b : scene_.bodies) {
        const auto body = chrono_types::make_shared<chrono::ChBody>(chrono::collision::ChCollisionSystemType::BULLET);
        chrono::ChMatrix33<> axes;
        axes.Set_A_axis(ToChrono(b.place.xDir), ToChrono(Cross(b.place.normal, b.place.xDir)), ToChrono(b.place.normal));
        body->SetRot(axes);
        body->SetPos(units_.Length(ToModel(b.place, b.center)));
        body->SetMass(b.massKg);
        const auto& [xx, yy, zz, xy, xz, yz] = b.inertia;
        chrono::ChMatrix33<> inertia;
        inertia << xx, xy, xz, xy, yy, yz, xz, yz, zz;
        inertia *= 1.0 / (units_.mm * units_.mm);
        body->SetInertia(inertia);
        body->SetBodyFixed(b.fixed);
        body->SetIdentifier(number++);
        if (!b.pieces.empty()) {
            body->GetCollisionModel()->ClearModel();
            for (const auto& piece : b.pieces) {
                std::vector<ChVector<>> points;
                points.reserve(piece.size());
                for (const auto& p : piece) {
                    points.push_back(units_.Length(p - b.center));
                }
                body->GetCollisionModel()->AddConvexHull(surface_, points);
            }
            body->GetCollisionModel()->BuildModel();
            body->SetCollide(true);
        }
        system_.AddBody(body);
        bodies_.push_back(body);
    }
}

void ChronoEngine::AddFloor() {
    if (!scene_.floor) {
        return;
    }
    const auto body = chrono_types::make_shared<chrono::ChBody>(chrono::collision::ChCollisionSystemType::BULLET);
    const Vec3 up = Unit(scene_.floor->up);
    chrono::ChMatrix33<> axes;
    const Vec3 x = Square(up);
    axes.Set_A_axis(ToChrono(x), ToChrono(Cross(up, x)), ToChrono(up));
    constexpr double kThick = 5.0; // Thick, so that nothing falls through
    double side = 50.0;
    for (const auto& b : scene_.bodies) {
        side = std::max(side, 20.0 * b.size / units_.mm);
    }
    body->SetRot(axes);
    body->SetPos(units_.Length(scene_.floor->point) - ToChrono(up) * kThick);
    body->GetCollisionModel()->ClearModel();
    body->GetCollisionModel()->AddBox(surface_, side, side, kThick);
    body->GetCollisionModel()->BuildModel();
    body->SetCollide(true);
    body->SetBodyFixed(true);
    touching_->floor = static_cast<int>(bodies_.size());
    body->SetIdentifier(touching_->floor);
    system_.AddBody(body); // Not in `bodies_`, because it is no part.
}

void ChronoEngine::SkipOverlaps() {
    for (const auto& h : scene_.holds) {
        touching_->never.insert(Touching::Pair(static_cast<int>(h.master), static_cast<int>(h.slave)));
    }
    for (const auto& [a, b] : scene_.contacts) {
        touching_->only.insert(Touching::Pair(static_cast<int>(a), static_cast<int>(b)));
    }
    system_.GetCollisionSystem()->RegisterBroadphaseCallback(touching_);
    if (std::none_of(scene_.bodies.begin(), scene_.bodies.end(), [](const auto& b) { return !b.pieces.empty(); })) {
        return;
    }
    touching_->all = true;
    system_.ComputeCollisions();
    const auto overlaps = std::make_shared<Overlaps>();
    overlaps->deeper = 0.004;
    system_.GetContactContainer()->ReportAllContacts(overlaps);
    touching_->never.insert(overlaps->found.begin(), overlaps->found.end());
    touching_->all = scene_.collides;
}

Result<bool> ChronoEngine::AddJoints() {
    // Motors take away a way of their joint too.
    std::vector<Hold> all = scene_.holds;
    std::vector<std::size_t> motorHolds;
    for (const auto& m : scene_.motors) {
        if (m.hold >= scene_.holds.size()) {
            return Result<bool>::Failure("A motor has no joint");
        }
        const auto& joint = scene_.holds[m.hold];
        if (joint.held[m.slides ? 2 : 5] || joint.way != Hold::Way::Axes) {
            return Result<bool>::Failure(m.slides ? "A motor cannot slide a joint that is held" : "A motor cannot turn a joint that is held");
        }
    }
    freedom_ = RemoveRepeats(all, scene_.bodies);
    for (const auto& m : scene_.motors) {
        if (m.drive == Motor::Drive::Effort || m.most > 0.0) {
            continue;
        }
        Hold way = scene_.holds[m.hold];
        way.held = {false, false, m.slides, false, false, !m.slides};
        all.push_back(way);
        motorHolds.push_back(all.size() - 1);
    }
    static_cast<void>(RemoveRepeats(all, scene_.bodies));
    for (const std::size_t i : motorHolds) {
        if (std::none_of(all[i].held.begin(), all[i].held.end(), [](bool held) { return held; })) {
            return Result<bool>::Failure("A motor turns something that cannot move, or that another motor moves already");
        }
    }
    joints_.reserve(scene_.holds.size());
    for (std::size_t i = 0; i < scene_.holds.size(); ++i) {
        const auto& h = all[i];
        joints_.emplace_back(system_, units_, h, bodies_[h.master], bodies_[h.slave]);
    }
    for (const auto& c : scene_.coupled) {
        Couple(system_, units_, c, joints_[c.first], joints_[c.second]);
    }
    for (const auto& m : scene_.motors) {
        motors_.push_back({m, nullptr, nullptr});
        AddMotorLink(motors_.back());
    }
    return Result<bool>::Success(true);
}

void ChronoEngine::AddMotorLink(RunningMotor& motor) {
    const auto& m = motor.source;
    if (!m.slides) {
        const double turns = m.drive == Motor::Drive::Speed ? std::abs(m.value) * 2.0 * std::numbers::pi / 60.0
                             : m.drive == Motor::Drive::Position ? std::abs(m.value) / kDegrees * 1.5 / std::max(m.until - m.from, 0.1)
                                                                 : 0.0;
        fastest_ = std::max(fastest_, turns);
    }
    if (m.drive == Motor::Drive::Effort || m.most > 0.0) {
        return;
    }
    const auto& joint = joints_[m.hold];
    motor.speed = chrono_types::make_shared<chrono::ChFunction_Const>(0.0);
    if (m.slides) { // Such a motor works along X.
        const auto turned = [](chrono::ChFrame<> frame) {
            frame.SetRot(frame.GetRot() * chrono::Q_from_AngY(-chrono::CH_C_PI_2));
            return frame;
        };
        const auto link = chrono_types::make_shared<chrono::ChLinkMotorLinearSpeed>();
        link->SetGuideConstraint(chrono::ChLinkMotorLinear::GuideConstraint::FREE);
        link->Initialize(joint.Slave(), joint.Master(), true, turned(joint.OnSlave()), turned(joint.OnMaster()));
        link->SetSpeedFunction(motor.speed);
        system_.AddLink(link);
        motor.link = link;
    } else {
        const auto link = chrono_types::make_shared<chrono::ChLinkMotorRotationSpeed>();
        link->SetSpindleConstraint(chrono::ChLinkMotorRotation::SpindleConstraint::FREE);
        link->Initialize(joint.Slave(), joint.Master(), true, joint.OnSlave(), joint.OnMaster());
        link->SetSpeedFunction(motor.speed);
        system_.AddLink(link);
        motor.link = link;
    }
    motor.link->SetDisabled(m.from > 0.0);
}

void ChronoEngine::AddSprings() {
    for (const auto& s : scene_.springs) {
        const auto link = chrono_types::make_shared<chrono::ChLinkTSDA>();
        link->Initialize(bodies_[s.bodyA], bodies_[s.bodyB], false, units_.Length(s.pointA), units_.Length(s.pointB));
        // N/mm and Chrono's kg/s² differ by the same 1000 whatever its length is.
        link->SetSpringCoefficient(s.newtonPerMm * 1000.0);
        link->SetDampingCoefficient(s.newtonSecondPerMm * 1000.0);
        link->SetRestLength(s.restLength.value_or(Length(s.pointB - s.pointA)) / units_.mm);
        system_.AddLink(link);
        springs_.push_back(link);
    }
    for (const auto& p : scene_.pushes) {
        const auto& body = *bodies_[p.body];
        pushPoints_.push_back(body.TransformPointParentToLocal(units_.Length(p.point)));
        pushWays_.push_back(body.TransformDirectionParentToLocal(ToChrono(p.newton)));
    }
}

void ChronoEngine::ChooseSolver() {
    if (Touches()) {
        const auto solver = chrono_types::make_shared<chrono::ChSolverPSOR>();
        solver->SetMaxIterations(kRounds);
        solver->EnableWarmStart(true);
        system_.SetSolver(solver);
    } else {
        system_.SetSolver(chrono_types::make_shared<chrono::ChSolverSparseLU>());
    }
    system_.SetTimestepperType(chrono::ChTimestepper::Type::EULER_IMPLICIT_PROJECTED);
}

Result<bool> ChronoEngine::Build() {
    if (scene_.bodies.empty()) {
        return Result<bool>::Failure("There are no parts that could move");
    }
    for (const auto& b : scene_.bodies) {
        if (!(b.massKg > 0.0) || !(b.inertia[0] > 0.0) || !(b.inertia[1] > 0.0) || !(b.inertia[2] > 0.0)) {
            return Result<bool>::Failure("A part has no mass");
        }
    }
    system_.SetCollisionSystemType(chrono::collision::ChCollisionSystemType::BULLET);
    system_.SetNumThreads(1);
    AddBodies();
    AddFloor();
    system_.Set_G_acc(units_.Length(scene_.gravity));
    if (const auto done = AddJoints(); !done) {
        return done;
    }
    AddSprings();
    SkipOverlaps();
    ChooseSolver();
    return Result<bool>::Success(true);
}

double ChronoEngine::SpeedOf(const Motor& m, double seconds) const {
    const double toChrono = m.slides ? 1.0 / units_.mm : m.drive == Motor::Drive::Speed ? 2.0 * std::numbers::pi / 60.0 : 1.0 / kDegrees;
    if (m.drive == Motor::Drive::Position) {
        const double length = m.until > m.from ? m.until - m.from : 1.0;
        const double s = std::clamp((seconds - m.from) / length, 0.0, 1.0);
        return m.value * toChrono * 6.0 * s * (1.0 - s) / length;
    }
    return m.value * toChrono * Smooth((seconds - m.from) / kRampSeconds);
}

void ChronoEngine::Drive(RunningMotor& motor) {
    const auto& m = motor.source;
    const double now = system_.GetChTime();
    // One that brings a joint to a place holds it there.
    const bool isOn = now >= m.from && (m.until <= 0.0 || now < m.until || m.drive == Motor::Drive::Position);
    motor.effort = 0.0;
    if (motor.link) {
        motor.link->SetDisabled(!isOn);
        motor.speed->Set_yconst(isOn ? SpeedOf(m, now + 0.5 * StepLength()) : 0.0);
        return;
    }
    if (!isOn) {
        return;
    }
    const auto& joint = joints_[m.hold];
    const auto limit = [&](double effort) { return m.slides ? units_.Force(effort) : units_.Torque(effort); };
    double effort = limit(m.value);
    const auto axis = joint.Axis();
    if (m.drive != Motor::Drive::Effort) {
        auto& slave = *joint.Slave();
        const auto across = slave.TransformDirectionParentToLocal(axis);
        const double lazy = m.slides ? slave.GetMass() : across.Dot(slave.GetInertia() * across);
        const double most = limit(m.most);
        const double missing = SpeedOf(m, now) - (m.slides ? joint.SlideSpeed() : joint.TurnSpeed());
        effort = std::clamp(missing * 0.2 * lazy / StepLength(), -most, most);
    }
    motor.effort = effort;
    if (m.slides) {
        joint.Slave()->Accumulate_force(axis * effort, joint.Place(), false);
        joint.Master()->Accumulate_force(axis * -effort, joint.Place(), false);
    } else {
        joint.Slave()->Accumulate_torque(axis * effort, false);
        joint.Master()->Accumulate_torque(axis * -effort, false);
    }
}

void ChronoEngine::Pull() {
    if (!held_) {
        return;
    }
    // As a spring that brings the point to the pointer in about a tenth of a second and doesn't swing.
    constexpr double kQuick = 20.0;
    auto& body = *bodies_[*held_];
    const auto point = body.TransformPointLocalToParent(heldPoint_);
    const auto speed = body.PointSpeedLocalToParent(heldPoint_);
    body.Accumulate_force(((pullTo_ - point) * (kQuick * kQuick) - speed * (2.0 * kQuick)) * body.GetMass() - system_.Get_G_acc() * body.GetMass(), point,
                          false);
    // Turning dies away while it is held.
    body.Accumulate_torque(body.TransformDirectionLocalToParent(body.GetInertia() * body.GetWvel_loc()) * -4.0, false);
}

void ChronoEngine::PushAll() {
    for (const auto& body : bodies_) {
        body->Empty_forces_accumulators();
    }
    const double now = system_.GetChTime();
    for (std::size_t i = 0; i < scene_.pushes.size(); ++i) {
        const auto& p = scene_.pushes[i];
        if (now < p.from || (p.until > 0.0 && now >= p.until)) {
            continue;
        }
        auto& body = *bodies_[p.body];
        const auto way = p.turnsWithBody ? body.TransformDirectionLocalToParent(pushWays_[i]) : ToChrono(p.newton);
        body.Accumulate_force(way * units_.Force(1.0), body.TransformPointLocalToParent(pushPoints_[i]), false);
    }
    for (auto& motor : motors_) {
        Drive(motor);
    }
    Pull();
}

double ChronoEngine::StepLength() const {
    double step = Touches() ? kStepTouching : kStep;
    if (fastest_ > 0.0) {
        step = std::min(step, kTurnPerStep / fastest_);
    }
    double spin = 0.0;
    for (const auto& body : bodies_) {
        spin = std::max(spin, body->GetWvel_loc().Length());
    }
    const double most = Touches() ? kTurnTouching : kTurnPerStep;
    return spin * step > most ? std::max(most / spin, kShortestStep) : step;
}

Result<bool> ChronoEngine::Advance(double seconds) {
    try {
        for (double left = seconds; left > 0.0;) {
            const double count = std::max(1.0, std::ceil(left / StepLength() - 1.0e-9)); // Equal steps, unless the spin changes
            for (auto& joint : joints_) {
                joint.Update();
            }
            PushAll();
            system_.DoStepDynamics(left / count);
            left = count > 1.0 ? left - left / count : 0.0;
        }
        for (auto& joint : joints_) {
            joint.Update();
        }
    } catch (const std::exception& ex) {
        return Result<bool>::Failure(std::string("The motion cannot go on: ") + ex.what());
    }
    double farthest = 0.0;
    for (const auto& body : bodies_) {
        const double away = body->GetPos().Length();
        if (!std::isfinite(away)) {
            return Result<bool>::Failure("The parts jammed. Check the joints and the forces");
        }
        farthest = std::max(farthest, away);
    }
    return farthest > kFarAway ? Result<bool>::Failure("Parts flew far away. Ground a part, turn the floor on, or check the joints and the forces")
                               : Result<bool>::Success(true);
}

Moment ChronoEngine::Now() const {
    Moment out;
    out.seconds = system_.GetChTime();
    for (std::size_t i = 0; i < bodies_.size(); ++i) {
        const auto& body = *bodies_[i];
        const auto& source = scene_.bodies[i];
        if (source.fixed) {
            out.bodies.push_back({source.place, ToModel(source.place, source.center)});
            continue;
        }
        const auto& axes = body.GetA();
        const auto x = axes.Get_A_Xaxis();
        const auto z = axes.Get_A_Zaxis();
        BodyState state;
        state.place.xDir = {x.x(), x.y(), x.z()};
        state.place.normal = {z.x(), z.y(), z.z()};
        state.center = units_.ToMm(body.GetPos());
        state.place.origin = state.center - TurnedBy(state.place, source.center);
        state.velocity = units_.ToMm(body.GetPos_dt());
        state.acceleration = units_.ToMm(body.GetPos_dtdt());
        const auto spin = body.GetWvel_par();
        state.spin = Vec3{spin.x(), spin.y(), spin.z()} * kDegrees;
        out.bodies.push_back(state);
    }
    for (const auto& joint : joints_) {
        out.holds.push_back(joint.State());
    }
    for (const auto& motor : motors_) {
        const bool slides = motor.source.slides;
        const auto& joint = joints_[motor.source.hold];
        double effort = motor.effort;
        if (const auto* linear = dynamic_cast<const chrono::ChLinkMotorLinear*>(motor.link.get()); linear && !motor.link->IsDisabled()) {
            effort = linear->GetMotorForce();
        } else if (const auto* turning = dynamic_cast<const chrono::ChLinkMotorRotation*>(motor.link.get()); turning && !motor.link->IsDisabled()) {
            effort = turning->GetMotorTorque();
        }
        MotorState state;
        state.effort = slides ? units_.Newton(effort) : units_.NewtonMeter(effort);
        state.watt = slides ? state.effort * joint.SlideSpeed() * units_.mm / 1000.0 : state.effort * joint.TurnSpeed();
        out.motors.push_back(state);
    }
    for (const auto& spring : springs_) {
        out.springs.push_back(-units_.Newton(spring->GetForce()));
    }
    return out;
}

} // namespace

Result<std::unique_ptr<IMotionEngine>> MakeMotionEngine(Scene scene) {
    using Out = Result<std::unique_ptr<IMotionEngine>>;
    KeepQuiet();
    auto engine = std::make_unique<ChronoEngine>(std::move(scene));
    if (const auto built = engine->Build(); !built) {
        return Out::Failure(built.error);
    }
    return Out::Success(std::move(engine));
}

} // namespace spark3d::motion
