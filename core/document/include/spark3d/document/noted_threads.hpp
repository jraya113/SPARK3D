#pragma once

#include "spark3d/generators/library.hpp"
#include "spark3d/kernel/kernel_types.hpp"

#include <map>
#include <string>
#include <vector>

namespace spark3d::document {

class ICommandSession;

/// A thread on a round face. Most are only noted, and the face stays smooth.
struct NotedThread {
    int face = 0;            // Its index in the shape
    double pitch = 1.0;      // mm
    double length = 0.0;     // Shorter than the face, or 0 when it covers all of it
    bool fromFarEnd = false; // It starts where the axis of the face points to
    double depth = 0.0;      // What a note says instead of `length`: from the start of a hole with a wider mouth
    bool isCut = false;      // The solid has its groove
    bool unified = false;    // An inch thread
    bool leftHanded = false;
    std::string tolerance{}; // Its class, such as "6H" or "2B", or empty
    bool onlyShown = false;  // Only for the 3D view: the wall has a taper, or is not where the lines of a drawing go

    friend bool operator==(const NotedThread&, const NotedThread&) = default;
};

/// The threads of all bodies, by the ID of the body: those of Thread, Hole and Bolted Joint features, of their
/// copies in patterns, and of placed parts, standard screws and nuts.
[[nodiscard]] std::map<std::string, std::vector<NotedThread>> NotedThreads(const ICommandSession& session);

/// The one on the shank of a standard screw or rod, or in a nut.
[[nodiscard]] std::vector<NotedThread> ThreadsOfStandardPart(const kernel::Shape& shape, const generators::LibraryItem& item);

} // namespace spark3d::document
