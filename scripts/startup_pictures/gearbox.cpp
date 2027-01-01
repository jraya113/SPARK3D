#include "part_shapes.hpp"

#include "spark3d/generators/gears.hpp"
#include "spark3d/kernel/occt_shape.hpp"

#include <BRepPrimAPI_MakeBox.hxx>

#include <cmath>
#include <stdexcept>

namespace spark3d::startup_pictures {

namespace {

template <class T>
T Need(const kernel::Result<T>& result) {
    if (!result.ok) {
        throw std::runtime_error(result.error);
    }
    return result.value;
}

/// The ring gear with its screws. `rim` is the radius at the bottom of its teeth.
void AddRing(Bodies& bodies, const generators::GearSpec& gears, double& rim) {
    generators::GearSpec spec = gears;
    spec.kind = generators::GearKind::Internal;
    spec.teeth = gears.matingTeeth;
    spec.matingTeeth = 60;
    spec.helixAngle = -gears.helixAngle;
    spec.rim = 9;
    const auto facts = Need(generators::DescribeGears(spec));
    rim = facts.matingRootDiameter / 2;
    // It is made around its gear at the origin. Here its own middle has to be there, with teeth between those of the planets.
    TopoDS_Shape ring = kernel::OcctShape(Need(generators::MakeMatingGear(spec)));
    ring = Turned(Moved(ring, facts.centerDistance, 0, 0), 3);
    const double around = rim + 4.9;
    const double seat = spec.width - 4.2;
    const TopoDS_Shape screw = Screw("M4", 20);
    Bodies screws;
    for (int i = 0; i < 12; ++i) {
        const double angle = (i * 30 + 15) * kPi / 180;
        const double x = around * std::cos(angle);
        const double y = around * std::sin(angle);
        ring = Cut(ring, Cylinder(2.2, 60, -20, x, y));
        ring = Cut(ring, Cylinder(4.0, 20, seat, x, y));
        screws.push_back({Moved(screw, x, y, seat, i * 17), Look("steel_black_oxide")});
    }
    bodies.push_back({ring, Look("anodized_blue")});
    bodies.insert(bodies.end(), screws.begin(), screws.end());
}

TopoDS_Shape Housing(double rim) {
    const double outer = rim + 9;
    TopoDS_Shape housing = Ring(rim - 1, outer + 1.5, -16, -0.3, 1.2);
    housing = Fuse(housing, Ring(20, outer + 1.5, -22, -14, 1.2));
    for (int i = 0; i < 4; ++i) {
        const double angle = (i * 90 + 45) * kPi / 180;
        const double x = (outer + 7) * std::cos(angle);
        const double y = (outer + 7) * std::sin(angle);
        housing = Fuse(housing, Cylinder(10, 10, -22, x, y));
        housing = Cut(housing, Cylinder(4.5, 60, -40, x, y));
    }
    return housing;
}

} // namespace

Bodies Gearbox() {
    generators::GearSpec spec;
    spec.module = 2.0;
    spec.teeth = 24;
    spec.matingTeeth = 18;
    spec.width = 18;
    spec.backlash = 0.12;
    spec.helixAngle = 18;
    const double distance = Need(generators::DescribeGears(spec)).centerDistance;
    generators::GearBody sunBody;
    sunBody.bore = 18;
    sunBody.keyway = true;
    generators::GearBody planetBody;
    planetBody.bore = 15;

    Bodies bodies;
    bodies.push_back({kernel::OcctShape(Need(generators::MakeGear(spec, sunBody))), Look("steel_machined")});
    const TopoDS_Shape planet = kernel::OcctShape(Need(generators::MakeMatingGear(spec, planetBody)));
    for (int i = 0; i < 3; ++i) {
        bodies.push_back({Turned(planet, 120 * i), Look("brass", 0.17F)});
    }
    double rim = 0;
    AddRing(bodies, spec, rim);
    bodies.push_back({Housing(rim), Look("aluminum_cast")});
    // The planets turn on pins of a plate below them.
    bodies.push_back({Ring(10, distance + 13, -7, -1, 0.8), Look("steel_black_oxide")});
    for (int i = 0; i < 3; ++i) {
        const double x = distance * std::cos(i * 120 * kPi / 180);
        const double y = distance * std::sin(i * 120 * kPi / 180);
        bodies.push_back({Moved(Ring(0.01, 5, -5, 24, 0.7), x, y, 0), Look("steel_polished")});
        bodies.push_back({Moved(Ring(5, 7.4, 0.2, 18.4, 0.3), x, y, 0), Look("bronze")});
        bodies.push_back({Moved(Ring(5, 9.5, 18.4, 20.4, 0.4), x, y, 0), Look("steel_polished", 0.14F)});
    }
    // The shaft with its key
    const TopoDS_Shape shaft =
        Revolve({{0, -40}, {8, -40}, {9, -39}, {9, 20}, {8, 21}, {8, 46}, {6.8, 47.2}, {0, 47.2}});
    const TopoDS_Shape groove = Moved(BRepPrimAPI_MakeBox(4.0, 10.0, 18.0).Shape(), -2, 5, 26);
    bodies.push_back({Cut(shaft, groove), Look("steel_polished", 0.12F)});
    bodies.push_back({Moved(BRepPrimAPI_MakeBox(4.0, 5.0, 17.0).Shape(), -2, 5, 26.5), Look("gold")});
    return bodies;
}

} // namespace spark3d::startup_pictures
