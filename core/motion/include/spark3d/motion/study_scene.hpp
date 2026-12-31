#pragma once

#include "spark3d/document/mechanism.hpp"
#include "spark3d/motion/motion_study.hpp"

#include <functional>
#include <string>
#include <vector>

namespace spark3d::motion {

/// The density of a body in kg/m³
using DensityOf = std::function<double(const std::string& bodyId)>;

/// A scene with the names that its bodies and joints have in the document.
struct StudyScene {
    Scene scene;
    std::vector<document::Mechanism::Part> parts; // One for each body of the scene
    struct Joint {
        std::string featureId;
        std::string name;
    };
    std::vector<Joint> joints;   // One for each hold
    std::vector<Driver> motors;  // One for each motor
    std::vector<Driver> springs;
    std::vector<std::string> notes; // What the motion leaves out, in plain words

    /// The components that are not where the document has them.
    [[nodiscard]] std::vector<document::ComponentPlace> PlacesAt(const Moment& moment) const;
};

/// Fails when a driver has lost its joint or its face, or when nothing can move. Then the text names what holds the
/// parts. `withPieces` also prepares for collisions that are off at first.
[[nodiscard]] kernel::Result<StudyScene> SceneOf(const document::ICommandSession& session, const MotionStudy& study, const DensityOf& densityOf,
                                                 bool withPieces = false);

/// Divides a closed body into convex pieces that come close to it.
[[nodiscard]] std::vector<std::vector<Vec3>> ConvexPieces(const kernel::Shape& shape);

} // namespace spark3d::motion
