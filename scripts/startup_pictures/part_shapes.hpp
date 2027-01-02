#pragma once

// What the parts in the pictures of the startup screen are made from.

#include "spark3d/render/material.hpp"

#include <TopoDS_Shape.hxx>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>

#include <numbers>
#include <utility>
#include <vector>

namespace spark3d::startup_pictures {

inline constexpr double kPi = std::numbers::pi;

struct Body {
    TopoDS_Shape shape;
    render::Material material;
};
using Bodies = std::vector<Body>;

// Each makes the bodies of one picture, in millimeters, with Z up.
Bodies TurboWheel();
Bodies Gearbox();
Bodies House();
Bodies Drone();
Bodies RadialEngine();
Bodies RocketEngine();
Bodies Safe();

/// A material of the renderer, by its ID. `roughness` replaces that of the material. Throws when there is none.
render::Material Look(const char* id, float roughness = -1.0F);

/// A point of a half section: the distance from the Z axis, and the height.
using Section = std::vector<std::pair<double, double>>;

TopoDS_Shape Revolve(const Section& section);
/// A ring with cut edges. With a very small inner radius it is a disk.
TopoDS_Shape Ring(double inner, double outer, double bottom, double top, double chamfer);
TopoDS_Shape Torus(double radius, double thickness, double height);
TopoDS_Shape Cylinder(double radius, double length, double bottom = 0.0, double x = 0.0, double y = 0.0);
TopoDS_Shape Rod(const gp_Pnt& from, const gp_Pnt& to, double radius);
/// A box around the Z axis with round corners and round edges at the top.
TopoDS_Shape RoundBox(double width, double depth, double bottom, double top, double corner, double edge);
/// A prism with six sides.
TopoDS_Shape Hexagon(double radius, double bottom, double height);
/// A round bar along a smooth curve through the points.
TopoDS_Shape Tube(const std::vector<gp_Pnt>& points, double radius);
/// A socket head screw of the library, with the lower face of its head at the origin.
TopoDS_Shape Screw(const char* size, double length);

TopoDS_Shape Cut(const TopoDS_Shape& body, const TopoDS_Shape& tool);
TopoDS_Shape Fuse(const TopoDS_Shape& a, const TopoDS_Shape& b);

/// Turned around the Z axis, in degrees, and then moved.
TopoDS_Shape Moved(const TopoDS_Shape& shape, double x, double y, double z, double turn = 0.0);
TopoDS_Shape Turned(const TopoDS_Shape& shape, double degrees, const gp_Dir& axis = gp_Dir(0, 0, 1));

} // namespace spark3d::startup_pictures
