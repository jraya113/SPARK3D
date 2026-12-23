#pragma once

#include <string>
#include <vector>

namespace spark3d::generators {

// Which hole goes with which screw or thread. All sizes are in mm.

/// How much room a screw has in its hole: fine, medium and coarse of ISO 273, or close, normal and
/// loose of ASME B18.2.8. The numbers are stored in saved documents.
enum class HoleFit { Close, Normal, Loose };

/// The hole that lets this screw through, or 0 when the standard has none for it.
[[nodiscard]] double ClearanceHole(double screwDiameter, HoleFit fit);

struct ScrewSize {
    std::string name; // "M8", or "1/4"
    double diameter = 0.0;
};
/// The screws that have a standard hole, from the smallest to the largest.
[[nodiscard]] const std::vector<ScrewSize>& ScrewSizes(bool inch);

/// Where the head of a screw goes. The numbers are stored in saved documents.
enum class HoleFastener { Socket, Hex, Countersunk };

/// The recess for the head of a screw.
struct HeadSeat {
    double diameter = 0.0;
    double depth = 0.0;    // 0 for a countersink
    double angleDeg = 0.0; // 0 for a flat recess
};
/// `seat.diameter` is 0 when there is no such screw. A socket head sinks in completely (DIN 974-1 or
/// ASME B18.3). Around a hex head, there is room for its washer.
[[nodiscard]] HeadSeat SeatFor(double screwDiameter, HoleFastener fastener);

enum class TaperStandard { Npt, Iso7 }; // ASME B1.20.1, or Rc of ISO 7-1

/// A pipe thread in a hole that gets narrower by 1 in 16.
struct TaperThread {
    std::string name;        // "1/2-14 NPT", or "Rc 1/2"
    double pitch = 0.0;
    double diameter = 0.0;   // Of the hole at the face
    double length = 0.0;     // Of the thread that is needed
};
[[nodiscard]] const std::vector<TaperThread>& TaperThreads(TaperStandard standard);
/// The one of this size, or null.
[[nodiscard]] const TaperThread* FindTaperThread(double diameter, double pitch, TaperStandard* standard = nullptr);

/// How exact a thread is made, the usual class first. For a hole or for a shaft.
[[nodiscard]] const std::vector<std::string>& ThreadClasses(bool unified, bool isHole);

} // namespace spark3d::generators
