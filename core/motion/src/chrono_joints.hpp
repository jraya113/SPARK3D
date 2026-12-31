#pragma once

#include "spark3d/motion/motion_scene.hpp"

#include <chrono/physics/ChBody.h>
#include <chrono/physics/ChLink.h>
#include <chrono/physics/ChSystemNSC.h>

#include <memory>
#include <string>
#include <vector>

// Private to core/motion: the joints of a scene as Project Chrono has them.

namespace spark3d::motion {

/// Chrono works in lengths of this many mm, so that small and large machines are about as large for it.
struct Units {
    double mm = 1000.0;

    [[nodiscard]] chrono::ChVector<> Length(const Vec3& v) const { return {v.x / mm, v.y / mm, v.z / mm}; }
    [[nodiscard]] Vec3 ToMm(const chrono::ChVector<>& v) const { return {v.x() * mm, v.y() * mm, v.z() * mm}; }
    /// A newton moves a kilogram by a meter per second squared.
    [[nodiscard]] double Force(double newton) const { return newton * 1000.0 / mm; }
    [[nodiscard]] double Newton(double force) const { return force * mm / 1000.0; }
    [[nodiscard]] double Torque(double newtonMeter) const { return newtonMeter * 1.0e6 / (mm * mm); }
    [[nodiscard]] double NewtonMeter(double torque) const { return torque * mm * mm / 1.0e6; }
};

[[nodiscard]] inline chrono::ChVector<> ToChrono(const Vec3& v) { return {v.x, v.y, v.z}; }

/// One hold: the links that make it, where it is, and its stops at the ends.
class Joint {
public:
    Joint(chrono::ChSystemNSC& system, const Units& units, const Hold& hold, std::shared_ptr<chrono::ChBody> master,
          std::shared_ptr<chrono::ChBody> slave);

    /// Counts the turn on, and holds the joint at an end that it reached.
    void Update();
    [[nodiscard]] HoldState State() const;
    /// Radians or lengths for each second, of the slave against the master
    [[nodiscard]] double TurnSpeed() const;
    [[nodiscard]] double SlideSpeed() const;
    [[nodiscard]] double Slide() const { return slide_; }
    /// The axis Z in the model
    [[nodiscard]] chrono::ChVector<> Axis() const;
    [[nodiscard]] chrono::ChVector<> Place() const;
    [[nodiscard]] const Hold& Source() const { return hold_; }
    [[nodiscard]] const std::shared_ptr<chrono::ChBody>& Master() const { return master_; }
    [[nodiscard]] const std::shared_ptr<chrono::ChBody>& Slave() const { return slave_; }
    /// The place of the joint in the coordinates of the bodies, with the turning axis as Z.
    [[nodiscard]] const chrono::ChFrame<>& OnMaster() const { return onMaster_; }
    [[nodiscard]] const chrono::ChFrame<>& OnSlave() const { return onSlave_; }

private:
    struct Stop {
        std::shared_ptr<chrono::ChLink> link;
        bool turns = false;
        double at = 0.0;
        double side = 1.0; // 1 at the upper end
        bool isOn = false;
    };
    void AddLinks(chrono::ChSystemNSC& system);
    void AddStops(chrono::ChSystemNSC& system);
    void Watch(Stop& stop);

    Units units_;
    Hold hold_;
    std::shared_ptr<chrono::ChBody> master_;
    std::shared_ptr<chrono::ChBody> slave_;
    chrono::ChFrame<> onMaster_; // In its body
    chrono::ChFrame<> onSlave_;
    std::vector<std::shared_ptr<chrono::ChLink>> links_;
    std::vector<Stop> stops_;
    double turn_ = 0.0;
    double slide_ = 0.0;
};

/// Links the motions of two joints, with wheels that only exist for the calculation.
void Couple(chrono::ChSystemNSC& system, const Units& units, const Coupled& coupled, const Joint& first, const Joint& second);

} // namespace spark3d::motion
