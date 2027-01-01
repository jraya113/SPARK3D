#include "feature_schema.hpp"

#include "spark3d/document/document_file.hpp"
#include "spark3d/document/feature_params.hpp"
#include "spark3d/document/rocket_parts.hpp"
#include "spark3d/document/space_sketch.hpp"
#include "spark3d/generators/harness_plan.hpp"
#include "spark3d/generators/profiles.hpp"
#include "spark3d/package/json_numbers.hpp"
#include "spark3d/rocketry/materials.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <memory>
#include <optional>
#include <string_view>

namespace spark3d::services::automation {

using namespace document;

namespace {

struct TypeText {
    FeatureType type;
    const char* text;
    const char* uses; // The fields beside its parameters, separated by spaces
};

constexpr std::array kTypeTexts{
    TypeText{FeatureType::Box, "A box with one corner at the origin point", "origin"},
    TypeText{FeatureType::Cylinder, "A cylinder that stands on the origin point", "origin direction"},
    TypeText{FeatureType::Sphere, "A sphere around the origin point", "origin"},
    TypeText{FeatureType::Cone, "A cone or a truncated cone", "origin direction"},
    TypeText{FeatureType::Torus, "A ring around the origin point", "origin direction"},
    TypeText{FeatureType::ExtrudeRect, "A rectangle on a frame, extruded. Prefer Sketch with ExtrudeSketch", "frame direction"},
    TypeText{FeatureType::ExtrudeCircle, "A circle on a frame, extruded. Prefer Sketch with ExtrudeSketch", "frame direction"},
    TypeText{FeatureType::ExtrudePolygon, "A polygon on a frame, extruded. Prefer Sketch with ExtrudeSketch", "frame direction polygon"},
    TypeText{FeatureType::RevolveRect, "A rectangle on a frame, turned. Prefer Sketch with RevolveSketch", "frame origin direction"},
    TypeText{FeatureType::LoftCircles, "A smooth body between two circles", "frame"},
    TypeText{FeatureType::Boolean, "Joins, cuts or intersects two bodies", "body toolBody operation"},
    TypeText{FeatureType::Fillet, "Rounds edges, or all edges around faces. With set2Edges to set4Edges, that many edges at the end of edges have the radius of their set. With middleFaces and sideFaces, it is a full round: faces has the faces of one side, then the ones that go away, then those of the other side", "body edges faces"},
    TypeText{FeatureType::Chamfer, "Bevels edges, or all edges around faces", "body edges faces"},
    TypeText{FeatureType::PushPullFace, "Moves a flat face along its normal", "body face"},
    TypeText{FeatureType::Shell, "Hollows a body and leaves the given faces open. A negative thickness keeps the outside, a positive one the inside", "body faces"},
    TypeText{FeatureType::DeleteFaces, "Removes faces and closes the gap", "body faces"},
    TypeText{FeatureType::OffsetFace, "Moves a face of any shape along its normal", "body face"},
    TypeText{FeatureType::MoveFace, "Shifts a face", "body face"},
    TypeText{FeatureType::RotateFace, "Tilts a face around the axis given by origin and direction", "body face origin direction"},
    TypeText{FeatureType::Hole, "A drilled hole in a flat face, at the point at or at an offset from the center of the face, measured without its holes. With a sketch instead, one hole at each of its loose points. A round edge puts it at the center, and one or two straight edges at edgeDistance1 and edgeDistance2 from them", "body face at sketch edges"},
    TypeText{FeatureType::Thread, "A thread on a round face", "body face"},
    TypeText{FeatureType::Rib, "A rib on a flat face", "body face"},
    TypeText{FeatureType::Draft, "Leans faces for a mold, from the base of the body, from a plane, or away from a parting plane on both sides", "body face faces reference toolBody toolFace"},
    TypeText{FeatureType::Sweep, "A round bar along a simple path. Prefer SweepSketch", "origin references"},
    TypeText{FeatureType::PatternRectangular, "Copies a body or some features in rows. An edge can give the direction", "body references edges"},
    TypeText{FeatureType::PatternCircular, "Copies a body or some features around an axis, a round face or a work axis", "body references reference toolBody toolFace"},
    TypeText{FeatureType::Mirror, "Mirrors a body or some features on a standard plane, a work plane or a flat face", "body references reference toolBody toolFace"},
    TypeText{FeatureType::WorkPlane, "A plane to build on. Offset: from the parameter plane or a flat face. Angle: from a second plane, turned around a straight edge. Midway: between a flat face and a second plane. ThreePoints: work points in references. TwoEdges. Tangent: on a round face, parallel to a second plane and then turned by angleDeg. AlongPath: across edges, at distance from their start. The second plane is toolFace, a work plane in reference, or the parameter plane", "body face edges references reference toolBody toolFace"},
    TypeText{FeatureType::WorkAxis, "An axis to build on. Standard: through a point, or of a round face. Edge: along a straight edge, or through the center of a round one. TwoPoints: work points in references. TwoPlanes: a flat face, and toolFace, a work plane in reference or the parameter plane", "body face edges references reference toolBody toolFace"},
    TypeText{FeatureType::WorkPoint, "A point to build on: at coordinates, on an edge, where two edges meet, at the center of a round edge, or where a straight edge meets toolFace, a work plane in reference or the parameter plane", "body edges reference toolBody toolFace"},
    TypeText{FeatureType::Fastener, "A standard screw, nut or washer, on a face or at the origin point", "body face at origin"},
    TypeText{FeatureType::Mate, "Puts a face of one body on a face of another", "body face toolBody toolFace"},
    TypeText{FeatureType::Joint, "Connects two bodies so that they can move", "body face toolBody toolFace"},
    TypeText{FeatureType::SheetMetalFace, "A flat piece of sheet metal: a rectangle, or the outline of a sketch. With a body, the outline is joined to that sheet", "origin sketch body"},
    TypeText{FeatureType::SheetMetalFlange, "Bends up a flange on straight edges of a sheet metal body. It ends at toolFace when heightExtent is ToFace", "body edges toolBody toolFace"},
    TypeText{FeatureType::SheetMetalHem, "Folds over straight edges of a sheet metal body", "body edges"},
    TypeText{FeatureType::BoundaryPatch, "A surface inside a loop of edges, or inside the closed line of a sketch in reference", "body edges face reference"},
    TypeText{FeatureType::LoftSurface, "A surface between two circles", "origin"},
    TypeText{FeatureType::ExtendSurface, "Makes a surface larger", "body face"},
    TypeText{FeatureType::TrimSurface, "Cuts a surface with another body, a plane, a work plane, a flat face or a sketch", "body toolBody toolFace reference"},
    TypeText{FeatureType::StitchSurfaces, "Joins surfaces to one body", "toolBodies"},
    TypeText{FeatureType::ThickenFace, "Makes a solid from a face, or from faces that hang together", "body face faces"},
    TypeText{FeatureType::ImportedBody, "A body from another program. It cannot be added here", ""},
    TypeText{FeatureType::Sketch, "A flat sketch on a standard plane, a work plane or a flat face. Draw it with shapes", "body face reference shapes geometry"},
    TypeText{FeatureType::ExtrudeSketch, "Extrudes a sketch. With a body, it joins, cuts or intersects that body. With surface, the lines alone make a body without thickness. A thickness above 0 makes a thin wall along the lines. With start Face, it begins at the flat face in faces", "sketch body operation toolBody toolFace faces"},
    TypeText{FeatureType::RevolveSketch, "Turns a sketch around one of its axes or lines", "sketch body operation"},
    TypeText{FeatureType::SweepSketch, "Moves a sketch along a path: the sketch in references, or edges of toolBody. With rails 1, the last sketch in references is a guide rail. law changes size and twist along the path: rows of [part of the length from 0 to 1, size, twist in degrees]", "sketch references toolBody edges body operation law"},
    TypeText{FeatureType::LoftSketch, "A smooth body through the sketches in references, in order. The field sketch can hold a center line. With rails, that many sketches at the end of references are guide rails. It can begin at the flat face toolFace of toolBody, and end at the flat face named in face, on the first of toolBodies. match joins points of the sections: rows with one place for each section, which counts the sides of its outline, so 2.5 is the middle of the third side", "references sketch body operation toolBody toolFace toolBodies face match"},
    TypeText{FeatureType::RibSketch, "A rib from an open line in a sketch up to the body", "sketch body"},
    TypeText{FeatureType::CombineBodies, "Joins, cuts or intersects a body with others", "body toolBodies operation"},
    TypeText{FeatureType::SplitBody, "Cuts a body with a plane, a work plane, a flat face or a sketch line", "body reference toolBody toolFace"},
    TypeText{FeatureType::MoveBody, "Turns a body around an axis through the origin point and then shifts it", "body origin reference toolBody toolFace"},
    TypeText{FeatureType::ScaleBody, "Makes a body larger or smaller, seen from the origin point", "body origin"},
    TypeText{FeatureType::PatternSketch, "Copies a body or some features to the loose points of a sketch. The first point is the original", "body references sketch"},
    TypeText{FeatureType::PatternPath, "Copies a body or some features along the line in a sketch", "body references sketch"},
    TypeText{FeatureType::Coil, "Turns a sketch around an axis as a spring", "sketch body operation"},
    TypeText{FeatureType::Emboss, "Raises a sketch from a face or sinks it in", "sketch body face"},
    TypeText{FeatureType::Component, "A part from its own file, placed in an assembly. It cannot be added here", ""},
    TypeText{FeatureType::GearPair, "Two gears in mesh, or one of them, on a face or at the origin point", "body face at origin"},
    TypeText{FeatureType::Shaft, "A shaft of round sections, count of them in use, on a face or at the origin point", "body face at origin"},
    TypeText{FeatureType::Spring, "A spring, on a face or at the origin point. With toolFace, a compression or disc spring is pressed into the gap up to that parallel face, and follows it", "body face at origin toolBody toolFace"},
    TypeText{FeatureType::Bearing, "A standard bearing for the bore, on a face or at the origin point", "body face at origin"},
    TypeText{FeatureType::BoltedJoint, "Bolts through bodies, with holes, nuts and washers. They stand on the points or circles of a sketch, at one place, or in the holes of faces. diameter is in mm, for inch sizes too: 6.35 is 1/4-20 UNC. For those, the grades stand for SAE 5, SAE 8 and ASTM A574", "body toolBodies face faces at sketch"},
    TypeText{FeatureType::Frame, "Steel sections along the lines of the sketches in references, or edges of toolBody. size counts the sizes of the section from 0", "references toolBody edges"},
    TypeText{FeatureType::TrimMember, "Ends a member of a frame at a face of another body, or fits it around that body", "body toolBody toolFace"},
    TypeText{FeatureType::EndCap, "Closes the flat ends of a member with plates", "body faces"},
    TypeText{FeatureType::Gusset, "Stiffening plates in the corner between two flat faces", "body face toolBody toolFace"},
    TypeText{FeatureType::Pipe, "A bent tube or welded pipes along the lines of the sketches in references, or edges of toolBody. size counts the sizes of the standard from 0. Or it connects the IDs in faces, which are flat faces or round edges of any bodies, or sides such as body_1/top, and follows them when they move", "references toolBody edges faces"},
    TypeText{FeatureType::Harness, "A bundle of wires along the lines of the sketches in references, or edges of toolBody. Its ends count from 0. Or it connects the IDs in faces, which are flat faces or round edges of any bodies, or sides such as body_1/top. Those are its first ends. connector1, connector2 and so on put a plug on an end. Or harness gives the connectors with named pins and the wires between them, and then the parameters for wires and connectors are not used", "references toolBody edges faces harness"},
    TypeText{FeatureType::MoldSplit, "The cavity and core halves of a mold around a body. axis is the way they open. countX and countY above 1 put several parts into the mold. Each side face in faces has openings and gets a slide. The lines of the sketches in references, drawn where the halves meet, become the runner. They end on the part at a gate, and one end is away from it for the sprue", "body faces references"},
    TypeText{FeatureType::MoldCooling, "Bores for cooling water in one piece of a mold. axis is the way the mold opens, and flipped is for the piece above the part. count bores run along axis2, behind the part, or the lines of sketch say where they go", "body sketch"},
    TypeText{FeatureType::EjectorPins, "Pins through the core of a mold that push the part out, with their holes. diameter is a standard one: 2, 2.5, 3, 4, 5, 6, 8, 10, 12, 16, 20 or 25. The points of sketch say where they go, or count pins find places with the cavity half as toolBody", "body toolBody sketch"},
    TypeText{FeatureType::MoldBase, "The plates, guide pillars, return pins and screws around the core, which is body, and the cavity, which is toolBody. reference is the EjectorPins feature, or none. axis is the way the mold opens. The guides stand beside the halves along width. A width of 0 takes the smallest common size that fits", "body toolBody reference"},
    TypeText{FeatureType::Constraint, "Holds a face or edge of one component to one of another. Joints leave some motion free. Gear, Rack and Screw link joints, given as references. A joint with asBuilt has a face only on toolBody and joins the parts where they are. RigidGroup and ContactSet take toolBodies. Symmetry takes its middle plane in faces. A plane, axis or point of the assembly, such as origin/xy or the ID of a work feature, goes in face or toolFace without a body. One of a part is body_1/datum/origin/xy", "references body face faces toolBody toolFace toolBodies"},
    TypeText{FeatureType::SheetMetalContour, "Bends an open sketch of lines and arcs into a sheet", "sketch"},
    TypeText{FeatureType::SheetMetalFold, "Bends a flat piece of a sheet along a line in a sketch", "body face sketch"},
    TypeText{FeatureType::SheetMetalRip, "Cuts a wall of a sheet open along a line in a sketch", "body face sketch"},
    TypeText{FeatureType::SheetMetalCorner, "Lengthens two walls of a sheet until they meet. Give the two ends in faces", "body faces"},
    TypeText{FeatureType::SheetMetalConvert, "Covers a solid that has flat faces with a folded sheet. The face stays flat, and the edges stay open", "body face edges"},
    TypeText{FeatureType::SheetMetalUnfold, "Lays bends of a sheet flat, so that shapes can be cut across them. The face stays in place. Give round faces of bends in faces, or none for all", "body face faces"},
    TypeText{FeatureType::SheetMetalRefold, "Folds the bends again that SheetMetalUnfold laid flat", "body"},
    TypeText{FeatureType::SheetMetalPunch, "Punches a hole or a dimple into a flat face of a sheet, at each loose point of a sketch. For kind Outline, geometry holds the closed outline as a sketch does", "body face sketch geometry"},
    TypeText{FeatureType::SheetMetalRoll, "Turns an open sketch of lines and arcs around an axis into a sheet", "sketch"},
    TypeText{FeatureType::SheetMetalLoft, "A folded sheet between two sketches on parallel planes, both closed or both open, given in references", "references"},
    TypeText{FeatureType::Freeform, "A smooth body that a cage of points pulls into shape", "cage"},
    TypeText{FeatureType::OffsetSurface, "A surface at a distance from faces that hang together. A distance of 0 copies them", "body faces"},
    TypeText{FeatureType::RuledSurface, "A surface that starts at edges of a body and runs straight from there", "body edges"},
    TypeText{FeatureType::ExtendEdges, "Makes a surface larger at some of its open edges", "body edges"},
    TypeText{FeatureType::ReplaceFace, "Moves a flat face of a solid to a surface and gives it that shape", "body face toolBody"},
    TypeText{FeatureType::RocketNose, "Starts a model rocket with its nose cone, tip up at origin. With a body tube as toolBody it starts count equal side boosters around that tube instead: offset from the front of the tube to their tips, gap between the bodies", "origin toolBody"},
    TypeText{FeatureType::RocketTube, "A body tube behind another part of the rocket. A diameter of 0 follows that part", "toolBody"},
    TypeText{FeatureType::RocketTransition, "Changes the diameter behind another part of the rocket", "toolBody"},
    TypeText{FeatureType::RocketFins, "Equal flat fins around a body tube. For type Free, polygon holds the corners in mm: the distance from the front of the root to the tail, and out from the tube. The first and the last one lie on the tube", "toolBody polygon"},
    TypeText{FeatureType::RocketMotorMount, "The tube for the motor inside a body tube, with centering rings", "toolBody"},
    TypeText{FeatureType::RocketLug, "The small tube on a body tube that slides along the launch rod, or as RailButtons count round buttons for the slot of a launch rail. Their offset goes from the back of the tube to the middle of the last one, and spacing from one to the next", "toolBody"},
    TypeText{FeatureType::RocketLoad, "The weight of a parachute or of something else inside a part of the rocket. It is not drawn. mass is in grams. A parachute opensAt the FlightSetting, which is the charge of the motor or the top, always at the Top, or on the way down at openHeight in meters above the launch site, each openDelay seconds later. A small one at the Top and a large one at a Height keep the drift short", "toolBody"},
    TypeText{FeatureType::Derive, "A body that another file has. It follows that file. It cannot be added here", ""},
    TypeText{FeatureType::DerivedParameters, "Parameters that another file has. They follow that file. It cannot be added here", ""},
    TypeText{FeatureType::JointOrigin, "A place for joints on a face or edge of a body, or halfway to a second face when toolFace is set. dx, dy and dz move it along its axes. A constraint takes it as BODY/FEATURE/origin in place of a face", "body face toolFace"},
    TypeText{FeatureType::SplitFace, "Divides faces of a body at a plane, a work plane, a flat face or the lines of a sketch", "body faces reference toolBody toolFace"},
    TypeText{FeatureType::AlignBody, "Moves a body so that the center of its face meets the center of toolFace on another body. Flat faces look at each other, or the same way with flipped", "body face toolBody toolFace"},
    TypeText{FeatureType::SheetMetalJoin, "Joins an edge of a sheet with one of another sheet, or of the same one, by a bend or two. The second edge is toolFace on toolBody, whose sheet becomes part of body. kind is only used for sheets that are parallel", "body edges toolBody toolFace"},
    TypeText{FeatureType::SheetMetalCut, "Cuts a sketch out of a sheet, from a flat face inwards. With acrossBends it cuts the flat pattern, so that the cut goes over bends", "body face sketch"},
    TypeText{FeatureType::Boss, "Screw posts at the loose points of a sketch that lies in the parting plane of two shells. The body gets the hole for the screw and the seat for its head, and toolBody the hole for the thread. Without toolBody, kind says which of the two the body gets. Its count is the number of ribs around each post", "body toolBody sketch"},
    TypeText{FeatureType::SnapFit, "Springy arms on the body at the loose points of a sketch in the parting plane. A Hook snaps into a groove that toolBody gets, and a Loop over a wedge on the wall of toolBody. They face away from the middle of the body, or all along the first axis of the sketch when parallel", "body toolBody sketch"},
    TypeText{FeatureType::Lip, "A raised strip along edges of a flat rim, with a matching groove in toolBody. Kind Groove sinks the strip into the body instead. With the face of the rim and no edges, it goes around the opening, or along the outside with outside", "body edges face toolBody"},
    TypeText{FeatureType::Rest, "A flat landing, the closed profile of a sketch, on a wall that is not flat. It grows against the normal of the sketch until it meets the wall, or along it with flipped", "body sketch"},
    TypeText{FeatureType::SheetMetalSide, "Chooses the side of a sheet that its flat pattern shows. That face stays in place when the sheet is unfolded", "body face"},
    TypeText{FeatureType::SheetMetalMark, "Shows the lines of a sketch on a flat face as center lines in the flat pattern, for whoever forms the sheet there. The part stays as it is. flipped means down", "body face sketch"},
    TypeText{FeatureType::Slot, "Slots with round ends along the lines, arcs and circles of a sketch, or one in a flat face: length between the middles of its ends, turned by turnDeg. Stepped is wide at the top and TSlot at the bottom, by headDiameter and headDepth", "body face sketch at"},
    TypeText{FeatureType::Grill, "An opening through a wall, the outline in sketch, with ribs, spars and islands. references holds their sketches in this order, and ribSketches, sparSketches and islandSketches count them. A height of 0 makes ribs as thick as the wall", "body sketch references"},
    TypeText{FeatureType::RuleFillet, "Rounds every edge that fits a rule: of the whole body, of faces, or of the features in references. It also takes edges that appear later. along 1, 2 or 3 takes only straight edges along X, Y or Z", "body faces references"},
    TypeText{FeatureType::Sculpt, "Makes a solid from the space that surfaces in toolBodies and work planes in references enclose. With a body, it is joined, cut or intersected", "body toolBodies references operation"},
    TypeText{FeatureType::CopyObject, "Copies a body, or only some of its faces as a surface", "body faces"},
    TypeText{FeatureType::BendPart, "Bends a finished body around a line in a sketch. The plane of the sketch keeps its length", "body sketch"},
    TypeText{FeatureType::Unwrap, "Lays faces that hang together flat, as a surface", "body faces"},
    TypeText{FeatureType::Mark, "Draws the lines of a sketch on faces, for a laser or a pen. It cuts nothing", "body faces sketch"},
    TypeText{FeatureType::Finish, "Says how a body, or some of its faces, are treated, such as painted. color is 0xRRGGBB as a number, and text describes it. It changes no shape", "body faces text"},
    TypeText{FeatureType::Sketch3D, "Curves in space, for paths, guide rails and patches. Drawn takes its points, lines and splines from space. Helix winds around an axis, a work axis in reference, or the round toolFace. Projected lays the sketch in references on faces of the body, or on all of it. Crossing is where the body meets a plane or toolBody, or where two sketches in references meet when they are extruded. Bridge joins two lines smoothly, each an edge (edges and toolEdges) or a sketch in references, with an empty text for a side that is an edge", "body faces edges reference references toolBody toolFace toolEdges space"},
    TypeText{FeatureType::BlendSurface, "A surface from edges of a body to edges of another one, or of the same one. It goes on from the faces there as smoothly as smoothness and smoothness2 say", "body edges toolBody toolEdges"},
    TypeText{FeatureType::MatchSurface, "Bends the face at an open edge of a surface so that it meets the edge toolEdges of another body smoothly", "body edges toolBody toolEdges"},
    TypeText{FeatureType::HealSurfaces, "Repairs surfaces, usually imported ones, and joins them: closes gaps, removes tiny edges and narrow faces, and patches holes up to holeSize across", "toolBodies"},
    TypeText{FeatureType::PatternFollow, "Copies of a placed part at the places of a pattern that another placed part has inside. It cannot be added here", "body toolBody"},
    TypeText{FeatureType::ControlPoints, "Bends a face softly with a net of points over it. moves lists the points that move, as [row, column, x, y, z] with rows and columns counted from 0", "body face moves"},
    TypeText{FeatureType::Untrim, "Undoes cuts in a surface: every opening in faces, and the opening or outline that edges belong to. outline 1 gives the faces back their outline, too", "body faces edges"},
    TypeText{FeatureType::Unstitch, "Takes faces off a body as surfaces of their own. A solid becomes a surface. each 1 separates the faces from each other", "body faces"},
    TypeText{FeatureType::ReverseNormal, "Turns a surface over, so that its front points the other way", "body"},
    TypeText{FeatureType::MoldedPart, "Turns a solid into a thin-walled molded part, open at its flat faces. MoldedElements add to it in any order", "body faces"},
    TypeText{FeatureType::MoldedElement, "An element of a MoldedPart, from a sketch or toolBody. A Shape gets hollowed with the part, a Pocket keeps a wall around it, a Rib fills the inside only, a KeepOut stays free of ribs, and a Cutout goes through everything. Their order has no effect", "body sketch toolBody"},
    TypeText{FeatureType::GlueJoint, "Says that faces of a body are glued to toolBody. thickness is the layer, shearStrength the strength of the glue in MPa, surplus the glue that is squeezed out in %, and text names the glue. It changes no shape", "body faces toolBody text"},
    TypeText{FeatureType::CompositeLayup, "Layers of cloth or tape on faces of a body, as a new body. plies lists them from the mold outwards, axis is the direction of 0 degrees, and flipped puts them inside the faces. The outlines of single layers are closed sketches in references", "body faces references plies"},
    TypeText{FeatureType::Decal, "A picture or logo on a face. It is chosen in the window of the command, and its size, place and opacity can be changed here. It changes no shape", "body faces"},
    TypeText{FeatureType::BeltDrive, "Two pulleys with a belt, or two sprockets with a chain, on a face or at the origin point. distance is between the axes, count the belts or strands, and size counts the sizes from 0. V-belts take diameter and matingDiameter, the others teeth and teeth2. standard fits a standard length", "body face at origin"},
    TypeText{FeatureType::Cam, "A cam, on a face or at the origin point. radius is its base circle, height the lift, radius2 the roller of the follower", "body face at origin"},
    TypeText{FeatureType::SplineCut, "Cuts the teeth of a spline into the round face of a shaft, or into the wall of a hole. size counts the sizes of ISO 14 from 0. length 0 takes the whole face", "body face"},
    TypeText{FeatureType::ORing, "Cuts the groove for an O-ring into a round or flat face and adds the ring. diameter is for flat faces, the middle of the groove", "body face at"},
    TypeText{FeatureType::CutParts, "Cuts a sketch out of several bodies together, such as welded parts. Placed parts keep their files as they are. distance 0 goes through all. Without a sketch, cuttingParts says how many of toolBodies, the last ones, cut their shape out of the others, such as rods or tubes that pass through, with clearance around them", "body toolBodies sketch"},
    TypeText{FeatureType::EditFaces, "Changes faces of any finished body, and the others follow. Offset moves them outwards by offset, Move and Copy by dx, dy and dz, Turn by angleDeg around an axis, Diameter gives round faces and fillets another size, and Align brings the first face to toolFace. followPlane, followAxis, followParallel, followSize and followSmooth take related faces along, and mirrored 1, 2 or 3 the mirror images in X, Y or Z", "body faces toolBody toolFace reference"},
    TypeText{FeatureType::MeshEdit, "Changes a mesh. Combine joins it with toolBodies, cuts them away or keeps the overlap. Cut takes off the front of a plane. Shell hollows it. Smooth evens out bumps. Remesh makes triangles with sides of about length. Reduce keeps count triangles. Repair closes openings, and Rebuild makes a new surface. EraseAndFill removes the triangles within radius of places, and radius 0 fills the opening nearest to each. Bridge joins the openings nearest to two places. FromSolid turns a solid into a mesh. Texture raises a pattern of width by height around the first of places, or sinks it with a negative depth. share and share2 set how much of the spacing a bump takes at both ends", "body toolBodies operation reference toolBody toolFace places"},
    TypeText{FeatureType::Lattice, "Fills a solid or a mesh with a lattice, which makes a mesh of it. width, length and height are the size of a cell, share is the part of the space that is material, from 0 to 1. With spread, share2 counts at the end along axis2, or at faces, and distance is how far that reaches. thickness is a closed skin. openFaces says how many of faces, the last ones, stay without it", "body faces"},
    TypeText{FeatureType::FacePattern, "Many small objects over a face, whose size goes from diameter to diameterEnd. depth is their height or depth, and a Cut with depth 0 goes through. spread above 1 makes the size change late. spacing is between neighbors, rowGap between rings or rows, count the number of spokes, margin the free border. Separate makes a body of the objects", "body face"},
    TypeText{FeatureType::ConnectFaces, "A new body that joins two or more faces of any bodies, flat ones or the outside of round parts, and keeps clearance from toolBodies. share is how much material it takes, from 0 to 1. It is a suggestion for a shape and does not look at loads", "faces toolBodies"},
    TypeText{FeatureType::FittedSurface, "An exact flat or round surface, such as one fitted to a scan. The normal of frame is its axis, or the way a plane faces. diameter is for a Cylinder, Ball and Ring, radius the tube of a Ring, and angleDeg a Cone from side to side, whose tip is at the origin of frame. A Plane goes from fromU to toU and from fromV to toV in mm, and offset moves it along its normal. For the others, U is the angle around the axis, and V the distance along it, the angle up from the middle of a Ball, or around the tube of a Ring. extendBy makes it larger on every side. flipped 1 turns the front to the axis, as in a hole", "frame"},
    TypeText{FeatureType::ScanSolid, "The solid that the surfaces toolBodies enclose, such as the ones fitted to a scan. toolBody is the mesh of the scan. It says on which side the part is, and stays. extendBy is how much further the surfaces reach, so that they cross. Surfaces closer than gap to each other become one. A step with a text that starts with a brace follows the mesh instead, and only its surfaces can be changed", "toolBody toolBodies"},
    TypeText{FeatureType::FreeSurface, "A smooth surface over a freeform part of a scan. toolBody is the mesh of the scan, and stays. limit is how far the scan may be from the surface, in mm, and a larger one gives a smoother surface. Where the scan has no edge, a Tangent surface runs into the surfaces toolBodies without a bend, and with Curvature also reflections run on evenly. extendBy is how far it goes on past sharp edges. The command Fit Freeform Surface chooses the triangles", "toolBody toolBodies"},
    TypeText{FeatureType::Teardrop, "Gives round holes that lie flat in a 3D printer a roof of 45 degrees, so that they print without supports. axis is up in the printer, or down with flipped. Without faces, all holes from the diameter smallest on change", "body faces"},
    TypeText{FeatureType::Knurl, "Cuts a grip into the outside of a round face. pitch is from groove to groove around the face", "body face"},
    TypeText{FeatureType::Lightening, "Cuts windows into a flat face to save material. width is the size of a window, wall the web between two, margin the distance to the border and to holes, radius that of the corners. depth 0 goes through", "body face"},
    TypeText{FeatureType::BoltPocket, "Cuts a bolt hole and a pocket under it for the head at each loose point of a sketch. The head slides in from the side, along the first axis of the sketch turned by angleDeg. headDiameter is the width of the head, height its height, depth the wall over it, opening how far the pocket goes on", "body sketch"},
    TypeText{FeatureType::TwistLock, "A post with lugs on the body and its socket in toolBody, at the loose points of a sketch where they meet. It holds after turnDeg. Without toolBody, kind says which of the two the body gets. width, reach and height are the size of a lug, startOffset its distance from the face", "body toolBody sketch"},
    TypeText{FeatureType::EdgeJoint, "Tabs, a dovetail or fingers on the body along the straight lines of a sketch, and the room for them in toolBody. Without toolBody, makes says if the body gets the tabs or the room. count is the number of tabs on a line, or of fingers and gaps together", "body toolBody sketch"},
    TypeText{FeatureType::BodyJoint, "Joins body and toolBody where they overlap, or where toolBody stands on a flat face of body, without a sketch. toolBody goes into body. depth 0 goes through it. For a TwistLock, count is the number of lugs, and diameter 0 takes a post that fits", "body toolBody"},
    TypeText{FeatureType::PrintHinge, "A hinge of two bodies that a 3D printer makes in one go, on a face or at the origin point. count is the number of knuckles, an odd one. innerDiameter is that of the pin, width that of a leaf", "body face at origin"},
    TypeText{FeatureType::SplitForBed, "Cuts a body into even pieces that fit a 3D printer with room for width x length x height, where axis is up. Pins of diameter line up the pieces and are bodies of their own. diameter 0 leaves them out", "body"},
    TypeText{FeatureType::FitCoupon, "A plate that shows which fit a 3D printer makes. It has count holes or pegs around diameter, each with its difference beside it. shift is the difference of the first one, spacing the step", "body face at origin"},
    TypeText{FeatureType::Weld, "A weld as a body of its own, between faces of body and toolFace of toolBody. A Fillet has the size leg, or two with leg2, and throat makes leg its throat. Square, V, Bevel, U and J weld plates side by side, whose tops are the two faces. They cut the groove into both, unless cutsParts is false: angleDeg is the whole angle, rootGap the space at the bottom, rootFace the part without a slope, and depth 0 goes through. FlareV and FlareBevel fill the space beside round faces. A Plug fills the hole whose wall is the face of body. Spot and Seam melt points or lines of a sketch, width wide. Back and Edge put a bead of width and height on top, and Surfacing a layer of thickness on faces. pieceLength, pitch, count and staggered weld in pieces. text names the filler", "body faces toolBody toolFace sketch text"},
    TypeText{FeatureType::Track, "Two wheels with a track of links around them, for a vehicle, on a face or at the origin point. pitch is the length of a link, distance is between the axes and changes a little so that whole links fit, diameter is that of the pins, clearance their play, opening the width of the window for the teeth. kind and height are those of the pads. make OnlyLink gives one link for a 3D printer", "body face at origin"},
};
static_assert(kTypeTexts.size() == static_cast<std::size_t>(FeatureType::Track) + 1, "Describe every kind of feature");

using Names = std::vector<std::string>;

/// The names of the values that a parameter can have, or none when it is a number.
Names ChoicesOf(FeatureType type, std::string_view parameter) {
    if (parameter == param::kSmoothness || parameter == param::kSmoothness2) {
        return {"Touching", "Tangent", "Curvature", "Flowing"};
    }
    if (parameter == param::kBorders) {
        return {"Free", "InPlace", "Tangent", "Curvature"};
    }
    if (parameter == param::kPattern && type == FeatureType::MeshEdit) {
        return {"Picture", "Bumps", "Hexagons", "Knurl", "Ribs", "Waves"};
    }
    if (parameter == param::kPattern && type == FeatureType::FacePattern) {
        return {"Rectangular", "Triangular", "Honeycomb", "Rings", "Spokes"};
    }
    if (parameter == param::kSpread && type == FeatureType::Lattice) {
        return {"Even", "Along", "NearFaces"};
    }
    if (parameter == param::kGrowth) {
        return {"Across", "Upward", "Outward"};
    }
    if (parameter == param::kMakes && type == FeatureType::EdgeJoint) {
        return {"Tabs", "Slots"};
    }
    if (parameter == param::kMakes) {
        return {"Raise", "Cut", "Separate"};
    }
    if (parameter == param::kPlane) {
        return {"YZ", "XZ", "XY"};
    }
    if (parameter == param::kAxis || parameter == param::kAxis2) {
        return {"X", "Y", "Z"};
    }
    if (type == FeatureType::SheetMetalFlange || type == FeatureType::SheetMetalHem) {
        if (parameter == param::kPosition) {
            return {"FromEdge", "MaterialInside", "MaterialOutside"};
        }
        if (parameter == param::kExtent) {
            return {"Full", "Centered", "Offsets"};
        }
        if (parameter == param::kRelief) {
            return {"None", "Rectangular", "Round"};
        }
        if (parameter == param::kCornerRelief) {
            return {"None", "Round", "Square"};
        }
        if (parameter == param::kHeightFrom) {
            return {"OuterFaces", "InnerFaces", "BendEnd"};
        }
        if (parameter == param::kHeightExtent) {
            return {"Distance", "ToFace"};
        }
    }
    if (type == FeatureType::WorkPoint && parameter == param::kPosition) {
        return {"Start", "Middle", "End"};
    }
    if (type == FeatureType::SheetMetalFold && parameter == param::kPosition) {
        return {"Middle", "Start", "End"};
    }
    if ((type == FeatureType::SheetMetalContour || type == FeatureType::SheetMetalRoll) && parameter == param::kSide) {
        return {"Left", "Right", "Middle"};
    }
    if (parameter == param::kSide) {
        return {"AlongNormal", "AgainstNormal", "BothSides", "TwoDistances"};
    }
    if (type == FeatureType::SheetMetalCut && parameter == param::kExtent) {
        return {"SheetThickness", "Distance", "ThroughAll"};
    }
    if (type == FeatureType::SheetMetalJoin && parameter == param::kRelief) {
        return {"None", "Rectangular", "Round"};
    }
    if (parameter == param::kExtent) {
        return {"Distance", "ThroughAll", "ToNext", "ToFace"};
    }
    if (parameter == param::kWallSide) {
        return {"Outside", "Inside", "Middle"};
    }
    if (parameter == param::kStart) {
        return {"Sketch", "Offset", "Face"};
    }
    if (parameter == param::kHelixBy) {
        return {"PitchAndTurns", "PitchAndHeight", "TurnsAndHeight"};
    }
    if (parameter == param::kProjection) {
        return {"AlongDirection", "ClosestPoint"};
    }
    if (parameter == param::kCrossing) {
        return {"BodyAndPlane", "TwoBodies", "TwoSketches"};
    }
    if (parameter == param::kSeat) {
        return {"None", "Flat", "Countersunk"};
    }
    if (parameter == param::kMethod && type == FeatureType::BendPart) {
        return {"RadiusAndAngle", "RadiusAndLength", "LengthAndAngle"};
    }
    if (parameter == param::kRule) {
        return {"WholeBody", "Faces", "Features"};
    }
    if (parameter == param::kWhich) {
        return {"All", "Outward", "Inward"};
    }
    if (parameter == param::kMethod) {
        return {"PitchAndTurns", "TurnsAndHeight", "PitchAndHeight", "Spiral"};
    }
    if (parameter == param::kFastener) {
        return {"SocketHeadCapScrew", "HexBolt", "CountersunkScrew"};
    }
    if (parameter == param::kFit) {
        return {"Close", "Normal", "Loose"};
    }
    if (parameter == param::kKeep) {
        return {"Both", "Front", "Back"};
    }
    if (parameter == param::kGrow) {
        return {"WithinSketch", "NormalToSketch"};
    }
    if (parameter == param::kStandard) {
        return type == FeatureType::Thread ? Names{"IsoMetric", "AnsiUnified"} : Names{"ISO", "ANSI"};
    }
    if (parameter == param::kMake && type == FeatureType::Track) {
        return {"Everything", "WithoutTrack", "OnlyTrack", "OnlyLink"};
    }
    if (parameter == param::kMake) {
        return {"Both", "First", "Second"};
    }
    if (parameter == param::kEnds) {
        return {"Open", "Closed", "ClosedAndGround"};
    }
    if (parameter == param::kMaterial) {
        return {"Steel", "Stainless"};
    }
    if (parameter == param::kEnd) {
        return {"Nut", "ThreadedHole"};
    }
    if (parameter == param::kGrade) {
        return {"8.8", "10.9", "12.9"};
    }
    if (parameter == param::kPipeEnd) {
        return {"Open", "Caps", "Reducers"};
    }
    if (parameter == param::kFitting) {
        return {"None", "G1/8", "G1/4", "G3/8", "G1/2"};
    }
    if (parameter == param::kCorner && type == FeatureType::Weld) {
        return {"Miter", "Round"};
    }
    if (parameter == param::kCorner) {
        return {"Miter", "FirstRuns", "SecondRuns", "None"};
    }
    if (parameter == param::kOpensAt) {
        return {"FlightSetting", "Top", "Height"};
    }
    if (parameter == param::kEdge) {
        return {"Square", "Rounded", "Airfoil"};
    }
    if (parameter == param::kRingMaterial || (parameter == param::kMaterial && IsRocketPart(type))) {
        Names names;
        for (const auto& material : rocketry::RocketMaterials()) {
            names.emplace_back(material.name);
        }
        return names;
    }
    if (parameter == param::kKind) {
        switch (type) {
        case FeatureType::RocketNose:
        case FeatureType::RocketTransition: return {"Conical", "Ogive", "Ellipsoid", "PowerSeries", "ParabolicSeries", "HaackSeries"};
        case FeatureType::RocketFins: return {"Trapezoid", "Elliptical", "Free"};
        case FeatureType::RocketLug: return {"LaunchLug", "RailButtons"};
        case FeatureType::RocketLoad: return {"Parachute", "Electronics", "Ballast", "Other"};
        case FeatureType::Hole: return {"Simple", "Counterbore", "Countersink", "Clearance", "Spotface"};
        case FeatureType::Draft: return {"FromBase", "FromPlane", "BothSides"};
        case FeatureType::Boss: return {"Head", "Thread"};
        case FeatureType::SnapFit: return {"Hook", "Loop"};
        case FeatureType::MoldedElement: return {"Shape", "Pocket", "Rib", "KeepOut", "Cutout"};
        case FeatureType::Lip: return {"Lip", "Groove"};
        case FeatureType::EditFaces: return {"Offset", "Move", "Turn", "Diameter", "Align", "Copy"};
        case FeatureType::Slot: return {"Plain", "Stepped", "TSlot"};
        case FeatureType::Finish: return {"Paint", "PowderCoating", "Anodizing", "Plating", "Galvanizing", "HeatTreatment", "Polishing", "Blasting", "Other"};
        case FeatureType::Sketch3D: return {"Drawn", "Helix", "Projected", "Crossing", "Bridge"};
        case FeatureType::MeshEdit:
            return {"Combine", "Cut", "Shell", "Smooth", "Remesh", "Reduce", "Repair", "Rebuild", "EraseAndFill", "Bridge", "FromSolid", "Texture"};
        case FeatureType::Lattice: return {"Gyroid", "SchwarzP", "SchwarzD", "Cross", "XCell", "Octet", "DiamondWall", "Honeycomb"};
        case FeatureType::FacePattern: return {"Dome", "Cylinder", "Box", "Hexagon", "Cone"};
        case FeatureType::ConnectFaces: return {"SmoothArms", "FlatArms", "Chain", "Web", "Block", "Frame"};
        case FeatureType::FreeSurface: return {"Apart", "Tangent", "Curvature"};
        case FeatureType::Teardrop: return {"Point", "Flat"};
        case FeatureType::Knurl: return {"Diamond", "Straight"};
        case FeatureType::Lightening: return {"Square", "Triangle", "Hexagon"};
        case FeatureType::TwistLock: return {"Post", "Socket"};
        case FeatureType::EdgeJoint: return {"Tabs", "Dovetail", "Fingers"};
        case FeatureType::BodyJoint: return {"Fingers", "Tabs", "Dovetails", "TwistLock"};
        case FeatureType::FitCoupon: return {"Holes", "Pegs"};
        case FeatureType::Weld:
            return {"Fillet", "Square", "V", "Bevel", "U", "J", "FlareV", "FlareBevel", "Plug", "Spot", "Seam", "Back", "Surfacing", "Edge"};
        case FeatureType::FittedSurface: return {"Plane", "Cylinder", "Cone", "Ball", "Ring"};
        case FeatureType::Mate: return {"Mate", "Flush", "Angle"};
        case FeatureType::WorkPlane: return {"Offset", "Angle", "Midway", "ThreePoints", "TwoEdges", "Tangent", "AlongPath"};
        case FeatureType::WorkAxis: return {"Standard", "Edge", "TwoPoints", "TwoPlanes"};
        case FeatureType::WorkPoint: return {"Coordinates", "OnEdge", "EdgesMeet", "CircleCenter", "LineAndPlane"};
        case FeatureType::Constraint:
            return {"Mate", "Flush", "Angle", "Tangent", "Insert", "Rigid", "Rotational", "Slider", "Cylindrical", "Planar", "Ball",
                    "Gear", "Rack", "Screw", "Cam", "Slot", "RigidGroup", "ContactSet", "Symmetry"};
        case FeatureType::GearPair: return {"Cylindrical", "Internal", "Rack", "Bevel", "Worm"};
        case FeatureType::Spring: return {"Compression", "Extension", "Torsion", "Disc"};
        case FeatureType::BeltDrive: return {"VBelt", "TimingBelt", "Chain"};
        case FeatureType::Track: return {"None", "Flat", "Bar", "Chevron"};
        case FeatureType::Cam: return {"Disc", "Linear", "Cylinder"};
        case FeatureType::SplineCut: return {"Parallel", "Involute"};
        case FeatureType::ORing: return {"Static", "Moving"};
        case FeatureType::Bearing: return {"Ball60", "Ball62", "Ball63", "Roller2", "Roller3", "Thrust511"};
        case FeatureType::BoltedJoint: return {"Hex", "Socket", "Countersunk"};
        case FeatureType::Frame: {
            Names names;
            for (int i = 0; i < generators::kProfileFamilies; ++i) {
                names.push_back(generators::ProfileFamilyName(static_cast<generators::ProfileFamily>(i)));
            }
            return names;
        }
        case FeatureType::TrimMember: return {"ToFace", "AroundBody"};
        case FeatureType::EndCap: return {"Section", "Rectangle"};
        case FeatureType::Pipe: return {"Tube", "EN10220", "ASME", "Hose"};
        case FeatureType::Joint: return {"Rigid", "Rotational", "Slider", "Cylindrical"};
        case FeatureType::Fastener: return {"HexBolt", "SocketHeadCapScrew", "HexNut", "FlatWasher"};
        case FeatureType::SheetMetalHem: return {"Single", "Teardrop", "Rolled", "Double", "Rope"};
        case FeatureType::SheetMetalPunch: return {"Round", "Rectangle", "Slot", "Dimple", "Outline"};
        case FeatureType::RuledSurface: return {"Normal", "Tangent", "AlongAxis"};
        case FeatureType::SheetMetalCorner: return {"Miter", "FirstOverSecond", "SecondOverFirst"};
        case FeatureType::SheetMetalJoin: return {"RightAngles", "Slanted", "EdgeToEdge", "FullRadius"};
        default: break;
        }
    }
    return {};
}

bool IsSwitch(std::string_view parameter) {
    // One in each line and in alphabetical order, so that branches rarely add at the same place.
    constexpr std::array kSwitches{
        // clang-format off
        param::kAcrossBends,
        param::kAllAround,
        param::kAllFillets,
        param::kAllRounds,
        param::kAsBuilt,
        param::kBothSides,
        param::kBothSides2,
        param::kCentered,
        param::kChord,
        param::kClearAbove,
        param::kClosed,
        param::kCutObjects,
        param::kCutsParts,
        param::kDriven,
        param::kEach,
        param::kEngrave,
        param::kFlanges,
        param::kFlipped,
        param::kFollowAxis,
        param::kFollowParallel,
        param::kFollowPlane,
        param::kFollowSize,
        param::kFollowSmooth,
        param::kGrounded,
        param::kHeadWasher,
        param::kHollow,
        param::kKeepEdges,
        param::kKeepTools,
        param::kKeys,
        param::kKeyway,
        param::kKeyway2,
        param::kLeftHanded,
        param::kMergeFaces,
        param::kModeled,
        param::kNearest,
        param::kNewStage,
        param::kNutWasher,
        param::kOtherSide,
        param::kOtherSide2,
        param::kOutline,
        param::kOutside,
        param::kParallel,
        param::kPartFromEnd,
        param::kRuled,
        param::kScaleToRail,
        param::kShortElbows,
        param::kShorten,
        param::kSleeves,
        param::kSlideLimited,
        param::kSmooth,
        param::kStaggered,
        param::kStaysOn,
        param::kSurface,
        param::kSymbol,
        param::kSymmetric,
        param::kTangent,
        param::kTaperThread,
        param::kTees,
        param::kThroat,
        param::kThroughAll,
        param::kTotal,
        param::kTotal2,
        param::kTurnLimited,
        param::kTurned,
        param::kWallsToCore,
        // clang-format on
    };
    return std::find(kSwitches.begin(), kSwitches.end(), parameter) != kSwitches.end();
}

const TypeText& TextOf(FeatureType type) {
    return *std::find_if(kTypeTexts.begin(), kTypeTexts.end(), [&](const auto& t) { return t.type == type; });
}

std::string Lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::optional<std::size_t> IndexOf(const Names& names, const std::string& name) {
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (Lower(names[i]) == Lower(name)) {
            return i;
        }
    }
    return std::nullopt;
}

std::string Joined(const Names& names) {
    std::string text;
    for (const auto& name : names) {
        text += (text.empty() ? "" : ", ") + name;
    }
    return text;
}

const Names kOperations{"Fuse", "Cut", "Common"};

std::string TextIn(const json& value, const std::string& what) {
    if (!value.is_string()) {
        throw ApiError(what + " must be a text");
    }
    return value.get<std::string>();
}

Names TextsIn(const json& value, const std::string& what) {
    if (value.is_string()) {
        return {value.get<std::string>()};
    }
    if (!value.is_array()) {
        throw ApiError(what + " must be a list of texts");
    }
    Names texts;
    for (const auto& item : value) {
        texts.push_back(TextIn(item, what));
    }
    return texts;
}

double PlainNumber(const json& value, const std::string& what) {
    if (!value.is_number() || !std::isfinite(value.get<double>())) {
        throw ApiError(what + " must be a number");
    }
    return value.get<double>();
}

FeatureType TypeIn(const std::string& name) {
    Names all;
    for (const auto type : FeatureTypes()) {
        const std::string candidate = FeatureTypeName(type);
        if (Lower(candidate) == Lower(name)) {
            return type;
        }
        all.push_back(candidate);
    }
    throw ApiError("There is no kind of feature called '" + name + "'. Choose one of these: " + Joined(all));
}

void SetParameterIn(FeatureNode& f, const std::string& name, const json& value, const ICommandSession& session) {
    f.formulas.erase(name);
    if (value.is_null()) {
        f.parameters.erase(name);
        return;
    }
    if (value.is_boolean()) {
        f.parameters[name] = value.get<bool>() ? 1.0 : 0.0;
        return;
    }
    if (value.is_string()) {
        const auto text = value.get<std::string>();
        if (name == param::kAxisLine && (Lower(text) == "u" || Lower(text) == "v")) {
            f.parameters[name] = Lower(text) == "u" ? kSketchAxisU : kSketchAxisV;
            return;
        }
        if (const auto choices = ChoicesOf(f.type, name); !choices.empty()) {
            const auto index = IndexOf(choices, text);
            if (!index) {
                throw ApiError(name + " must be one of these: " + Joined(choices));
            }
            f.parameters[name] = static_cast<double>(*index);
            return;
        }
    }
    const auto number = ReadNumber(value, name, session);
    f.parameters[name] = number.value;
    if (!number.formula.empty()) {
        f.formulas[name] = number.formula;
    }
}

} // namespace

double Tidy(double value) {
    if (!std::isfinite(value) || std::abs(value) < 1e-9) {
        return 0.0;
    }
    const double scale = std::pow(10.0, 9.0 - std::floor(std::log10(std::abs(value))));
    return std::round(value * scale) / scale;
}

kernel::Vec3 VectorIn(const json& value, const std::string& what) {
    if (!value.is_array() || value.size() != 3) {
        throw ApiError(what + " must be a list of three numbers");
    }
    return {PlainNumber(value[0], what), PlainNumber(value[1], what), PlainNumber(value[2], what)};
}

kernel::Plane3 PlaneFrom(const json& arguments) {
    kernel::Plane3 plane;
    if (arguments.contains("normal")) {
        plane.normal = VectorIn(arguments["normal"], "normal");
        const auto& n = plane.normal;
        const double length = std::hypot(n.x, n.y, n.z);
        if (length < 1e-9) {
            throw ApiError("normal must have a length");
        }
        plane.normal = {n.x / length, n.y / length, n.z / length};
        // Any direction across the normal will do.
        plane.xDir = std::abs(n.z) > 0.9 * length ? kernel::Vec3{plane.normal.z, 0.0, -plane.normal.x} : kernel::Vec3{-plane.normal.y, plane.normal.x, 0.0};
        if (arguments.contains("origin")) {
            plane.origin = VectorIn(arguments["origin"], "origin");
        }
        return plane;
    }
    const std::string name = arguments.value("plane", std::string());
    const double offset = arguments.contains("offset") ? PlainNumber(arguments["offset"], "offset") : 0.0;
    if (name == "XY") {
        return {{0.0, 0.0, offset}, {0.0, 0.0, 1.0}, {1.0, 0.0, 0.0}};
    }
    if (name == "XZ") {
        return {{0.0, offset, 0.0}, {0.0, 1.0, 0.0}, {1.0, 0.0, 0.0}};
    }
    if (name == "YZ") {
        return {{offset, 0.0, 0.0}, {1.0, 0.0, 0.0}, {0.0, 1.0, 0.0}};
    }
    throw ApiError("Give plane as XY, XZ or YZ, or a normal");
}

json ToJson(const kernel::Vec3& v) {
    return json::array({Tidy(v.x), Tidy(v.y), Tidy(v.z)});
}

json FrameToJson(const kernel::Plane3& plane) {
    return {{"origin", ToJson(plane.origin)}, {"normal", ToJson(plane.normal)}, {"xDirection", ToJson(plane.xDir)}};
}

kernel::Vec2 OnPlane(const kernel::Vec3& p, const kernel::Plane3& plane) {
    const auto& n = plane.normal;
    const auto& x = plane.xDir;
    const kernel::Vec3 y{n.y * x.z - n.z * x.y, n.z * x.x - n.x * x.z, n.x * x.y - n.y * x.x};
    const kernel::Vec3 d{p.x - plane.origin.x, p.y - plane.origin.y, p.z - plane.origin.z};
    return {d.x * x.x + d.y * x.y + d.z * x.z, d.x * y.x + d.y * y.y + d.z * y.z};
}

NumberOrFormula ReadNumber(const json& value, const std::string& what, const ICommandSession& session) {
    if (!value.is_string()) {
        return {PlainNumber(value, what), {}};
    }
    const auto formula = value.get<std::string>();
    const auto result = session.EvaluateFormula(formula);
    if (!result) {
        throw ApiError(what + ": " + result.error);
    }
    return {result.value, formula};
}

json DescribeFeatureTypes() {
    json types = json::array();
    for (const auto& entry : kTypeTexts) {
        json parameters = json::object();
        for (const auto name : AllowedParameters(entry.type)) {
            const auto choices = ChoicesOf(entry.type, name);
            parameters[std::string(name)] = !choices.empty()          ? Joined(choices)
                                            : IsSwitch(name)          ? "true or false"
                                            : name == param::kAxisLine ? "U, V or the ID of a line in the sketch"
                                                                       : "number or formula";
        }
        types.push_back({{"type", FeatureTypeName(entry.type)}, {"does", entry.text}, {"uses", entry.uses}, {"parameters", parameters}});
    }
    return types;
}

std::string FindBody(const std::string& name, const ICommandSession& session) {
    const auto bodies = session.ListBodies();
    if (std::any_of(bodies.begin(), bodies.end(), [&](const auto& b) { return b.id == name; })) {
        return name;
    }
    for (const auto& f : session.ListFeatures()) {
        if (f.name == name || f.id == name) {
            const std::string id = f.outputBodyId.empty() ? f.targetBodyId : f.outputBodyId;
            if (std::any_of(bodies.begin(), bodies.end(), [&](const auto& b) { return b.id == id; })) {
                return id;
            }
        }
    }
    throw ApiError("There is no body called '" + name + "'");
}

std::string FindFeature(const std::string& name, const ICommandSession& session) {
    const auto features = session.ListFeatures();
    for (const auto& f : features) {
        if (f.id == name) {
            return f.id;
        }
    }
    std::string found;
    for (const auto& f : features) {
        if (f.name == name) {
            if (!found.empty()) {
                throw ApiError("Several features are called '" + name + "'. Use the ID of one of them");
            }
            found = f.id;
        }
    }
    if (found.empty()) {
        throw ApiError("There is no feature called '" + name + "'");
    }
    return found;
}

std::string FindFace(const std::string& body, const std::string& name, const ICommandSession& session) {
    struct Side {
        const char* name;
        kernel::Vec3 normal;
    };
    constexpr std::array kSides{Side{"top", {0, 0, 1}}, Side{"bottom", {0, 0, -1}}, Side{"back", {0, 1, 0}},
                                Side{"front", {0, -1, 0}}, Side{"right", {1, 0, 0}}, Side{"left", {-1, 0, 0}}};
    const auto side = std::find_if(kSides.begin(), kSides.end(), [&](const auto& s) { return Lower(name) == s.name; });
    if (side == kSides.end()) {
        return name;
    }
    const auto along = [&](const kernel::Vec3& v) { return v.x * side->normal.x + v.y * side->normal.y + v.z * side->normal.z; };
    // The outermost one, and of several at the same height the largest.
    const FaceRef* best = nullptr;
    const auto faces = session.ListFaces(body);
    for (const auto& face : faces) {
        if (face.info.surfaceType != kernel::FaceSurfaceType::Plane || along(face.info.normal) < 0.999) {
            continue;
        }
        const double ahead = best ? along(face.info.centroid) - along(best->info.centroid) : 1.0;
        if (ahead > 1e-6 || (ahead > -1e-6 && face.info.area > best->info.area)) {
            best = &face;
        }
    }
    if (!best) {
        throw ApiError("The body '" + body + "' has no flat face at the " + side->name);
    }
    return best->id;
}

namespace {

/// A place that a route connects: the ID of a face or edge of any body, or a body and a side such as "body_1/top".
std::string FindPlace(const std::string& name, const ICommandSession& session) {
    const auto slash = name.find('/');
    if (slash == std::string::npos) {
        throw ApiError("'" + name + "' does not say which body it is on. Use an ID such as body_1/face/2, or body_1/top");
    }
    const std::string rest = name.substr(slash + 1);
    const std::string body = FindBody(name.substr(0, slash), session);
    const std::string face = FindFace(body, rest, session);
    return face == rest ? body + "/" + rest : face;
}

} // namespace

json FeatureToJson(const FeatureNode& f, bool withGeometry) {
    json j{{"id", f.id}, {"type", FeatureTypeName(f.type)}};
    const auto text = [&](const char* key, const std::string& value) {
        if (!value.empty()) {
            j[key] = value;
        }
    };
    const auto list = [&](const char* key, const Names& values) {
        if (!values.empty()) {
            j[key] = values;
        }
    };
    text("name", f.name);
    text("body", f.targetBodyId);
    text("face", f.targetFaceId);
    list("faces", f.targetFaceIds);
    list("edges", f.targetEdgeIds);
    text("toolBody", f.toolBodyId);
    list("toolBodies", f.toolBodyIds);
    text("toolFace", f.toolFaceId);
    list("toolEdges", f.toolEdgeIds);
    list("references", f.referenceFeatureIds);
    const std::string uses = " " + std::string(TextOf(f.type).uses) + " ";
    const auto usesField = [&](const char* field) { return uses.find(" " + std::string(field) + " ") != std::string::npos; };
    text("text", f.text);
    text(usesField("sketch") ? "sketch" : "reference", f.referenceFeatureId);
    if (usesField("operation") && (!f.targetBodyId.empty() || f.booleanOp != kernel::BooleanOp::Fuse)) {
        j["operation"] = kOperations.at(static_cast<std::size_t>(f.booleanOp));
    }
    if (usesField("origin")) {
        j["origin"] = ToJson(f.origin);
    }
    if (usesField("direction")) {
        j["direction"] = ToJson(f.direction);
    }
    if (usesField("frame")) {
        j["frame"] = FrameToJson(f.plane);
    }
    if (usesField("polygon")) {
        for (const auto& p : f.polygon) {
            j["polygon"].push_back({Tidy(p.u), Tidy(p.v)});
        }
    }
    for (const auto& [name, value] : f.parameters) {
        const auto choices = ChoicesOf(f.type, name);
        const auto index = static_cast<std::size_t>(std::max(0.0, value));
        if (const auto formula = f.formulas.find(name); formula != f.formulas.end()) {
            j[name] = formula->second;
        } else if (index < choices.size()) {
            j[name] = choices[index];
        } else if (IsSwitch(name)) {
            j[name] = value != 0.0;
        } else if (name == param::kAxisLine && value <= 0.0) {
            j[name] = value == kSketchAxisU ? "U" : "V";
        } else {
            j[name] = Tidy(value);
        }
    }
    for (const auto& row : f.law) {
        j["law"].push_back({row.at, row.scale, row.twistDegrees});
    }
    if (!f.matchedPlaces.empty()) {
        j["match"] = f.matchedPlaces;
    }
    for (const auto& move : f.pointMoves) {
        j["moves"].push_back({move.row, move.column, Tidy(move.offset.x), Tidy(move.offset.y), Tidy(move.offset.z)});
    }
    for (const auto& place : f.places) {
        j["places"].push_back({Tidy(place.x), Tidy(place.y), Tidy(place.z)});
    }
    if (withGeometry && f.sketch) {
        j["geometry"] = json::parse(SerializeSketch(*f.sketch));
    }
    if (withGeometry && f.space) {
        j["space"] = json::parse(SerializeSpaceSketch(*f.space));
    }
    if (f.layup) {
        j["plies"] = json::parse(SerializeLayup(*f.layup));
    }
    if (f.harness) {
        j["harness"] = json::parse(SerializeHarness(*f.harness));
    }
    if (withGeometry && f.cage) {
        j["cage"] = json::parse(SerializeCage(*f.cage));
    }
    if (f.suppressed) {
        j["suppressed"] = true;
    }
    return j;
}

void ApplyFields(FeatureNode& f, const json& fields, const ICommandSession& session) {
    if (!fields.is_object()) {
        throw ApiError("A feature must be an object with a type");
    }
    if (f.id.empty()) {
        if (!fields.contains("type")) {
            throw ApiError("A feature needs a type, such as Box or ExtrudeSketch");
        }
        f.type = TypeIn(TextIn(fields.at("type"), "type"));
        if (f.type == FeatureType::ImportedBody) {
            throw ApiError("An imported body cannot be added this way");
        }
    }
    // Faces are looked up on their body, so that one comes first.
    if (fields.contains("body")) {
        const auto name = TextIn(fields.at("body"), "body");
        f.targetBodyId = name.empty() ? name : FindBody(name, session);
    } else if (f.id.empty() && (BodyEffectOf(f.type) == BodyEffect::Changes || fields.contains("face"))) {
        const auto bodies = session.ListBodies();
        if (bodies.size() != 1) {
            throw ApiError(bodies.empty() ? "There is no body yet that this could change" : "Say which body to change");
        }
        f.targetBodyId = bodies.front().id;
    }
    if (fields.contains("toolBody")) {
        f.toolBodyId = FindBody(TextIn(fields.at("toolBody"), "toolBody"), session);
    }
    const auto faceOf = [&](const std::string& body, const std::string& name) { return name.empty() ? name : FindFace(body, name, session); };
    for (const auto& [key, value] : fields.items()) {
        if (key == "type" || key == "body" || key == "toolBody" || key == "id" || key == "feature" || key == "suppressed") {
            continue;
        }
        if (key == "name") {
            f.name = TextIn(value, key);
        } else if (key == "text" && (f.type == FeatureType::Finish || f.type == FeatureType::GlueJoint || f.type == FeatureType::Weld)) {
            f.text = TextIn(value, key);
        } else if (key == "face") {
            std::string bodyId = f.targetBodyId;
            if (f.type == FeatureType::LoftSketch) { // The end of a loft is on a body of its own.
                bodyId = fields.contains("toolBodies") && !TextsIn(fields.at("toolBodies"), "toolBodies").empty()
                             ? FindBody(TextsIn(fields.at("toolBodies"), "toolBodies").front(), session)
                         : f.toolBodyIds.empty() ? std::string()
                                                 : f.toolBodyIds.front();
            }
            f.targetFaceId = faceOf(bodyId, TextIn(value, key));
        } else if (key == "faces") {
            f.targetFaceIds.clear();
            const bool connects = f.type == FeatureType::Pipe || f.type == FeatureType::Harness || f.type == FeatureType::ConnectFaces;
            for (const auto& name : TextsIn(value, key)) {
                f.targetFaceIds.push_back(connects ? FindPlace(name, session) : faceOf(f.targetBodyId, name));
            }
        } else if (key == "edges") {
            f.targetEdgeIds = TextsIn(value, key);
        } else if (key == "toolEdges") {
            f.toolEdgeIds = TextsIn(value, key);
        } else if (key == "law" && f.type == FeatureType::SweepSketch) {
            f.law.clear();
            for (const auto& row : value) {
                if (!row.is_array() || row.size() != 3 || !std::all_of(row.begin(), row.end(), [](const auto& n) { return n.is_number(); })) {
                    throw ApiError("Each row of the law must be [part of the length, size, twist in degrees]");
                }
                f.law.push_back({row[0].template get<double>(), row[1].template get<double>(), row[2].template get<double>()});
            }
        } else if (key == "match" && f.type == FeatureType::LoftSketch) {
            f.matchedPlaces.clear();
            for (const auto& row : value) {
                if (!row.is_array() || !std::all_of(row.begin(), row.end(), [](const auto& n) { return n.is_number(); })) {
                    throw ApiError("Each row of match must be a list of numbers, one for each section");
                }
                f.matchedPlaces.push_back(row.template get<std::vector<double>>());
            }
        } else if (key == "moves" && f.type == FeatureType::ControlPoints) {
            f.pointMoves.clear();
            for (const auto& move : value) {
                if (!move.is_array() || move.size() != 5 || !std::all_of(move.begin(), move.end(), [](const auto& n) { return n.is_number(); })) {
                    throw ApiError("Each of the moves must be [row, column, x, y, z]");
                }
                f.pointMoves.push_back({package::WholeNumber(move[0]), package::WholeNumber(move[1]),
                                        {move[2].template get<double>(), move[3].template get<double>(), move[4].template get<double>()}});
            }
        } else if (key == "places" && f.type == FeatureType::MeshEdit) {
            f.places.clear();
            for (const auto& place : value) {
                if (!place.is_array() || place.size() != 3 || !std::all_of(place.begin(), place.end(), [](const auto& n) { return n.is_number(); })) {
                    throw ApiError("Each of the places must be [x, y, z]");
                }
                f.places.push_back({place[0].template get<double>(), place[1].template get<double>(), place[2].template get<double>()});
            }
        } else if (key == "toolFace") {
            f.toolFaceId = faceOf(f.toolBodyId, TextIn(value, key));
        } else if (key == "toolBodies") {
            f.toolBodyIds.clear();
            for (const auto& name : TextsIn(value, key)) {
                f.toolBodyIds.push_back(FindBody(name, session));
            }
        } else if (key == "sketch" || key == "reference") {
            const auto name = TextIn(value, key);
            f.referenceFeatureId = name.empty() ? name : FindFeature(name, session);
        } else if (key == "references") {
            f.referenceFeatureIds.clear();
            for (const auto& name : TextsIn(value, key)) {
                f.referenceFeatureIds.push_back(name.empty() ? name : FindFeature(name, session)); // A side of a bridge may have none
            }
        } else if (key == "operation") {
            const auto index = IndexOf(kOperations, TextIn(value, key));
            if (!index) {
                throw ApiError("operation must be one of these: " + Joined(kOperations));
            }
            f.booleanOp = static_cast<kernel::BooleanOp>(*index);
        } else if (key == "origin") {
            f.origin = VectorIn(value, key);
        } else if (key == "direction") {
            f.direction = VectorIn(value, key);
        } else if (key == "frame") {
            if (!value.is_object() || !value.contains("origin") || !value.contains("normal") || !value.contains("xDirection")) {
                throw ApiError("frame needs origin, normal and xDirection");
            }
            f.plane = {VectorIn(value["origin"], "origin"), VectorIn(value["normal"], "normal"), VectorIn(value["xDirection"], "xDirection")};
        } else if (key == "polygon") {
            if (!value.is_array()) {
                throw ApiError("polygon must be a list of points");
            }
            f.polygon.clear();
            for (const auto& point : value) {
                if (!point.is_array() || point.size() != 2) {
                    throw ApiError("polygon must be a list of points with two numbers each");
                }
                f.polygon.push_back({PlainNumber(point[0], key), PlainNumber(point[1], key)});
            }
        } else if ((key == "shapes" && f.type == FeatureType::Sketch) || (key == "at" && IsKnownParameter(f.type, param::kOffsetU))) {
            continue; // These need the face or the plane, so they come last.
        } else if (key == "geometry" && (f.type == FeatureType::Sketch || f.type == FeatureType::SheetMetalPunch)) {
            auto sketch = ParseSketch(value.dump());
            if (!sketch) {
                throw ApiError(sketch.error);
            }
            f.sketch = std::make_shared<const SketchData>(std::move(sketch.value));
        } else if (key == "space" && f.type == FeatureType::Sketch3D) {
            auto sketch = ParseSpaceSketch(value.dump());
            if (!sketch) {
                throw ApiError(sketch.error);
            }
            f.space = std::make_shared<const SpaceSketch>(std::move(sketch.value));
        } else if (key == "harness" && f.type == FeatureType::Harness) {
            if (value.is_null()) {
                f.harness.reset();
                continue;
            }
            auto plan = ParseHarness(value.dump());
            if (!plan) {
                throw ApiError(plan.error);
            }
            f.harness = std::make_shared<const generators::HarnessPlan>(std::move(plan.value));
        } else if (key == "plies" && f.type == FeatureType::CompositeLayup) {
            auto layup = ParseLayup(value.dump());
            if (!layup) {
                throw ApiError(layup.error);
            }
            f.layup = std::make_shared<const Layup>(std::move(layup.value));
        } else if (key == "cage" && f.type == FeatureType::Freeform) {
            auto cage = ParseCage(value.dump());
            if (!cage) {
                throw ApiError(cage.error);
            }
            f.cage = std::make_shared<const freeform::Cage>(std::move(cage.value));
        } else if (IsKnownParameter(f.type, key)) {
            SetParameterIn(f, key, value, session);
        } else {
            Names known;
            for (const auto name : AllowedParameters(f.type)) {
                known.emplace_back(name);
            }
            throw ApiError(FeatureTypeName(f.type) + " has no field '" + key + "'. Its parameters are: " +
                           (known.empty() ? "none" : Joined(known)));
        }
    }
    if (const auto shapes = fields.find("shapes"); shapes != fields.end()) {
        const auto plane = session.PlaneForSketch(f);
        if (!plane) {
            throw ApiError(plane.error);
        }
        f.sketch = std::make_shared<const SketchData>(DrawShapes(*shapes, plane.value, session));
    }
    if (const auto at = fields.find("at"); at != fields.end()) {
        const auto plane = session.GetFacePlane(f.targetBodyId, f.targetFaceId);
        if (!plane) {
            throw ApiError("'at' needs a flat face");
        }
        const auto place = OnPlane(VectorIn(*at, "at"), plane.value);
        f.parameters[param::kOffsetU] = place.u;
        f.parameters[param::kOffsetV] = place.v;
        f.placedFromArea = false;
        f.formulas.erase(param::kOffsetU);
        f.formulas.erase(param::kOffsetV);
    }
    if (f.type == FeatureType::Sketch && !f.sketch) {
        f.sketch = std::make_shared<const SketchData>();
    }
}

} // namespace spark3d::services::automation
