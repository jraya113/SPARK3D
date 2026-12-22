# Changelog

All notable changes to **SPARK3D** are documented in this file.

## [Unreleased]

### Added
- **Saving and opening**: Save, Save As and Open work with SPARK3D documents (`.spark3d`), which keep the feature history, equations, boundary groups and material. Open also imports STEP, IGES and BREP files. New clears the document, and New, Open and closing the window ask about unsaved changes first. Export STEP is in the File menu.
- **Sketches**: Start 2D Sketch opens a drawing canvas on a flat face, an origin plane or a work plane. Every tool in the Sketch tab works, constraints and dimensions move the geometry, and edges of the model can be projected. Extrude and Revolve turn a finished sketch into a new body, or join it to, cut it from or overlap it with an existing one. A sketch is part of the feature history: double-click it there to edit it, and the solids made from it follow.
- **Sketching in the 3D view**: Starting or editing a sketch turns the view to look straight at its plane, and the model stays visible behind it. The view can be turned while drawing, and Look At turns it back. When the sketch is closed, the view returns to where it was, unless it was turned. Faces seen head-on are no longer bright white.
- **Tablet interface**: The tablet layout is new. The model fills the screen, with floating panels for tools, items, history and appearance. Tapping a face, edge, body or sketch lists the tools that fit it and shows an arrow to drag, with a live preview and a keypad for exact values. One finger turns the view, two fingers move and zoom it, three fingers undo and redo, and a pen draws. The tablet now has Save, Open, export, every sketch tool and every modeling command of the desktop. Sketches that no solid uses are drawn in the 3D view.
- **Android app**: SPARK3D builds as an app for 64-bit Android tablets (Android 9 and later), with the tablet interface. Meshing and local solvers are left out there.
- **Command icons**: Every command has its own drawing that shows what it does, made for SPARK3D. The icons stay sharp on high-resolution displays, have simpler drawings for small sizes, and come in light and dark colors for the desktop and the tablet.
- **Desktop interface**: The desktop window follows the layout and workflow of Autodesk Inventor. The ribbon has a File button, grouped panels that fold when the window is narrow, and tips with shortcuts. Commands open a property panel over the 3D view that takes picks while it is open, and "+" applies and starts again. The model browser lists the features by numbered names, and double-click edits, right-click suppresses or deletes them. There is a home page with recent files, command search, a navigation bar, a small toolbar beside the selection, a marking menu, and a light and a dark theme.
- **Selecting on the desktop**: Items are outlined before they are clicked, Ctrl or Shift adds to the selection, and a filter limits it to faces, edges or bodies. Fillet, Chamfer, Shell and Delete Face take several items at once.
- **Long command panels**: A panel that is taller than the view scrolls, and its buttons stay in sight. The mouse wheel no longer changes a value on the way.
- **Frames**: Frame puts standard steel sections (IPE, HEA, HEB, UPE, angles, tubes, bars and some US sizes) along sketch lines or edges, with mitered or butt corners, braces and bent members. Trim Member, End Cap and Gusset finish it, and Cut List shows what to cut and saves it as CSV.
- **Content Center**: A library of standard parts for assemblies: bolts, screws, set screws, nuts, washers, pins, clevis pins, cotter pins, rivets, retaining rings, structural steel and bearings, metric and in inches (UNC and UNF). Each part is built from its dimensions when it is placed, so there are no part files. Picking a hole, shaft or face puts the part there and chooses the size that fits. Size, length and place can be changed later.
- **More steel sections**: Frame and the Content Center have HEM, IPN and UPN sections, unequal angles, tees, and US S, HP, C, MC and WT shapes, angles, tubes, pipe and bars, about 1,300 sizes in all.
- **Pipes and cables**: Pipe runs a bent tube, or welded pipes with elbows and flanges (EN 10220, ASME schedule 40), along sketch lines or edges, with branches. Harness runs a bundle of wires along lines and gives the length of each. The Cut List includes both, with the bends of each tube.
- **Mold tools**: Mold makes the cavity and core around a part, with shrinkage and shut-offs for through holes. A round bar on its side parts straight through its axis. Draft Analysis colors a part by how a mold releases it and finds undercuts, and Wall Thickness shows walls that are too thin or too thick.
- **Desktop mouse and keyboard**: The middle button pans, Shift with it orbits and the wheel zooms at the pointer. F2, F3 and F4 pan, zoom and orbit while held, F5 goes back a view, F6 shows the home view and Page Up looks straight at a face. Command keys follow Autodesk Inventor, and View > Shortcuts lists them.
- **Editing the feature history**: Any feature can be changed, suppressed, deleted with what depends on it, moved to another place in the history, or rolled back to with the end of part marker. A change can be previewed before it is made. When later features fail because of a change, the change is refused, or kept on request with the failed features marked. Feature values and sketch dimensions can be formulas that use the document's parameters, and parameters can be renamed and deleted.
- **Solids from sketches**: Extrusions taper, take a different distance on each side, and end at the next body or at a chosen face. Sweep along a sketch or model edges, loft through several sketches with an optional centerline, ribs from an open sketch, and holes at the points of a sketch. Coils wind a sketch around an axis. Emboss raises or engraves a sketch or text on a flat or round face.
- **Bodies and repeats**: Bodies can be combined, split, moved, turned and scaled. Patterns and mirrors can repeat chosen features instead of a whole body, along edges, around a round face, along a path or at the points of a sketch. Fillets can change their radius along an edge, chamfers take two distances or a distance and an angle, and threads can be cut into the model.
- **Sketch tools**: Ellipse, polygon, slot, point, arc through three points, corner fillet, corner chamfer and text. They are in the Sketch tab. Double-click a text to change it. Dimensions to a corner stay when the corner is rounded or cut.
- **Part modeling on the desktop**: One panel makes and edits each feature, with a live preview in the 3D view. Its fields take faces, edges and bodies that are picked while it is open, and number fields take formulas such as `width / 2`. New buttons in the 3D Model tab: Coil, Emboss, Combine, Split Body, Move Body, Scale Body, and patterns Along Path and At Points. Sweep, Loft, Rib and Hole use sketches.
- **History in the model browser**: Drag a feature to move it, or drag End of Part to roll the model back. New features go in at the marker. Delete removes the selected feature and asks about those that need it. Features that no longer work have a warning sign, and pointing at one shows the reason.
- **Parameters**: Manage > Parameters adds, changes, renames and deletes parameters. Each change is one undo step.
- **Parameters from a spreadsheet**: Manage > Link Spreadsheet takes the parameters from an Excel or CSV file with names, values and units. The model follows when the file is saved, as one undo step. The parameters can also be saved as a spreadsheet to start from. The Android app reads CSV only.
- **Table of sizes**: Manage > Table of Sizes keeps several versions of a part in one document, one row each, with the parameters and features that differ. The model browser switches between them. All versions can be checked and exported at once, and the table can be saved to and read from an Excel or CSV file.
- **AI Assistant**: Manage > AI Assistant lets an AI program on the same computer look at the open part, build features and run scripts, through the Model Context Protocol. It can find the features of an imported part or rebuild it, and compare the result with the original. The connection is off until it is turned on. Its earlier `cad_` tools are replaced by the commands that scripts use.
- **Animation**: Presentation > Animation turns and zooms the view, changes parameters, moves the joints of an assembly and takes it apart over time. It plays in the window, is kept in the document, and can be saved as an AVI video or as numbered pictures.
- **Freeform shapes**: 3D Model > Form adds a smooth body from a box, cylinder, sphere, ring or sheet. Edit Form pulls, turns, scales and extrudes its faces and edges, makes edges sharp, and can do the same on the other side. It stays a normal solid that can be drilled, shelled and rounded.
- **Scripts**: Manage > Scripts builds and changes a part with JavaScript, in one undo step. It has examples, writes the present part as a script, and cannot reach anything but the part.
- **Rules**: Manage > Rules holds short rules that run after every change. They set parameters, switch features on and off, and refuse values with a message.
- **Materials library**: The list of materials grew from 6 to more than 640, among them steels, aluminum and copper alloys, plastics, 3D printing materials, composites, woods, glass, stone and concrete. Manage > Materials shows their density, stiffness, strength, thermal and electrical properties, each with its source, and the mass of the model. You can search, sort, mark favorites and make your own materials, which stay with the document. There are 71 finishes for the 3D view instead of 5.
- **Manual in the app**: The help button and F1 open the user manual in its own window, with contents, search and pictures. It works without internet.
- **Help on every icon**: Resting the mouse on an icon shows what it does, its shortcut and a link to its section of the manual. On a tablet, press and hold the icon.
- **Direct modeling on the tablet**: Tap several faces, edges or bodies to work on them together. Double-tap a body and drag its arrows to move or turn it, or scale it, and join, cut or intersect bodies. A flat face can be tilted. Tap a step in History to change, move, suppress or delete it, or to end the history there. All sketch tools of the desktop are now on the tablet.
- **Find Features**: Turns an imported STEP, IGES or BREP part into features that can be edited: extrusions, turned bodies, pockets, holes, fillets and chamfers, with dimensioned sketches. The new part is compared with the original by volume, surface and largest gap before it takes its place. What cannot be explained stays as a fixed shape. It is on the 3D Model tab, and in the Tools menu of the tablet.
- **Measure**: Shows the length, area or volume of the selected items, and the distance and angle between two of them, on the desktop and the tablet.
- **Section View**: Cuts the 3D view open at a plane or a flat face, which can be moved and flipped. The model stays whole. It is in the View tab and at the bottom of the tablet screen.
- **Drawings**: The Drawing tab shows a real sheet with base, projected, auxiliary, section and detail views of the model. Dimensions with tolerances, notes and arrows hold on to the edges of the model and follow its changes. A drawing can have several sheets with a title block, in first or third angle projection, and is saved in the document with its own undo. Long parts can be shown broken. Balloons, a parts list, a hole table and a revision table can be added, and symbols for surfaces, geometric tolerances and welds. Your own title block can be read from a DXF file, and a sheet can be saved as a template that new drawings start with. The tablet shows the same sheet with the same tools. It exports to PDF and DXF.
- **Sheet metal folds**: Flanges and hems go on any straight edge, several at once, and on other flanges. Each can have its own bend radius, width, relief and side, keep the outer size of the part, and is mitered where two meet at a corner. Hems can be single, teardrop, rolled or double.
- **More sheet metal tools**: Faces and tabs from a sketch, contour flanges from an open sketch, folds along a line, rips and closed corners. Convert turns a solid with flat faces into a folded sheet, with bends and open edges that you choose or that SPARK3D chooses.
- **Unfold, punches and ducts**: Unfold lays bends flat so that holes can be cut across them, and Refold folds them again. Punch makes round, rectangular and slotted holes and dimples at the points of a sketch. Lofted Flange makes a folded duct between two closed sketches, and Contour Roll a rolled sheet from an open one.
- **Surfaces**: Extrude, Revolve, Sweep and Loft can make a surface, also from open sketches. New are Offset Surface, Ruled Surface and Replace Face. Patch fills any closed loop of edges and can go on smoothly from its neighbors. Trim cuts with planes, faces, sketches and bodies and keeps the part you choose, Extend works on single edges, and Thicken takes several faces and either side. Each has a panel with a live preview and can be edited in the history.
- **Flat pattern of any bent part**: Holes, cutouts and countersinks stay in the flat pattern, also across bends, and imported parts can be unfolded. A window shows the unfolded sheet with its bend lines and a bend table. The DXF file has true arcs and circles.
- **Simulation**: The Simulate tab calculates stress, vibration, buckling, temperatures and thermal stress of a body with CalculiX. Loads and supports are picked on the model and shown there. The results are drawn on the body in color, with the lowest and highest values marked and an animation of the movement, and can be saved as a report. Studies are saved in the document and have their own undo.
- **Fluid flow**: A flow study calculates how air, water or another fluid flows steadily around a body or through its holes, with OpenFOAM. Give a wind, or a speed, a volume or a pressure at each hole. The speed and pressure are shown as flow lines, on the walls and on a cut that a slider moves, and the report gives the forces, the drag coefficient and the pressure loss.
- **Materials in simulations**: Studies use the material of the document and the whole materials library, with a search by name, and your own materials. A value that is not known for a material can be typed, and a study that needs it says so.
- **View cube**: All six sides, twelve edges and eight corners of the cube can be clicked, and dragging the cube turns the model. Round arrows roll the view, and triangles lead to the next side. Right-clicking it opens a menu that sets the home view and the front or top of the model, locks the view to the selection and changes the projection. Its position, size and behavior can be set, and a compass can be shown. The home view and the front are saved with the document. The view now turns smoothly.
- **Perspective with Ortho Faces**: A third projection in the View tab, which shows true shapes while you look squarely at a side of the view cube.
- **Assemblies of part files**: Place puts a saved SPARK3D document into the open one as a component, as often as needed. The part stays in its own file: Update Parts takes over its changes, faces and edges keep their identity, and assemblies can hold other assemblies. An assembly opens even when a part file is missing, and names it.
- **Generated parts**: The new Design tab makes gears (spur, helical, ring, rack, bevel, worm), stepped shafts with keyways, standard bearings and springs from a few numbers, and shows results such as center distance, contact ratio and spring rate. Bolted Joint adds bolts, nuts and washers and drills their holes through several bodies in one step, in metric sizes and in inch sizes from 1/4 to 1.
- **Constraints and joints between parts**: Placed parts are held together with Mate, Flush, Angle, Tangent and Insert, or connected with Rigid, Rotational, Slider, Cylindrical, Planar and Ball joints. Each one is a step in the history that can be changed, and joints can have limits or be held at a position. Parts can be dragged with the mouse as far as their connections allow, and the browser shows how each part can still move.
- **Moving mechanisms**: Assemble > Motion links the joints of parts as gears, a belt, a rack or a screw, and lets a part follow a cam or run in a slot. Dragging or animating one part moves the others.
- **Repeating, replacing and changing placed parts**: Patterns and mirrors of a placed part make copies that stay parts of their own and follow the original. Replace puts another part in the same place and keeps its constraints. Open Part opens the file of a part, and Return goes back to the assembly with the changes.
- **Bill of materials**: Placed parts from the same file share a line with their number. The list shows assemblies with their parts, or only the single parts, uses the material of each part for the mass, and exports to CSV. Parts lists and balloons in drawings follow it.
- **Exploded view**: Draws the parts of an assembly apart along the directions of their constraints, with lines to their places. The spacing can be changed, parts can be dragged along an axis, and the document keeps both.
- **Assemblies on the tablet**: A finger drags a selected part within its constraints and joints, and the exploded view works there too.
- **About SPARK3D**: The About button shows the version and its date, the license, and every open source package in the program with its version, license text and website. On the tablet it is in the File menu.
- **More file formats**: Open and Import read STEP, IGES, BREP, STL, 3MF, OBJ, PLY and glTF files, and Export writes all of them. Import adds the parts to the open document. 3MF and glTF files keep their units, separate bodies and places.
- **Meshes to solids**: A closed mesh becomes a solid when it is imported, or later with Convert to Solid. Triangles in one plane become one face, and round parts stay faceted. A mesh with gaps is kept as a mesh, which can be moved, scaled, measured and exported.
- **Electronic devices from KiCad**: Open and Import read KiCad circuit boards (`.kicad_pcb`). The board and each component become a body. Electronics > Device Contents lists the connectors, components and connections, which are saved in the document. KiCad 7 or later must be installed.
- **Circuit simulation**: Electronics > Simulate Circuit applies voltages to a board and shows the voltage of every connection as a graph, and the current and power of each component. Components over their limit are marked, and those without a model are named. It uses ngspice.
- **Programs of microcontrollers**: Simulate Circuit runs the compiled program (`.hex`) of an AVR chip such as the ATmega328P, or of an Arduino Uno, Nano or Mega, together with the circuit around it. Pins, PWM, analog inputs and the text of the serial port work in both directions with the circuit. It uses simavr.
- **Not there yet**: Leaving out single copies of a pattern, curves from equations, splitting a face, and choosing one region of a sketch.
- **Document features**: Hole, thread (a note on the face, not modeled), rib, draft, sweep, patterns, mirror, work plane/axis/point, fastener, mate, joint, sheet metal face/flange/hem, and surface patch, loft, extend, trim, stitch and thicken are now features in the history, with undo and rebuild. A feature that would change nothing is refused with a reason.

### Fixed
- **Shell**: Opening a face that runs smoothly into its neighbors, for example beside a fillet, left the body solid without a message. It now makes the hollow, or says why it cannot.
- **Left mouse button on the desktop**: Dragging with it also turned the view. It now does so only with the Orbit tool.
- **IGES files**: Exported files held the name of the computer's user as the author. That field is now empty. Imported files opened as loose faces and are now solids.
- **glTF size and direction**: Exported models were a thousand times too large in other programs, and lay on their side.
- **Tilting a face**: The kernel could not turn a flat face about an axis and reported an invalid shape. It now tilts the face and extends its neighbors.
- **Tablet command list**: The arrows of folded ribbon panels are no longer listed as commands.
- **DWG files**: Converting DWG to DXF always failed, because the converter was called with an option it does not know. A damaged file no longer keeps SPARK3D waiting forever, and file names in any language work.
- **Dark metals**: Aluminum and other metals were almost black on the desktop, because they had no surroundings to reflect.
- **Picking**: A click on a face no longer selects an edge hidden behind it.
- **Lines on faces**: The 3D view no longer draws helper lines across every face.
- **Desktop exports**: STL and drawings contain every body instead of the first one. The flat pattern DXF is unfolded from the selected sheet metal part instead of a fixed sample, and is refused when it would leave out a hole or another feature. Work instructions, parts lists and title blocks state the chosen material and the current date, and a drawing uses the largest standard scale that fits its sheet.
- **Storyboard**: The assembly order is found in the background and can be cancelled.
- **Desktop ribbon commands**: Holes, patterns, mirror, ribs, drafts, fasteners, constraints, joints, sheet metal and surface commands now change the document instead of only reporting success. New bodies are placed beside existing ones. A command that needs a selection asks for it instead of picking the first face or body, and Mesh writes a file.
- **Revolve and Loft**: Both ignored the angle and radii typed into their dialogs and used default sizes. Revolve now also builds an upright profile next to its axis, and a loft is placed beside existing bodies.
- **Stress Field**: The button showed generated sample values as simulation results. The new Simulate tab shows real results from CalculiX in its place, and the viewport no longer repeats values to fill a mesh.
- **MCP server**: Badly typed requests get an error instead of ending the process, and requests from web pages are refused. Every tool now publishes an input schema.
- **Storage and credentials**: Storage keys can no longer leave their folder. API keys, tokens and passwords are kept out of URLs and are only sent over https or to this computer, and network requests time out.
- **Solver lookup**: Solver programs are no longer searched for in the current folder. Use `toolchains/` next to the application, `SPARK3D_TOOLCHAINS_DIR` or `PATH`.
- **Voice and AI**: The Whisper model is loaded once instead of for every phrase. AI requests need a model name, because the built-in names were outdated.
- **Holes and faces**: Offsetting a hole or boss changes its radius instead of filling it in or drilling through it. Through holes pass through parts of any size, and Thicken returns a solid.
- **Sheet metal**: Folded parts match their flat patterns at every bend angle, and flat patterns show the relief notches.
- **Undo and parameters**: Undo and redo restore formulas and their links to features. Formulas that refer to each other in a circle are reported, and a parameter name that a feature does not use is refused. A failed command no longer blocks later ones.
- **Face and edge IDs**: IDs follow the history of each operation instead of the nearest position, so fillets and loads stay on their own faces. Commands report the loads and supports whose faces they removed.
- **Projected sketch edges**: Edges keep their real end points, and arcs and circles stay arcs and circles.
- **Assembly**: Constraints rotate parts as well as moving them, and those that conflict or are not supported (Tangent) are reported. Parts that only touch no longer count as colliding.

### Removed
- **Docker solver worker**: The experimental solver service in `/services/cloud` and its client are gone, together with their Python packages. Nothing in the app used them. Simulations will run on your own computer instead.

### Changed
- **Experimental parts**: The README now says that meshing, solvers, MCP, AI, voice, automation and cloud are not used by the app yet, and that the Wispr Flow provider is a placeholder. Earlier entries below describe them as finished features.
- **Releases**: Release files are built and tested the same way as every change, contain the libraries they need, and are only made when all tests pass. The Windows file does not contain Microsoft's Visual C++ runtime. The README says where to get it. The app, the MCP server and the Android app now share one version number.
- **License**: SPARK3D is licensed under GPL-3.0. `THIRD_PARTY_NOTICES.md` lists the open source software it uses.

## [v0.7.5] - 2026-12-21

### Added & Fixed Since `v0.7.0`
- **Quick Access Toolbar & File Menu**: Converted `New` into a dropdown offering **New Part (.ipt)**, **New Assembly (.iam)**, **New Drawing (.idw)**, and **New Presentation (.ipn)**, matching the orange `File` menu, keeping the Model Browser header, bottom document tab, and active ribbon synchronized.
- **Coupled Material & Appearance System**: Selecting a physical material (`Generic`, `Aluminum 6061`, `Steel, Mild`, `Stainless Steel`, `Polycarbonate`, `Clear Glass`) now applies its matching PBR appearance preset and restricts the **Appearance** dropdown (and PBR Studio dialog) to physically compatible finishes. Structured BOM mass calculations now use the active material name and density.
- **Full 3Dconnexion SpaceMouse Support**: Added `SpaceMouseController` supporting all models starting from SpaceMouse Wireless (USB/Receiver/BT), Compact, Pro, Pro Wireless, Enterprise, and Universal Receiver; 13-byte combined 6-DOF, 7-byte split, and 32-bit button bitmask HID reports; Windows `RegisterRawInputDevices`; `ViewportWidget::RollBy`; Dominant Mode, Rotation Lock, Horizon Lock, axis inversions, and 24 default button bindings.
- **Secondary Ribbon Stubs Wired**: Wired `Revolve`, `Sweep`, `Loft`, `Draft`, `Thread`, `Rib / Emboss`, `Work Features`, `Rectangular`/`Circular`/`Mirror` patterns, `Place`, `Joint`, `Constrain`, Sheet Metal `Face`/`Flange`/`Hem`, Surfaces `Boundary Patch`/`Loft Surface`/`Extend`/`Stitch`/`Thicken`, Drawing `Section`/`Detail`/`Dimension`, `Shortcuts`, `Gmsh Mesh Settings`, `BOM`, and live Shapr3D material swatches.
- **Tests**: `48/48` CTest passing (including new `tests/spacemouse_tests.cpp`), zero compiler warnings (`/W4 /WX`, C++20), clean-env `SPARK3D.exe --self-test` exit code `0`.

## [v0.7.0] - 2026-12-20

Release consolidation bump covering all features introduced from `v0.2.0` through `v0.6.0`, version alignment (`CMakeLists.txt` and `android/AndroidManifest.xml`), and pre-push hygiene verification (`42/42` CTest passing, zero skipped assertions, zero vendored upstream source).

### Added & Changed Since Previous Release (`v0.6.0`)
- Synchronized project version to `0.7.0` in `CMakeLists.txt` and `android/AndroidManifest.xml` (`versionCode="7"`, `versionName="0.7.0"`).
- Added this `CHANGELOG.md` tracking milestone releases.
- Verified clean Git working tree, clean pinned submodules (`external/libslvs`, `external/libdxfrw`), intact `vcpkg.json` and `tools-manifest.json`, and 100% passing headless test suite (`42/42`).

### Dependency Manifests
- `vcpkg.json` (pinned `builtin-baseline`): OpenCASCADE, VTK, Gmsh (thin overlay port with `ENABLE_MESH=ON`, `ENABLE_EIGEN=ON`), lib3mf, libharu, nlohmann-json, exprtk, gtest, whisper-cpp.
- `tools-manifest.json`: pinned Qt 6, CalculiX (`ccx`), and OpenFOAM out-of-process binaries.
- `.gitmodules`: unaltered `external/libslvs` and `external/libdxfrw` submodules.

## [v0.6.0] - 2026-12-20
- **Visualization & Scale (`/viewport`)**: VTK PBR materials (`anodized_aluminum`, `powder_coated_steel`, `brushed_stainless`, `polycarbonate`, `glass`), procedural HDRI image-based lighting (`vtkPBRIrradianceTexture`), and multi-threaded LOD culling (`EvaluateAssemblyLodParallel`) for 200+ instance assemblies.
- **Automation & MCP (`/services/automation`, `/services/mcp`)**: ExprTk-backed iLogic-style `RuleEngine` for design-table sweeps, plus `automation_trade_study` MCP tool returning volume, mass, and estimated peak von Mises stress under `StdoutIsolationGuard`.
- **UI**: Desktop **Visualize** ribbon tab and Tablet one-tap `Visualize` material/lighting drawer.
- **Tests**: Added `tests/v060_tests.cpp` (`42/42` passing).

## [v0.5.0] - 2026-12-20
- **Sheet Metal (`/core/sheetmetal`)**: Base Face, Edge Flange, 180-deg Hem, Bend Relief (rectangular/round), analytical K-factor bend math, flat-pattern unfolding with bend tables, and 1:1 layered DXF export (`OUTLINE`, `BEND_UP`, `BEND_DOWN`) with out-of-process `libdxfrw` helper support.
- **Surfacing (`/core/kernel`)**: `BoundaryPatch`, `LoftedSurface`, `TrimSurface`, `ExtendSurface`, `StitchSurfaces` (`BRepBuilderAPI_Sewing` + watertight solid conversion), and `ThickenSurface`.
- **Associative 2D Drawings (`/core/io`, `/ui/desktop`)**: Multi-sheet `DrawingDocument` with orthographic, section, and detail views, centerlines, title blocks, associative dimensions updated via `UpdateDrawingDocument`, and multi-page PDF/SVG/DXF export.
- **Tests**: Added `tests/v050_tests.cpp` (`39/39` passing).

## [v0.4.0] - 2026-12-20
- **Multi-Body & Assembly (`/core/assembly`)**: XCAF shared-prototype instancing, structured BOM extraction, Joints (`Rigid`, `Rotational`, `Slider`, `Cylindrical`) & Mates (`Mate`, `Flush`, `Angle`, `Tangent`) with DOF reporting, one-step Align, `BRepExtrema_DistShapeShape` clearance/interference checks, and ISO/ANSI Standard Fasteners generator.
- **Presentation Integration (`/core/presentation`)**: `SyncFromAssemblyInstances` linking XCAF instanced components and BOM rows into work instructions.
- **UI**: Desktop **Assemble** ribbon tab and Tablet one-tap `Align`.
- **Tests**: Added `tests/v040_tests.cpp` (`36/36` passing).

## [v0.3.0] - 2026-12-20
- **Advanced Part & Direct Modeling (`/core/kernel`, `/core/document`)**: Hole Wizard, Shell, Rib, Draft, Loft with guides, 3D Sweep, rectangular/circular/mirror patterns, ExprTk `fx` Parameter Table, Move/Rotate/Offset Face, and `DeleteFaceAndHeal` via `BRepAlgoAPI_Defeaturing`.
- **UI**: Desktop **3D Model** ribbon, `fx Params` dialog, native Win32 SpaceMouse Raw Input handler, and Tablet `Offset +2mm` / `Delete/Heal`.
- **Tests**: Added `tests/v030_tests.cpp` (`32/32` passing).

## [v0.2.0] - 2026-12-20
- **Topological Naming & Sketching (`/core/document`, `/core/sketch`)**: Strengthened OCAF `TNaming` lineage, face-anchored sketches, associative `ProjectEdge`/`ProjectFaceBoundary`, construction geometry, rectangular/circular patterns, and 2D/3D DOF status reporting.
- **Tests**: Verified `29/29` passing.
