#pragma once

#include "spark3d/document/command_session.hpp"
#include "spark3d/motion/motion_scene.hpp"

#include <string>
#include <string_view>
#include <vector>

namespace spark3d::motion {

/// The record of a document with its motion studies
inline constexpr char kMotionRecord[] = "motion_studies";

/// Something that makes the parts move, on faces, edges and joints of the document.
struct Driver {
    enum class Kind { Motor, Spring, Force };
    int id = 0;
    std::string name;
    Kind kind = Kind::Motor;
    bool active = true;

    // Motor
    std::string jointId; // A Constraint feature
    bool slides = false; // Slides the joint, else turns it
    Motor::Drive drive = Motor::Drive::Speed;
    double value = 60.0; // rpm, mm/s, N·m, N, degrees, mm or, of a force, N
    double most = 0.0;   // N·m or N. 0 is as much as it takes

    // The place of a force, and the two ends of a spring. Without a body, an end stays where `place` is
    std::string bodyId;
    std::string itemId; // A face, an edge or a point of it
    std::string otherBodyId;
    std::string otherItemId;
    Vec3 place{};
    double newtonPerMm = 1.0;
    double damping = 0.0;    // N·s/mm
    double restLength = 0.0; // mm. 0 is the length at the beginning
    bool alongFace = true;   // A force goes into the face, or along the edge. Else along `direction`
    Vec3 direction{0.0, 0.0, -1.0};
    bool flipped = false;
    bool turnsWithPart = false;

    double from = 0.0;
    double until = 0.0; // 0 is for good

    friend bool operator==(const Driver&, const Driver&) = default;
};

struct MotionStudy {
    int id = 0;
    std::string name;
    double seconds = 5.0;
    bool hasGravity = true;
    Vec3 down{0.0, 0.0, -1.0};
    bool collides = false;
    bool hasFloor = false;
    double floorDrop = 0.0; // How far the floor is below the lowest point of the assembly, in mm
    double friction = 0.3;
    double bounce = 0.0;
    /// Constraints that only say where the parts are at the beginning
    std::vector<std::string> released;
    std::vector<Driver> drivers;

    friend bool operator==(const MotionStudy&, const MotionStudy&) = default;
};

struct MotionBook {
    std::vector<MotionStudy> studies;

    friend bool operator==(const MotionBook&, const MotionBook&) = default;
};

[[nodiscard]] std::string ToJson(const MotionBook& book);
/// An empty text is an empty book.
[[nodiscard]] kernel::Result<MotionBook> BookFromJson(std::string_view text);

/// "Motion 1", with a number that is free. Angles and joints that are held at a value only say where it starts.
[[nodiscard]] MotionStudy NewStudy(const MotionBook& book, const document::ICommandSession& session);
/// "Motor 1" and the like, and an ID that is free.
void NameDriver(const MotionStudy& study, Driver& driver);

/// Why a value cannot be used, or nothing.
[[nodiscard]] std::string ProblemOf(const MotionStudy& study);
[[nodiscard]] std::string ProblemOf(const Driver& driver);

} // namespace spark3d::motion
