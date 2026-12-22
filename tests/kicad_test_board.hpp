#pragma once

#include <string>

/// A 40 × 20 mm board made for these tests: a connector turned by 90 degrees, a resistor on the
/// bottom side and a mounting hole. Written the way KiCad 7 does.
inline std::string TestBoard() {
    return R"kicad((kicad_pcb (version 20221018) (generator pcbnew)
  (general (thickness 1.2))
  (layers (0 "F.Cu" signal) (31 "B.Cu" signal) (44 "Edge.Cuts" user))
  (net 0 "") (net 1 "GND") (net 2 "OUT")
  (footprint "Connector_PinHeader_2.54mm:PinHeader_1x02" (layer "F.Cu")
    (at 110 60 90)
    (fp_text reference "J1" (at 0 -2.33 90) (layer "F.SilkS"))
    (fp_text value "Power \"in\"" (at 0 4.87 90) (layer "F.Fab"))
    (pad "1" thru_hole rect (at 0 0 90) (size 1.7 1.7) (drill 1) (layers "*.Cu" "*.Mask") (net 1 "GND") (pinfunction "Pin_1") (pintype "passive"))
    (pad "2" thru_hole oval (at 0 2.54 90) (size 1.7 1.7) (drill 1) (layers "*.Cu" "*.Mask") (net 2 "OUT")))
  (footprint "Resistor_SMD:R_0603" (layer "B.Cu")
    (at 125 65)
    (fp_text reference "R1" (at 0 0) (layer "B.SilkS"))
    (fp_text value "10k" (at 0 0) (layer "B.Fab"))
    (pad "1" smd roundrect (at -0.8 0) (size 0.8 0.95) (layers "B.Cu") (net 2 "OUT"))
    (pad "2" smd roundrect (at 0.8 0) (size 0.8 0.95) (layers "B.Cu") (net 1 "GND")))
  (footprint "MountingHole:MountingHole_3.2mm" (layer "F.Cu")
    (at 135 55)
    (fp_text reference "H1" (at 0 0) (layer "F.SilkS"))
    (fp_text value "Hole" (at 0 0) (layer "F.Fab"))
    (pad "" np_thru_hole circle (at 0 0) (size 3.2 3.2) (drill 3.2) (layers "*.Cu")))
  (gr_line (start 100 50) (end 100 70) (layer "Edge.Cuts") (width 0.1))
  (gr_line (start 100 70) (end 130 70) (layer "Edge.Cuts") (width 0.1))
  (gr_arc (start 130 70) (mid 140 60) (end 130 50) (layer "Edge.Cuts") (width 0.1))
  (gr_line (start 130 50) (end 100 50) (layer "Edge.Cuts") (width 0.1))
  (gr_line (start 0 0) (end 300 300) (layer "F.SilkS") (width 0.1))
))kicad";
}
