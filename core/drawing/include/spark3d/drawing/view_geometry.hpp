#pragma once

#include "spark3d/drawing/drawing.hpp"
#include "spark3d/drawing/model_annotations.hpp"

#include <chrono>
#include <functional>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace spark3d::drawing {

/// The pieces of a curve that a view with breaks still shows.
[[nodiscard]] std::vector<Curve> WithoutBreaks(const View& view, const Curve& curve);
/// Whether a break of the view leaves out this place.
[[nodiscard]] bool IsLeftOut(const View& view, const Vec2& at);

enum class LineClass { Visible,
                       Tangent, // Where faces meet smoothly
                       Hidden };

struct DrawnCurve {
    Curve curve;
    LineClass line = LineClass::Visible;
};

/// An edge of the model in the view, for dimensions to hold on to.
struct SourceEdge {
    enum class Kind { Line,
                      Circle,     // Seen from the front, also an arc
                      SideCircle, // Seen from the side, so it looks like a line from Low to High
                      Other };
    std::string body;
    std::string edge;
    Kind kind = Kind::Other;
    Vec2 start{};
    Vec2 end{};
    Vec2 middle{};
    Vec2 center{};
    Vec2 low{};
    Vec2 high{};
    double radius = 0.0;
    double sweep = 0.0;       // Of a circle or arc, in radians
    std::vector<Vec2> points; // Along the edge
    bool visible = false;     // At least a part of it is drawn
    bool hidden = false;      // A part of it is drawn as a hidden line
};

struct CenterMark {
    Vec2 at{};
    double radius = 0.0;
    bool hidden = false; // Belongs to hidden lines
};

struct CenterLine {
    Vec2 from{};
    Vec2 to{};
    bool hidden = false;
};

/// A cut face, as the lines around it.
struct CutFace {
    int body = 0;
    std::vector<std::pair<Vec2, Vec2>> outline;
};

/// A round hole that is open towards the viewer.
struct Hole {
    Vec2 at{};
    double diameter = 0.0;
    double depth = 0.0;        // 0 when it goes through
    double boreDiameter = 0.0; // Of a counterbore, or 0
    double boreDepth = 0.0;
    double sinkDiameter = 0.0; // Of a countersink, or 0
};

/// What a view shows, in millimetres of the model.
struct ViewGeometry {
    std::vector<DrawnCurve> curves;
    std::vector<SourceEdge> edges;
    std::vector<CenterMark> marks;
    std::vector<CenterLine> centerLines;
    std::vector<CutFace> cuts;
    std::vector<Hole> holes;
    Vec2 low{};
    Vec2 high{};
    double clipRadius = 0.0; // Of a detail view, around clipCenter
    Vec2 clipCenter{};
    std::string error; // Why there is nothing to see
    /// It is still being worked out. Until then low and high are about right, and the rest is empty.
    bool pending = false;

    [[nodiscard]] Vec2 Center() const { return {0.5 * (low.u + high.u), 0.5 * (low.v + high.v)}; }
    [[nodiscard]] const SourceEdge* Find(const std::string& body, const std::string& edge) const;
};

/// Parallel lines at `spacing` that fill a cut face. Bodies that touch get different angles.
[[nodiscard]] std::vector<std::pair<Vec2, Vec2>> Hatch(const ViewGeometry& geometry, const CutFace& face, double spacing);

struct ModelBody {
    std::string id;
    kernel::Shape shape;
    std::vector<std::string> edgeIds; // By the index of the edge in the shape
};

/// The ID of the bodies that are weld beads. No body of a document has it.
inline constexpr const char* kWeldBody = "weld";

/// The bodies that a drawing shows, at one moment. Views are worked out when they are first asked
/// for and then kept. Not for use by several threads at once, but it can use one of its own.
class Model {
public:
    /// Bodies that are meshes are left out.
    explicit Model(std::vector<ModelBody> bodies, std::vector<ModelAnnotation> annotations = {});
    ~Model();
    Model(const Model&) = delete;
    Model& operator=(const Model&) = delete;

    [[nodiscard]] bool Empty() const;
    [[nodiscard]] const std::vector<ModelAnnotation>& Annotations() const;
    /// Never null. `view` must belong to `sheet`, together with the views that it depends on.
    [[nodiscard]] std::shared_ptr<const ViewGeometry> Geometry(const Sheet& sheet, const View& view) const;

    // --- In the background ---
    /// From now on, Geometry waits for a new view only for the time of `patience`. After that it
    /// returns one that is `pending`, and the view is worked out on another thread.
    void WorkInBackground();
    inline static std::chrono::milliseconds patience{80}; // So that small models never flicker
    /// `call` runs on the other thread after each view, and never after this was called again.
    void OnFinished(std::function<void()> call) const;
    /// How many views are being worked out, or wait for it.
    [[nodiscard]] int Waiting() const;
    /// Drops the views that wait. They stay `pending` until Continue. A view that is being worked
    /// out at this moment is still finished.
    void Stop() const;
    void Continue() const;
    [[nodiscard]] bool IsStopped() const;

private:
    struct Impl;
    std::shared_ptr<Impl> impl_; // Shared with the work in the background
};

} // namespace spark3d::drawing
