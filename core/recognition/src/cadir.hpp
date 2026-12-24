#pragma once

#include <TopoDS_Edge.hxx>
#include <gp_Ax1.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>
#include <nlohmann/json.hpp>

#include <initializer_list>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace spark3d::recognition::cadir {

using Json = nlohmann::json;

/// The value of a key, or null when `j` is no object or has no such key.
[[nodiscard]] const Json& At(const Json& j, const char* key);
/// The same for a way of keys.
[[nodiscard]] const Json& At(const Json& j, std::initializer_list<const char*> keys);
[[nodiscard]] std::string Text(const Json& j);
/// The `kind` of a tagged value, or empty.
[[nodiscard]] std::string Kind(const Json& j);

struct PlaneAt {
    gp_Pnt origin;
    gp_Dir normal;
};

/// A curve of a sketch, where it lies in space.
struct Curve {
    std::string id;
    TopoDS_Edge edge;
    bool construction = false;
};

struct DrawnSketch {
    gp_Pnt origin;
    gp_Dir normal;
    gp_Dir x; // Its first axis
    std::vector<Curve> curves;
    std::vector<gp_Pnt> marks; // Points that belong to no curve
    bool whole = true;         // False when there are curves that could not be read
};

/// One thing that a step was applied to.
struct Pick {
    std::string kind; // Of its target, such as "sketch"
    const Json* target = nullptr;
    const Json* witness = nullptr; // Where it was. Null when the file does not say
};

/// What the bends of a sheet metal part share.
struct SheetRule {
    double thickness = 0.0;
    double radius = 0.0; // On the inside
    std::optional<double> kFactor;
};

/// The design history in the JSON text that cadmpeg writes. Lengths are in mm and angles in radians.
class Design {
public:
    /// Throws nlohmann::json::exception when the text is no JSON.
    explicit Design(std::string_view text);

    /// The steps in the order in which they were made.
    [[nodiscard]] const std::vector<const Json*>& Steps() const { return steps_; }
    [[nodiscard]] const Json* Step(const std::string& id) const;

    [[nodiscard]] std::optional<double> Number(const Json& dimension) const;
    [[nodiscard]] std::optional<SheetRule> SheetRuleOf(const std::string& id) const;
    [[nodiscard]] bool IsTrue(const Json& dimension) const;
    [[nodiscard]] std::string Words(const Json& dimension) const;

    /// Empty when the file does not name any.
    [[nodiscard]] static std::vector<Pick> PicksOf(const Json& selection);
    [[nodiscard]] std::optional<DrawnSketch> SketchOf(const std::string& id) const;

    /// Where a point of a sketch lies in space, or nothing when it is something else.
    [[nodiscard]] std::optional<gp_Pnt> SketchPointOf(const std::string& id) const;

    /// The sketch that a point or a curve is in.
    [[nodiscard]] std::string SketchWith(const std::string& entity) const;

    [[nodiscard]] static std::optional<gp_Pnt> PointIn(const Json& xyz);
    [[nodiscard]] static std::optional<gp_Dir> DirectionIn(const Json& xyz);
    /// These follow a plane or an axis to the datum that it was placed on.
    [[nodiscard]] std::optional<PlaneAt> PlaneOf(const Json& construction, int depth = 0) const;
    [[nodiscard]] std::optional<gp_Ax1> AxisOf(const Json& construction, int depth = 0) const;

private:
    [[nodiscard]] const Json* DatumOf(const Json& construction) const;

    Json design_;
    std::map<std::string, const Json*> parameters_;
    std::map<std::string, const Json*> features_;
    std::map<std::string, const Json*> sketches_;
    std::map<std::string, const Json*> sheetRules_;
    std::map<std::string, std::vector<const Json*>> entities_; // By sketch
    std::vector<const Json*> steps_;
};

} // namespace spark3d::recognition::cadir
