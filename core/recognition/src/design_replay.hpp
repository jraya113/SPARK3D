#pragma once

#include "cadir.hpp"
#include "feature_list.hpp"
#include "profile_sketch.hpp"
#include "sheet_bends.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/generators/threads.hpp"
#include "spark3d/recognition/design_history.hpp"
#include "steps.hpp"

#include <cmath>
#include <cstddef>
#include <cstring>
#include <initializer_list>
#include <map>
#include <numbers>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Private to core/recognition: builds an imported part again, step by step, and checks each step against the part.
namespace spark3d::recognition::replay {

using cadir::Design;
using cadir::Json;
using document::FeatureNode;
using document::FeatureType;
using kernel::Plane3;

inline constexpr double kDegrees = 180.0 / std::numbers::pi;
inline constexpr double kSamePlace = 1.0e-3;

/// Why a step cannot be rebuilt.
struct Problem {
    std::string why;
};

/// A step that does nothing to the part, such as a hole beside it.
struct NoEffect {};

/// A sketch that is in the document.
struct PlacedSketch {
    std::string feature;
    Plane3 plane;
    gp_Dir normal; // In the file. The plane may point the other way
    std::map<std::string, int> curves; // The IDs in the sketch, by those in the file
    [[nodiscard]] bool IsTurned() const { return DirectionOf(plane.normal).Dot(normal) < 0.0; }
};

template <typename Enum>
double AsNumber(Enum value) {
    return static_cast<double>(value);
}

/// The outward normal of a face at a point on it.
std::optional<gp_Dir> NormalAt(const TopoDS_Face& face, const gp_Pnt& p);

/// How far a rounding or a bevel stays away from the edge that it took off.
struct Blend {
    double first = 0.0;
    double second = 0.0;
    bool chamfer = false;

    [[nodiscard]] double Gap(double turn) const { // `turn` is the angle between the normals of the faces
        if (!chamfer) {
            return first * (1.0 / std::cos(0.5 * turn) - 1.0);
        }
        const double corner = std::numbers::pi - turn;
        const double across = std::sqrt(first * first + second * second - 2.0 * first * second * std::cos(corner));
        return first * second * std::sin(corner) / across;
    }
};

class HoleReplay;
class ExtrusionReplay;

class Replay : public FeatureList {
public:
    /// `sheet` says which of the possible first sheets is taken.
    Replay(const Design& design, TopoDS_Shape original, const RecognitionOptions& options, std::size_t sheet)
        : FeatureList(options.bodyId, options.firstFeatureNumber), design_(design), original_(std::move(original)), bodyId_(options.bodyId), deadline_(options.secondsAtMost, options.cancelled), sheet_(sheet) {}

    RebuiltHistory Run();

    [[nodiscard]] bool HasOtherSheets() const { return otherSheets_; }

private:
    friend class HoleReplay; // Makes the holes of a design history again
    friend class ExtrusionReplay; // Makes an extrusion of a design history again
    using Candidate = std::vector<FeatureNode>;

    /// A thread that is only written down and changes no face, or a part of a sheet metal step that
    /// is listed on its own.
    [[nodiscard]] bool IsNote(const Json& operation) const;

    void Make(const std::string& kind, const Json& what, const std::string& id);

    // ---- Trying things out ------------------------------------------------------------------

    /// The volume that is in one of the two solids only.
    [[nodiscard]] double DifferenceFromOriginal() const;

    /// Adds the first candidate that works. With `compare`, the file does not say which one is
    /// right, and the one that gets closest to the finished part is taken.
    void AddOneOf(const std::vector<Candidate>& candidates, bool compare, const std::string& otherwise);

    FeatureNode Step(FeatureType type, const char* usual);

    // ---- Sketches ---------------------------------------------------------------------------

    /// The sketch that all picks are in.
    static std::string SketchOf(const std::vector<cadir::Pick>& picks);

    /// Puts a sketch into the document, unless an earlier step did.
    PlacedSketch Sketch(const std::string& id);

    PlacedSketch Keep(const std::string& id, FeatureNode node, const ProfileSketch& drawing, PlacedSketch out);

    /// A sketch of points that lie in one plane.
    PlacedSketch Marks(const std::string& id, const std::vector<gp_Pnt>& points, const gp_Dir& normal);

    /// The areas that a step picked. Empty when it takes the whole sketch.
    std::vector<document::AreaRef> AreasOf(const std::vector<cadir::Pick>& picks, const PlacedSketch& sketch) const;

    kernel::BooleanOp OperationOf(const Json& output) const;

    static void Refuse(const Json& what, std::initializer_list<std::pair<const char*, const char*>> options);

    // ---- Steps ------------------------------------------------------------------------------

    void Extrude(const Json& what);

    /// The angles in degrees at which flat faces of the finished part lean against the way of a sketch.
    [[nodiscard]] std::vector<double> SlantsIn(const PlacedSketch& sketch) const;

    /// The distances of the flat faces of the finished part from a sketch, on one side of it.
    [[nodiscard]] std::vector<double> LengthsIn(const PlacedSketch& sketch, bool ahead) const;

    void Revolve(const Json& what);

    /// The screw size of a tapped hole, such as "M4x0.7", when it fits the drill.
    static std::optional<std::pair<double, double>> ThreadIn(const std::string& size, double drill);

    /// How deep a round hole goes in the finished part, seen from `at`.
    [[nodiscard]] std::vector<double> DepthsIn(const gp_Pnt& at, const gp_Dir& into, double diameter) const;

    /// A sketch of hole centers can have other points too. Where the finished part has some of the
    /// holes, the points without one are left out. Empty when it has none of them.
    [[nodiscard]] std::vector<gp_Pnt> WithoutLoosePoints(const std::vector<gp_Pnt>& places, const gp_Dir& into, double diameter) const;

    /// How much of a shape an endless drill of this size would take away.
    [[nodiscard]] static double VolumeInDrill(const TopoDS_Shape& shape, const gp_Pnt& at, const gp_Dir& way, double diameter);

    void Hole(const Json& what);

    /// The edges of the body that lie where the file says.
    [[nodiscard]] std::vector<std::string> EdgesAt(const Json& witness) const;

    /// The edges that the finished part no longer has, and that are as far away from it as this
    /// rounding or bevel would leave them.
    [[nodiscard]] std::vector<std::string> EdgesTakenOff(const Blend& blend) const;

    using EdgeIds = std::vector<std::string>;

    /// The edges of one set of a rounding or a bevel. When the file does not say where all of them are,
    /// there are several answers, and the likely one comes first.
    [[nodiscard]] std::vector<EdgeIds> EdgesOf(const Json& selection, const Blend& blend) const;

    /// The same edges, with those that touch each other in groups of their own.
    [[nodiscard]] std::vector<EdgeIds> Chains(const EdgeIds& ids) const;

    void RoundOrBevel(const Json& what, bool chamfer);

    void AddBlend(FeatureNode f, const Blend& blend, const std::vector<EdgeIds>& edges);

    // ---- Sheet metal ------------------------------------------------------------------------

    void SheetMetal(const Json& what);

    void SetRule(FeatureNode& f) const;

    /// The first sheet: a flat one with the outline of a sketch, or one that follows its lines.
    void BaseFlange(std::optional<double> width);

    /// The ends that a sheet may have when the finished part reaches this far. A wall at its end can
    /// begin at the sheet or take a piece of it away, so several are possible. The likeliest is first.
    /// Ends that the finished part still has as a flat face in the sheet come before all others.
    [[nodiscard]] std::vector<double> EndsNear(std::vector<double> ends, double reach, const std::vector<double>& flat) const;

    /// How far flat faces of the finished part that cross the body, a very wide sheet, are away from
    /// its sketch. They look away from the sketch, because the sheet ends there.
    [[nodiscard]] std::vector<double> FlatEnds(const PlacedSketch& sketch) const;

    /// How far a sheet may go from a sketch: to a flat face of the finished part, or to a bend.
    [[nodiscard]] std::vector<double> SheetEnds(const PlacedSketch& sketch, bool ahead) const;

    struct Wall {
        double width = 0.0;
        double height = 0.0;
    };

    /// The size of the wall that a sketch of a flange shows.
    Wall WallOf(const std::string& id) const;

    /// Walls along edges of the sheet. The file has a sketch of each wall, but not its edge. The
    /// bends of the finished part show where they are.
    void EdgeFlange(std::optional<double> height, std::optional<double> angle);

    /// Lets the sheet grow up to a bend that is away from its edge, where the finished part shows it.
    bool Extend(const Wall& wall, const std::vector<SheetBend>& bends, double turn, const std::string& name);

    FeatureNode Again(const FeatureNode& f, std::string name);

    void OfferWall(FeatureNode f, const FlangePlace& place, const Wall& wall, std::vector<Candidate>& out) const;

    void Shell(const Json& what);

    /// Flat faces of the body with the distances of the finished part's faces behind them.
    [[nodiscard]] std::vector<std::pair<std::string, double>> OtherWalls(const EdgeIds& open, double usual) const;

    /// A point of a flat face that is further than `margin` away from its border.
    static std::optional<gp_Pnt> PointWellInside(const TopoDS_Face& face, double margin);

    /// The features that a pattern repeats. Empty repeats the whole body.
    [[nodiscard]] std::vector<std::string> SeedsOf(const Json& seeds) const;

    /// Sets the direction of a row, and returns -1 when the row goes the other way.
    double SetRow(FeatureNode& f, const gp_Dir& way, std::size_t which) const;

    void Pattern(const Json& what);

    [[nodiscard]] static bool IsOneSided(const Json& run);

    /// How many places there are, and how far it is from one to the next.
    [[nodiscard]] std::pair<double, double> Spacing(const Json& spacing, const char* pitch, const char* span) const;

    void SetPlane(FeatureNode& f, const cadir::PlaneAt& plane);

    /// Returns -1 when the axis that was found points the other way.
    double SetAxis(FeatureNode& f, const gp_Ax1& axis) const;

    const Design& design_;
    TopoDS_Shape original_;
    std::string bodyId_;
    Deadline deadline_;
    std::string name_; // Of the step that is being made
    bool isPartlyRead_ = false; // Whether the file says more about it than could be read
    std::string lastSketch_; // The one before the step
    std::vector<std::string> nextSketches_; // Those between the step and the next one
    std::optional<cadir::SheetRule> rule_;
    std::size_t sheet_ = 0;
    bool otherSheets_ = false;
    std::map<std::string, PlacedSketch> sketches_;
    std::map<std::string, std::string> made_; // Features by the IDs of their steps
};

} // namespace spark3d::recognition::replay
