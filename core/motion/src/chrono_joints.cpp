#include "chrono_joints.hpp"

#include "vectors.hpp"

#include <chrono/physics/ChLinkDistance.h>
#include <chrono/physics/ChLinkMate.h>
#include <chrono/physics/ChLinkRevoluteSpherical.h>
#include <chrono/physics/ChShaft.h>
#include <chrono/physics/ChShaftsBody.h>
#include <chrono/physics/ChShaftsGear.h>
#include <chrono/physics/ChShaftsPlanetary.h>

#include <algorithm>
#include <utility>

namespace spark3d::motion {

namespace {

using chrono::ChFrame;
using chrono::ChVector;

chrono::ChMatrix33<> Axes(const Vec3& x, const Vec3& z) {
    chrono::ChMatrix33<> out;
    out.Set_A_axis(ToChrono(x), ToChrono(Cross(z, x)), ToChrono(z));
    return out;
}

ChFrame<> InBody(const chrono::ChBody& body, const ChFrame<>& inModel) {
    ChFrame<> out;
    body.ChFrame<double>::TransformParentToLocal(inModel, out);
    return out;
}

ChFrame<> InModel(const chrono::ChBody& body, const ChFrame<>& inBody) {
    ChFrame<> out;
    body.ChFrame<double>::TransformLocalToParent(inBody, out);
    return out;
}

/// Less than this, a joint counts as being at its end.
constexpr double kAtEnd = 1.0e-9;

} // namespace

Joint::Joint(chrono::ChSystemNSC& system, const Units& units, const Hold& hold, std::shared_ptr<chrono::ChBody> master,
             std::shared_ptr<chrono::ChBody> slave)
    : units_(units), hold_(hold), master_(std::move(master)), slave_(std::move(slave)) {
    const auto axes = Axes(hold.x, hold.z);
    onMaster_ = InBody(*master_, ChFrame<>(units_.Length(hold.point), axes));
    onSlave_ = InBody(*slave_, ChFrame<>(units_.Length(hold.slavePoint), axes));
    AddLinks(system);
    AddStops(system);
}

void Joint::AddLinks(chrono::ChSystemNSC& system) {
    const auto keep = [&](const std::shared_ptr<chrono::ChLink>& link) {
        system.AddLink(link);
        links_.push_back(link);
    };
    if (hold_.way == Hold::Way::Distance) {
        const auto link = chrono_types::make_shared<chrono::ChLinkDistance>();
        link->Initialize(slave_, master_, true, onSlave_.GetPos(), onMaster_.GetPos());
        keep(link);
    } else if (hold_.way == Hold::Way::AroundAxis) {
        const auto link = chrono_types::make_shared<chrono::ChLinkRevoluteSpherical>();
        link->Initialize(master_, slave_, false, units_.Length(hold_.point), ToChrono(hold_.z), units_.Length(hold_.slavePoint));
        keep(link);
    }
    auto held = hold_.held;
    if (held[4] && !held[3] && !held[5]) { // A line in a face: exact also after large turns
        const auto link = chrono_types::make_shared<chrono::ChLinkMateOrthogonal>();
        link->Initialize(slave_, master_, false, units_.Length(hold_.slavePoint), units_.Length(hold_.point), ToChrono(hold_.x), ToChrono(hold_.z));
        keep(link);
        held[4] = false;
    }
    if (std::find(held.begin(), held.end(), true) != held.end()) {
        const auto link = chrono_types::make_shared<chrono::ChLinkMateGeneric>(held[0], held[1], held[2], held[3], held[4], held[5]);
        link->Initialize(slave_, master_, true, onSlave_, onMaster_);
        keep(link);
    }
}

void Joint::AddStops(chrono::ChSystemNSC& system) {
    const auto add = [&](bool turns, double at, double side) {
        const auto link = chrono_types::make_shared<chrono::ChLinkMateGeneric>(false, false, !turns, false, false, turns);
        ChFrame<> end = onMaster_;
        if (turns) {
            end.SetRot(end.GetRot() * chrono::Q_from_AngZ(at));
        } else {
            end.SetPos(end.GetPos() + end.GetA() * ChVector<>(0.0, 0.0, at));
        }
        link->Initialize(slave_, master_, true, onSlave_, end);
        link->SetDisabled(true);
        system.AddLink(link);
        stops_.push_back({link, turns, at, side});
    };
    if (hold_.turn && !hold_.held[5]) {
        add(true, hold_.turn->min / kDegrees, -1.0);
        add(true, hold_.turn->max / kDegrees, 1.0);
    }
    if (hold_.slide && !hold_.held[2]) {
        add(false, hold_.slide->min / units_.mm, -1.0);
        add(false, hold_.slide->max / units_.mm, 1.0);
    }
}

void Joint::Watch(Stop& stop) {
    const double beyond = stop.side * ((stop.turns ? turn_ : slide_) - stop.at);
    if (!stop.isOn) {
        const double speed = stop.side * (stop.turns ? TurnSpeed() : SlideSpeed());
        stop.isOn = beyond > -kAtEnd && speed >= 0.0;
    } else {
        // A stop only pushes back. Chrono gives the force on the master.
        const auto push = stop.turns ? stop.link->Get_react_torque().z() : stop.link->Get_react_force().z();
        stop.isOn = stop.side * push >= 0.0;
    }
    stop.link->SetDisabled(!stop.isOn);
}

void Joint::Update() {
    const auto master = InModel(*master_, onMaster_);
    const auto slave = InModel(*slave_, onSlave_);
    ChFrame<> between;
    master.TransformParentToLocal(slave, between);
    slide_ = between.GetPos().z();
    const auto x = between.GetA().Get_A_Xaxis();
    const double turn = std::atan2(x.y(), x.x());
    turn_ += std::remainder(turn - turn_, 2.0 * std::numbers::pi);
    for (auto& stop : stops_) {
        Watch(stop);
    }
}

HoldState Joint::State() const {
    HoldState out;
    ChVector<> force(0.0);
    ChVector<> torque(0.0);
    const auto add = [&](chrono::ChLink& link) {
        const auto axes = link.GetLinkAbsoluteCoords().rot;
        force += axes.Rotate(link.Get_react_force());
        torque += axes.Rotate(link.Get_react_torque());
    };
    for (const auto& link : links_) {
        add(*link);
    }
    for (const auto& stop : stops_) {
        if (stop.isOn) {
            add(*stop.link);
        }
    }
    out.newton = units_.Newton(force.Length());
    out.newtonMeter = units_.NewtonMeter(torque.Length());
    out.turn = turn_ * kDegrees;
    out.slide = slide_ * units_.mm;
    return out;
}

ChVector<> Joint::Axis() const { return InModel(*master_, onMaster_).GetA().Get_A_Zaxis(); }
ChVector<> Joint::Place() const { return InModel(*slave_, onSlave_).GetPos(); }

double Joint::TurnSpeed() const { return (slave_->GetWvel_par() - master_->GetWvel_par()).Dot(Axis()); }

double Joint::SlideSpeed() const {
    const auto place = Place();
    const auto speedOf = [&](const chrono::ChBody& body) { return body.GetPos_dt() + body.GetWvel_par().Cross(place - body.GetPos()); };
    return (speedOf(*slave_) - speedOf(*master_)).Dot(Axis());
}

namespace {

std::shared_ptr<chrono::ChShaft> NewShaft(chrono::ChSystemNSC& system) {
    const auto shaft = chrono_types::make_shared<chrono::ChShaft>();
    shaft->SetInertia(1.0e-6);
    system.AddShaft(shaft);
    return shaft;
}

/// A shaft that turns as the body does around the axis, or as far as it slides along it.
std::shared_ptr<chrono::ChShaft> ShaftOf(chrono::ChSystemNSC& system, const std::shared_ptr<chrono::ChBody>& body, const ChFrame<>& frame, bool slides) {
    const auto shaft = NewShaft(system);
    const auto axis = frame.GetA().Get_A_Zaxis();
    if (slides) {
        const auto link = chrono_types::make_shared<chrono::ChShaftsBodyTranslation>();
        link->Initialize(shaft, body, axis, frame.GetPos());
        system.Add(link);
    } else {
        const auto link = chrono_types::make_shared<chrono::ChShaftsBody>();
        link->Initialize(shaft, body, axis);
        system.Add(link);
    }
    return shaft;
}

/// A shaft that moves as the slave does against the master.
std::shared_ptr<chrono::ChShaft> ShaftOf(chrono::ChSystemNSC& system, const Joint& joint, bool slides) {
    const auto slave = ShaftOf(system, joint.Slave(), joint.OnSlave(), slides);
    if (joint.Master()->GetBodyFixed()) {
        return slave;
    }
    const auto master = ShaftOf(system, joint.Master(), joint.OnMaster(), slides);
    const auto between = NewShaft(system);
    const auto difference = chrono_types::make_shared<chrono::ChShaftsPlanetary>();
    difference->Initialize(between, slave, master);
    difference->SetTransmissionRatios(1.0, -1.0, 1.0);
    system.Add(difference);
    return between;
}

} // namespace

void Couple(chrono::ChSystemNSC& system, const Units& units, const Coupled& coupled, const Joint& first, const Joint& second) {
    const auto a = ShaftOf(system, first, false);
    const auto b = ShaftOf(system, second, coupled.secondSlides);
    const auto gear = chrono_types::make_shared<chrono::ChShaftsGear>();
    gear->Initialize(a, b);
    gear->SetTransmissionRatio(-coupled.firstFactor / (coupled.secondFactor * (coupled.secondSlides ? units.mm : 1.0)));
    system.Add(gear);
}

} // namespace spark3d::motion
