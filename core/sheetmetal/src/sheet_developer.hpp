#pragma once

#include "sheet_development.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_List.hxx>
#include <TopoDS_Wire.hxx>

#include <limits>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace spark3d::sheetmetal {

using EdgeFaces = NCollection_IndexedDataMap<TopoDS_Shape, NCollection_List<TopoDS_Shape>, TopTools_ShapeMapHasher>;

inline constexpr char kNotASheet[] =
    "Part of the body is not a sheet of the same thickness that is joined by bends, so it cannot be unfolded";

/// Unfolds a solid: begins with one face and goes on over the bends.
class SheetDeveloper {
public:
    SheetDeveloper(const TopoDS_Solid& solid, const UnfoldOptions& options);
    kernel::Result<DevelopmentPtr> Run();

private:
    [[nodiscard]] const TopoDS_Face& Face(int i) const;
    [[nodiscard]] int RegionOf(int face) const;
    std::string PlaceFirst();
    /// How thick the body is behind a face. Very large for a face that does not exist.
    [[nodiscard]] double DepthAt(int face) const;
    /// Begins with a round face, at the free end of the row of bends that it belongs to.
    std::string PlaceRolled(int face);
    void AddRegion(int face, SheetRegion region);
    /// The face on the other side of an edge, or 0.
    [[nodiscard]] int Across(const TopoDS_Shape& edge, int face) const;
    [[nodiscard]] bool RunsOn(int from, int to, const gp_Pnt& middle) const;
    std::string Spread();
    /// Nothing when the round face is not a bend of the sheet, such as a rounded edge.
    std::optional<SheetRegion> MakeBend(int face, const TopoDS_Edge& edge, const BRepAdaptor_Curve& line,
                                        const gp_Pnt& middle, const gp_Trsf& entry) const;
    static TopAbs_Orientation OrientationIn(const TopoDS_Face& face, const TopoDS_Shape& edge);

    // --- Lines for forming ---
    /// Whether a point lies on this flat piece: 1 on the side that faces the viewer, -1 on the far side.
    [[nodiscard]] int SideOf(const SheetRegion& region, const gp_Pnt& point) const;
    std::string PlaceMarks();
    /// The middle of a punch is usually a hole, so the sheet around it says on which piece it lies.
    std::string PlacePunches();

    // --- Outline ---
    /// Whether the sheet goes on behind this edge of a region.
    [[nodiscard]] bool IsShared(const TopoDS_Shape& edge, int face) const;
    /// Whether a face lies on the far side of the sheet.
    [[nodiscard]] bool IsFarSide(int face) const;
    struct Opening {
        std::set<int> walls;
        bool reachesFarSide = false;
        bool staysInSheet = true;
        double smallestCircle = std::numeric_limits<double>::max(); // Around the middle of the loop
    };

    /// Follows the walls of an opening from its edge on this side of the sheet.
    Opening Follow(const SheetRegion& region, const TopoDS_Wire& loop) const;
    /// Whether the sheet itself is raised there, like in a dimple, and nothing stands on it.
    [[nodiscard]] bool IsPressed(const Opening& opening) const;
    std::string FindOutline();
    /// Everything that is not part of the sheet would be missing in the flat pattern.
    std::string CheckRest();

    const UnfoldOptions& options_;
    SheetDevelopment result_;
    ShapeMap faces_;
    EdgeFaces edgeFaces_;
    std::vector<int> regionOf_; // By 1-based face, -1 for none
    std::set<int> formFaces_;   // Faces of punched shapes
};

} // namespace spark3d::sheetmetal
