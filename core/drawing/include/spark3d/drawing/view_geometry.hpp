#pragma once

#include "spark3d/drawing/drawing.hpp"
#include "spark3d/drawing/model_annotations.hpp"

#include <array>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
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
                       Hidden,
                       Bend,    // Of a flat pattern
                       Trail,   // From where a part belongs to where it is drawn
                       BreakOut, // Around a place where the view shows the inside
                       Overlay, // A moving part in another position
                       // Of a building. What is cut is Visible.
                       Behind, // Behind the cut
                       Above,  // Over the cut of a plan
                       Axis,
                       Fine }; // Symbols and layers

struct DrawnCurve {
    Curve curve;
    LineClass line = LineClass::Visible;
};

/// An edge of the model in the view, for dimensions to hold on to.
struct SourceEdge {
    enum class Kind { Line,
                      Circle,     // Seen from the front, also an arc
                      SideCircle, // Seen from the side, so it looks like a line from Low to High
                      SideArc,    // The same, but it does not reach the full width of its circle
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

/// What the IDs begin with that stand for lines which are no edges of the model, see ViewGeometry::sides.
inline constexpr const char* kSideOfFace = "side ";
inline constexpr const char* kCircleOfHoles = "holes ";

struct ViewGeometry;
/// Whether this is only the line where a round face closes, between its two rims. It is no edge of the part.
[[nodiscard]] bool IsSeam(const ViewGeometry& geometry, const SourceEdge& edge);

struct CenterMark {
    Vec2 at{};
    double radius = 0.0;
    bool hidden = false; // Belongs to hidden lines
};

/// A circle on which holes of one size lie at even distances.
struct HoleCircle {
    Vec2 at{};
    double radius = 0.0;
    std::vector<CenterMark> holes{};
};
/// The ones that these marks lie on.
[[nodiscard]] std::vector<HoleCircle> HoleCirclesOf(const std::vector<CenterMark>& marks);

struct CenterLine {
    Vec2 from{};
    Vec2 to{};
    bool hidden = false;
    double radius = 0.0; // Of the largest round face on it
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
    std::string thread{};      // Its name, or empty
    double threadDepth = 0.0;  // 0 when it goes all the way
    double sinkAngle = 0.0;    // Of the whole cone, in degrees
    int count = 1;             // How many of the same the part has on this side
    int covered = 0;           // How many of them the view cannot show, because something lies in front of them
};

/// A thread on a round face of a part. The part itself stays smooth.
struct ModelThread {
    int face = 0;         // Its index in the shape of the part, from 0
    double pitch = 1.0;   // mm
    double length = 0.0;  // Shorter than the face, or 0 when it covers all of it
    bool unified = false; // ANSI Unified instead of ISO metric
    bool leftHanded = false;
    std::string tolerance{}; // Its class, such as "6H" or "2B", or empty
    bool fromFarEnd = false; // It starts where the axis of the face points to
    double depth = 0.0;      // For notes, when it counts from a wider mouth of the hole instead of `length`
    bool isCut = false;      // The part has its groove, so views do not need its lines
};

/// The same as a view shows it.
struct ViewThread {
    std::string body;
    Vec2 at{};
    std::optional<Vec2> along{}; // Nothing when it points at the viewer
    double diameter = 0.0;
    double length = 0.0;
    std::string name;
};

/// A line that stands for a thread, because the part itself stays smooth there. How it is drawn depends on the
/// standard of the drawing.
struct ThreadLine {
    enum class Kind { Side,  // The other diameter of the thread, seen from the side
                      Round, // The same, seen along the axis
                      End }; // Where the thread ends
    Curve curve;
    Kind kind = Kind::Side;
    bool hidden = false;
};

/// A bend of a sheet metal part, for its flat pattern.
struct FlatBend {
    std::string id;
    double angle = 90.0; // Degrees
    double radius = 0.0; // Inside
    bool up = true;      // Folds towards the viewer
    double kFactor = 0.0;
    double allowance = 0.0;
    std::vector<std::pair<Vec2, Vec2>> lines{}; // Its center line, in pieces where a hole interrupts it
};

/// A punch and where it was used, for a flat pattern.
struct FlatPunch {
    enum class Kind { Round,
                      Rectangle,
                      Slot,
                      Dimple,
                      Outline };
    std::string id;
    Kind kind = Kind::Round;
    double length = 0.0; // The diameter of a round one
    double width = 0.0;
    double height = 0.0;
    bool up = true;     // A dimple rises towards the viewer
    double reach = 0.0; // From its place to the farthest point of its shape
    std::vector<Vec2> places{};
};

/// A sheet metal body, unfolded.
struct FlatSheet {
    std::string body;
    std::vector<Curve> outline{}; // Holes included
    std::vector<Curve> forms{};   // Where punched shapes begin
    std::vector<FlatBend> bends{};
    std::vector<FlatPunch> punches{};
};

/// Colors for the pixels of a rectangle, four bytes each (red, green, blue, opacity), from its upper left corner.
struct Raster {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> pixels{};
};

/// A size of the model that a view can show, see ModelDimension.
struct ViewSize {
    std::string id;
    std::string feature;
    Dimension text; // Its kind as this view shows it, with its signs. Without anchors
    bool isCircle = false;
    std::array<std::pair<Vec2, Vec2>, 2> places{}; // The ends of the lines that it goes between, or the same point twice
    double radius = 0.0;                          // Of a circle around the first place
    double start = 0.0;                           // Of an arc, in radians counter-clockwise from the right
    double sweep = 0.0;
    Vec2 middle{};
    Vec2 away{}; // From there to its text
};

/// What a view shows, in millimetres of the model.
struct ViewGeometry {
    std::vector<DrawnCurve> curves;
    std::vector<SourceEdge> edges;
    /// The sides of round faces that are seen from the side. They are drawn, but are no edges of the model. Only
    /// what the user picks holds on to them.
    std::vector<SourceEdge> sides;
    /// The circles of HoleCirclesOf. They are not `visible`, because the view decides whether it shows them.
    std::vector<SourceEdge> holeCircles;
    std::vector<CenterMark> marks;
    std::vector<CenterMark> arcMarks; // Of arcs that are less than half a circle, such as rounded corners
    std::vector<CenterLine> centerLines;
    std::vector<CutFace> cuts;
    std::vector<Hole> holes;
    std::vector<ViewThread> threads;
    std::vector<ThreadLine> threadLines;
    std::vector<FlatBend> bends; // Of a flat pattern
    std::vector<FlatPunch> punches;
    std::vector<ViewSize> sizes; // Of the model, which can become dimensions
    std::vector<BuildingLabel> labels;
    Vec2 low{};
    Vec2 high{};
    std::vector<Region> clips;          // Only what lies in all of these is shown
    std::vector<double> breakOutDepths; // How deep each break-out of the view goes, from the front of the model
    std::string error; // Why there is nothing to see
    std::string overlayError; // Why an overlay is missing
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
    std::array<double, 3> color{0.72, 0.76, 0.81}; // Red, green and blue from 0 to 1, for shaded views
    std::vector<ModelThread> threads{};
    bool staysWhole = false; // A bolt or the like, which sections usually do not cut
};

/// The parts of an assembly drawn apart, or some of them left out.
struct Arrangement {
    int id = 0; // Not 0
    std::map<std::string, Vec3> moved;
    std::set<std::string> hidden;
    bool trails = true;
};

/// What one of the files of a drawing shows, see Source.
struct ModelSource {
    std::shared_ptr<class Model> model; // Null when the file cannot be used
    std::string error{};                // Why not
};

/// The bodies of a model with a joint or a parameter at another value.
using Poser = std::function<kernel::Result<std::vector<ModelBody>>(const Overlay& overlay)>;

/// The ID of the lines that the user draws in a draft view, for dimensions. No body of a document has it.
inline constexpr const char* kDraftBody = "draft";

/// The body in the anchors of a dimension that shows a size of the model. The edge is the ID of the size.
inline constexpr const char* kSizeBody = "size";

/// The ID of the bodies that are weld beads. No body of a document has it.
inline constexpr const char* kWeldBody = "weld";

/// The bodies that a drawing shows, at one moment. Views are worked out when they are first asked
/// for and then kept. Not for use by several threads at once, but it can use one of its own.
class Model {
public:
    /// Bodies that are meshes are left out.
    explicit Model(std::vector<ModelBody> bodies, std::vector<ModelAnnotation> annotations = {},
                   std::vector<Arrangement> arrangements = {}, std::vector<FlatSheet> flats = {});
    /// For a drawing with several files, by the ID of the source. Each view shows the one that it belongs to.
    [[nodiscard]] static std::shared_ptr<Model> Of(std::map<int, ModelSource> sources);
    ~Model();
    Model(const Model&) = delete;
    Model& operator=(const Model&) = delete;

    /// For overlays that move a joint or change a parameter. It runs on the thread that asks for the view.
    void SetPoser(Poser poser);
    /// The sizes that it is made with. Call it before the first view is asked for.
    void SetDimensions(std::vector<ModelDimension> dimensions);
    /// For the views of a building. Call it before the first view is asked for.
    void SetBuilding(BuildingPainter painter);

    [[nodiscard]] bool Empty() const;
    /// `source` does not matter in a drawing with one model only.
    [[nodiscard]] const std::vector<ModelAnnotation>& Annotations(int source = 0) const;
    /// Those on the bodies that a view shows, see View::bodies.
    [[nodiscard]] std::vector<ModelAnnotation> Annotations(const Sheet& sheet, const View& view) const;
    /// Never null. `view` must belong to `sheet`, together with the views that it depends on.
    [[nodiscard]] std::shared_ptr<const ViewGeometry> Geometry(const Sheet& sheet, const View& view) const;
    /// The faces of a view as they are lit, between the places on the sheet of the corners `low` and `high`
    /// of its geometry. Null for a flat pattern and for a view that shows nothing.
    [[nodiscard]] std::shared_ptr<const Raster> Shading(const Sheet& sheet, const View& view) const;
    [[nodiscard]] const std::vector<FlatSheet>& Flats(int source = 0) const;
    /// The IDs of the bodies that a new section should not cut, see View::whole.
    [[nodiscard]] std::vector<std::string> StayingWhole(int source = 0) const;

    // --- In the background ---
    /// From now on, Geometry waits for a new view only for the time of `patience`. After that it
    /// returns one that is `pending`, and the view is worked out on another thread.
    void WorkInBackground();
    inline static std::chrono::milliseconds patience{80}; // So that small models never flicker
    /// `call` runs on the other thread after each view, and never after this was called again.
    void OnFinished(std::function<void()> call) const;
    /// How many views are being worked out, or wait for it.
    [[nodiscard]] int Waiting() const;
    /// How often Geometry has returned a view that was `pending`. When this did not change while something was
    /// made from views, all of them were finished. Waiting cannot tell, because a view may finish in between.
    [[nodiscard]] int Guesses() const;
    /// Drops the views that wait. They stay `pending` until Continue. A view that is being worked
    /// out at this moment is still finished.
    void Stop() const;
    void Continue() const;
    [[nodiscard]] bool IsStopped() const;

private:
    friend class ViewRequest; // Finds or asks for the lines of one view
    struct Impl;
    std::shared_ptr<Impl> impl_; // Shared with the work in the background
};

} // namespace spark3d::drawing
