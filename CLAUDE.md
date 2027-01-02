# CLAUDE.md — Spark Designer Engineering & Architecture Rules

This document defines mandatory rules for all human and AI contributors working in the SPARK3D repository. Every rule below is strictly enforced.

---

**The name.** The program is called **Spark Designer**. It was called SPARK3D before, and internal names (`spark3d::`, `SPARK3D_` macros, CMake targets, the repository, helper programs such as `spark3d-pdm-server`) keep that. Write the new name in every text that people see, and get the name of the running program from `help::ProgramName()`. `scripts/product_name.py` finds texts with the old name and lists the names that must never change, because files, vaults, settings, or other programs rely on them.

---

## 1. Zero Vendoring of Large Upstream Libraries

- **NEVER** copy, commit, or vendor raw source code, archives/tarballs, or prebuilt binaries for **Open CASCADE (OCCT)**, **VTK**, **Qt**, **Gmsh**, **CalculiX**, or **OpenFOAM** into this Git repository.
- Committing upstream sources or binaries bloats GitHub to gigabytes, breaks reproducible builds, and makes upstream upgrades painful and error-prone.
- Keep `build/`, `vcpkg_installed/`, `toolchains/`, `downloads/`, and all compiled/downloaded artifacts strictly ignored via `.gitignore`.

## 2. Pinned Manifest Dependency Management

- Manage all large open-source dependencies strictly through pinned manifests so any developer or CI runner reproduces the exact build and upgrades with a single version bump:
  - **`vcpkg.json`** with a pinned `builtin-baseline` for C++ libraries (OCCT, VTK, Qt, GoogleTest, etc.).
  - **`tools-manifest.json`** for out-of-process tools, solvers, and toolchains (CalculiX, OpenFOAM, Gmsh SDK/binaries, etc.).
- **`/external`** is strictly reserved for **Git submodules** of small, unaltered upstream libraries that are **not** available in vcpkg. Never place raw copied source trees in `/external`.

## 3. Never Modify Upstream Open-Source Library Source Code

- Treat all upstream open-source libraries as immutable, read-only dependencies.
- **NEVER** patch, fork inline, or edit upstream library source code.
- Extend, adapt, or customize behavior solely through **adapters, wrappers, and subclasses** within SPARK3D's own source tree.

## 4. Strict Separation of Concerns (`/core` Is Headless)

Enforce a strictly unidirectional dependency architecture:

- **`/core` MUST compile with zero Qt headers.** Any `#include <Q...>` (other than OCCT `Quantity_*`), `Qt6::*` linkage, or UI/rendering dependency inside `/core` is strictly prohibited.
- **Zero-OCCT core modules**: `/core/process`, `/core/package`, `/core/machining`, `/core/meshedit`, and `/core/scan` MUST NOT include any OCCT headers (`TopoDS*`, `BRep*`, `gp_*`, `Geom*`, `Standard_*`, `TopExp*`, `TopAbs*`, `Poly_*`).
- **Headless path tracer**: `/viewport/render` depends on `/core` only — zero VTK, Qt, or `/ui` headers.
- **Viewport isolation**: `/viewport` depends on `/core`, VTK, OCCT IVtk, and Qt for its own widgets — NEVER on `/ui/*`.
- **UI isolation from OCCT**: `/ui/*` MUST NOT include direct OCCT headers (`TopoDS*`, `BRep*`, `gp_*`, `Geom*`, `AIS_*`, `V3d_*`). All geometry and document operations go through `/core` interfaces (e.g., `ICommandSession`, `KernelAdapter`, domain engines) and `/viewport`.
- **Mobile UI boundary**: `/ui/tablet` and `/ui/phone` NEVER depend on `/ui/desktop`. `/ui/phone` reuses `/ui/tablet` and `/ui/sheets` without pulling desktop widgets.
- **Services boundary**: `/services/mcp`, `/services/automation`, `/services/plugins`, and `/services/voice` stay Qt-free. Services that use Qt networking/QML (`ai`, `cloud`, `motors`, `pdm`, `scripting`) must never leak Qt types into `/core` headers.

## 5. C++20, Formatting, Zero Warnings, and Unit Tests

- **C++20 strictly**: All C++ targets must compile with `CMAKE_CXX_STANDARD 20`, `CMAKE_CXX_STANDARD_REQUIRED ON`, and `CMAKE_CXX_EXTENSIONS OFF`.
- **Formatting**: Format only the lines you changed, with **`git clang-format`** (version 18) and the repository's `.clang-format`, before committing. Until the whole code has been reformatted in one step of its own, **NEVER** run `clang-format` on a whole file: that hides the change and conflicts with other open branches. Tables of values that are set in columns by hand stay as they are.
- **Checks for faults**: Run **`clang-tidy -p <build directory>`** with the repository's `.clang-tidy` on the files you changed, and correct what it finds in your lines.
- **Zero compiler warnings**: Treat warnings as errors in project code (`/W4 /WX /permissive-` on MSVC; `-Wall -Wextra -Wpedantic -Werror` on GCC/Clang). Include third-party headers as `SYSTEM` so upstream warnings never mask project warnings.
- **QML files**: Run `python3 scripts/check_qml.py --qt <folder of Qt>` after a change to one of them. It must find nothing.
- **Physical constants**: They are in `core/constants` (`physical_constants.hpp`), each once and with its source. **NEVER** write such a number into a calculation again.
- **Unit tests**: Every feature, bug fix, geometry operation, mesh bridge, solver runner, and service adapter must include **GoogleTest** unit tests in `/tests`.

## 6. No Personal Details, and Where Releases Are Built

- SPARK3D is public. **NEVER** put a person's name, e-mail address, home folder path, or other personal details into the source, commits, pull requests, screenshots, or packages.
- `scripts/check_personal_info.py` must find nothing in the source before every merge, and nothing in every package before release.
- Releases may be built and packaged on a personal computer. Build outside a home folder, so that no user name or home folder path gets into the files.
- **Never rent computer time from GitHub**: do not start GitHub Actions runs, not even for tests or releases. GitHub only stores the code and the finished downloads. Build and test on the project's own computers. The workflows in `.github/workflows` start only by hand; do not give them automatic triggers.

---

## 7. Modularity, Size, and Coupling Guardrails

These rules prevent single-file and "god class" sprawl across AI-assisted sessions.

### Soft & Hard Size Budgets
- **Translation units (`.cpp`)**: Target **≤ 500 lines**; treat **800 lines** as a split trigger. Do **not** add new features to files already exceeding 1,000 lines without first extracting the new capability (or an adjacent one) into a dedicated helper/controller file.
- **Public headers (`.hpp`)**: Target **≤ 300 lines**. Keep private implementation state behind Pimpl (`struct Impl`) or dedicated sub-objects so internal edits do not trigger wide recompiles.
- **Functions/methods**: Target **≤ 60 lines**; split any function exceeding **100 lines** into named private helpers with clear intent. Longer ones may stay whole only when they are a plain list or table with one entry or case after the other (buttons of a ribbon tab, icons, names of fields, commands), or the innermost loop of a calculation that would get slower.
- **Long functions with much shared state** (a window with its inputs, a calculation in steps): a class in the same `.cpp` file, whose `Run()` names the steps and whose members are what the steps share, as `FreeformFitting` in `freeform_surface_command.cpp` and `Planning` in `connect_plan.cpp`. Pieces of a calculation that share little are free functions with parameters. A member that takes its value from another one is set after that one, never in its declaration when the other is only known later. A window that stays open, or whose signals outlive `Run()`, must not capture an object that is gone by then. A member never points to a variable of the step that set it. A step that can stop early tells a stop by the user, a failure without a text, and an empty result apart from "go on".

### Hotspot Freeze Rules (No New Bloat on Hub Classes)
Do **not** add new private member fields, new subsystems, or unrelated helper methods directly onto these existing hub classes—instead, create or extend a dedicated controller/layer/module owned by the hub:
- **`DesktopWorkspace`** (`ui/desktop/include/spark3d/ui/desktop/desktop_workspace.hpp`): Currently a high fan-in header (120+ includers). New desktop features/docks/modes must live in their own `*Controller`, `*Page`, or `*Coordinator` class holding only the narrow interfaces it needs (e.g., `ICommandSession&`, `ViewportWidget*`, command registry), rather than adding fields or private methods to `DesktopWorkspace`. Examples in `ui/desktop/src/`: `ViewCubeController`, `SpaceMouseInput`, `PointSnap`, `DocumentTiles`, `AutomaticSaving`, `RocketTab`, and `BrowserTree`, which makes the rows of the model browser (`model_browser.cpp` keeps the panel, `browser_icons.cpp` has the icons). `WorkspaceCommands` (`workspace_commands.hpp`) holds the commands of drawings, sketches, annotations, and point clouds, one class for each kind, and is the only field that `DesktopWorkspace` has for them. A new kind of command gets a class there.
- **`TabletBridge`** (`ui/tablet/include/spark3d/ui/tablet/tablet_bridge.hpp`): Do not keep growing `Q_PROPERTY` / `Q_INVOKABLE` lists on `TabletBridge`. Group new tablet domains into focused `QObject` sub-models exposed as read-only properties on `TabletBridge` (e.g., `measure`, `section`, `sketch`, `render`, `vault`). The names and icons of steps and settings are in `ui/tablet/src/feature_labels.cpp`, and the commands for what is selected in `context_actions.cpp`: extend those instead of the bridge. The bridge is in one file for each kind of work (`ui/tablet/src/`): `tablet_bridge`, `tablet_selection`, `tablet_handles`, `tablet_touch`, `tablet_tools`, `tablet_steps`, `tablet_view`, and `tablet_render`, which share `tablet_bridge_parts.hpp`.
- **`ModelScene`** (`viewport/src/`): `model_scene.cpp` makes the scene and passes each call on. The calls are in one file for each kind: `scene_bodies`, `scene_layers`, `scene_preview`, `scene_camera`, `scene_selection`, and `scene_section`, which share `model_scene_impl.hpp`. `scene_state.hpp` is what the scene shows, and its parts read it: `scene_picker` finds what the user points at (`pick_shapes`, `part_fit`), `selection_highlight` draws what is selected, `body_looks` gives colors, materials and pictures, and `section_planes` with `body_cut` cuts bodies open. `scene_capture.cpp` takes the bodies and sketches from a document. A command whose preview takes long makes the triangles of its parts before, on another thread, with `PrepareParts` (`prepared_shapes.cpp`), as Track does. Follow the `*Layer` / `*Actor` pattern (`datum_layer`, `handle_layer`, `annotation_layer`, `grid_layer`, `area_layer`, `stand_in_layer`, `decal_actor`, `painting_actor`) for a new rendering concern, rather than expanding `ModelScene::Impl`.
- **`ViewportWidget`** (`viewport/src/`): `viewport_widget.cpp` keeps the window and draws it. Its other parts are in `viewport_widget_content`, `_picking`, `_camera`, and `_input`, and share `viewport_widget_parts.hpp`.
- **`DocumentSession` & `feature_operations.cpp`** (`core/document/src/`): `feature_operations.cpp` only says which function makes a feature. The functions are in one file for each domain (`hole_features`, `pattern_features`, `extrude_features`, `profile_features`, `body_features`, `constraint_features`, `patch_features`, `component_features`, declared in `feature_evaluators.hpp`), beside `sheet_metal_features`, `surface_operations`, `part_commands`, and others with a header of their own. Put a new feature into the file of its domain or into a new one, and transaction helpers into files of their own as well. `document_session.cpp` keeps the document, its transactions, and undo. The commands are in one file for each kind: `session_features`, `session_editing`, `session_components`, `session_formulas`, `session_configurations` (with the design rules), and `session_queries`, beside `session_rebuild` and `session_ocaf`, and share `document_session_impl.hpp`. `feature_evaluation.cpp` builds one feature, `basic_features` the basic bodies and changed edges and faces, `target_bodies` the bodies it works on, and `topology_ids` keeps the IDs of faces and edges. `wall_names` keeps those of the walls that a Shell makes, by the faces behind them: a new feature whose faces come from an offset uses it too, and never the order of the faces. `face_origins` does it for the faces that come from a sketch, a hole, or a joined body, and `kept_names` has what both share. `document_file.cpp` writes and reads a document, with its contents in `sketch_json`, `shape_json`, and `feature_json`, which share `json_names.hpp`.
- **`KernelAdapter`** (`core/kernel/include/spark3d/kernel/kernel_adapter.hpp`): One file in `core/kernel/src/` for each family of operations: `kernel_primitives`, `kernel_sweeps`, `kernel_booleans`, `kernel_fillets`, `kernel_shell_draft`, `kernel_direct_edit`, `kernel_holes_patterns`, `kernel_surfaces`, `kernel_queries`, and `kernel_brep_text`. They share `kernel_helpers.hpp` and `topology_tracker.hpp`. An offset made by the library goes through `steady_order.hpp`, because the names of faces come from their order. Many copies of one part in a body go through `PlaceCopy` and `GroupCopies` (`shape_groups.hpp`), so that only one of them is measured and checked. A new family gets a file and a header of its own, as `mold_split.cpp` and `smooth_fillets.cpp` do.
- **Larger work of the kernel** (`core/kernel/src/`): each is one file that runs the steps, files with the steps, and a private header with what they share, in a namespace of its own. `mold_split`: `mold_silhouette`, `mold_wall_cuts`, `mold_parting_line`, `mold_parting_face` (`mold_dividing.hpp`). `mesh_round`: `round_region_guesses`, `round_region_checks`, `round_surface` (`round_region_parts.hpp`). `mesh_round_solid`: `round_solid_curves`, `round_solid_loops`, `round_solid_faces` (`round_solid_parts.hpp`). `mesh_shape`: `mesh_closing`, `mesh_regions`, `mesh_to_solid` (`mesh_shape_parts.hpp`). `edit_faces`: `face_mover`, `face_mover_edges` (`face_mover.hpp`). `smooth_fillets`: `full_round_fillet` (`rounding_parts.hpp`). `solid_from_surfaces`: `surface_pieces`, `surface_item_names` (`surface_joining.hpp`). `surface_features`: `surface_edits` (`surface_work.hpp`). `surface_blend`: `surface_skin`. `unwrap`: `unwrap_mesh`. `solid_loft`: `solid_loft_rails`.
- **Design history** (`core/recognition/src/`): `design_history.cpp` replays a part step by step with the class `Replay` (`design_replay.hpp`). Its steps are in `replay_sketches`, `replay_sweeps`, `replay_holes`, `replay_edges`, `replay_sheet_metal`, and `replay_shells`.
- **PLC programs** (`core/electronics/plc/`): `plc_compiler.cpp` runs the compiler. `plc_lexer` divides the text, and the rest is in `plc_declarations`, `plc_tasks`, `plc_statements`, and `plc_expressions`, which share `plc_compiler_parts.hpp`.
- **Connecting solids** (`core/connect/src/`): `connect_faces.cpp` runs the steps in `connect_plan`, `connect_solids`, and `connect_checks` (`connect_parts.hpp`).
- **Welds**: one body for each weld, never joined with the parts. `core/kernel/src/` makes them: `weld_joints` finds where parts meet, `weld_seam` where a weld runs, `weld_pieces` its pieces, `weld_beads`, `weld_grooves`, and `weld_others` the solids, with `weld_sweep`. `weld_borders` keeps them inside the edges of their parts. `core/document/src/welds.cpp` keeps them with their parts, `core/mbd/src/weld_symbols.cpp` derives their symbols, `core/simulation/src/weld_strength.cpp` and `weld_fatigue.cpp` check them in studies, and `viewport/src/bead_look.cpp` draws their ripples. A new kind of weld gets a case in each of these, not a feature type of its own.
- **Fasteners in holes**: in `core/document/src/`, `hole_walls` finds the walls of holes, what lies under a head, and holes that are filled. `fastener_fill` (Fill Holes), `bolted_joints`, and `fastener_places` (the same fastener in all picked holes, and equal holes) use it. `fastener_stack` says how long a screw has to be. In `ui/desktop/src/`, `library_commands.cpp` runs the Content Center, `library_picker` has its lists, and `seat_places` the places of the parts.
- **Views of drawings** (`core/drawing/src/`): `model.cpp` keeps the views of a model and says when they are made. `view_compute.cpp` makes one, with the steps in `view_lines`, `view_cuts`, `view_edges`, and `view_holes`, all declared in `view_parts.hpp`. `model_sizes` finds the sizes that a view shows. Put a new step into the file of its kind or into a new one, not into `model.cpp` or `Compute`. `sheet_graphics.cpp` composes a sheet, with the steps in `draw_views`, `draw_dimensions`, and `line_gaps`, declared in `sheet_parts.hpp`. `view_placing.cpp` finds places for views without the user. `drawing_file.cpp` writes and reads a drawing, with its items in `view_json`, `item_json`, `sign_json`, and `style_json`, declared in `drawing_json.hpp`.
- **Studies** (`core/simulation/src/`): `study.cpp` holds the studies and what each kind takes, `study_file.cpp` saves them, `study_texts.cpp` names them, and `study_checks.cpp` says what is missing. `DeckWriter` (`deck_writer.hpp`) writes the input file of CalculiX, with its parts in `deck_supports`, `deck_loads`, `deck_model`, and `deck_steps`. `impact.cpp` follows an impact, with `impact_contact` and `impact_results`, `print_warping.cpp` a print, with `print_warping_bricks` and `print_warping_solving`, and `air_solver.cpp` the moving air, with `air_solver_heat`. The panels of a study are in `simulation_panels`, `simulation_materials`, and `simulation_loads` (`ui/desktop/src/`), and share `simulation_panel_parts.hpp`.
- **`SketchEditor`** (`core/sketch/src/`): `sketch_editor.cpp` keeps the sketch, its undo steps, and simple changes. The other commands are in one file for each kind: `sketch_editor_insert`, `_constraints`, `_dimensions`, `_trim`, and `_copies`, beside `sketch_edit_shapes`. `datum_projection` brings planes, axes, and points of the model into a sketch. They share `sketch_editor_parts.hpp`.
- **`DrawingCanvas`** (`ui/desktop/src/`): `drawing_canvas.cpp` keeps the sheet and the running tool. Its parts are in `drawing_canvas_prompts`, `_picking`, `_items`, `_input`, and `_paint`, beside `drawing_cut_tools` and `drawing_placing`. A new tool with a state of its own gets a class of its own.
- **`SketchCanvas`** (`ui/desktop/src/`): `sketch_canvas.cpp` keeps the open sketch and its tools. Its parts are in `sketch_canvas_camera`, `_picking`, `_input`, and `_paint`, beside `_shapes`, `_snaps`, `_dimensions`, `_datums`, and `_marks`. `DatumRows` hands planes and axes that are clicked in the model browser to Project Geometry. A new tool with a state of its own gets a class of its own.
- **`ParameterDialog`** (`ui/desktop/src/`): `parameter_dialog.cpp` builds a panel, checks it, and closes it. Its other parts are in `parameter_inputs`, `parameter_picks`, and `parameter_placing`, and share `parameter_dialog_parts.hpp`.
- **`PdmPage`** (`ui/desktop/src/`): `pdm_page.cpp` builds the page of Spark Vault and its lists. Its other parts are in `pdm_page_connect`, `_details`, `_commands`, `_transfer`, and `_changes`, and share `pdm_page_parts.hpp`. A new dialog or list gets a `pdm_*` file of its own.
- **`RenderPage`** (`ui/desktop/src/`): `render_page.cpp` keeps the running picture. Its other parts are in `render_page_panels`, `_settings`, `_selection`, `_saving`, and `_controls`, and share `render_page_parts.hpp`.
- **`FeatureForm`** (`ui/desktop/src/`): `feature_form.cpp` keeps the form of a feature, its preview, and plain inputs. Its other questions are in `feature_form_picks`, `feature_form_sketches`, and `feature_form_repeats`, and the plain fields for numbers in `feature_form_values`, beside one `feature_form_*` file for each kind of feature. `feature_form_bolts` has the holes of a Bolted Joint. A panel that makes several features in one step leaves the others in `AlsoMake`. `space_drawing.cpp` draws a 3D sketch.
- **Open documents and model files** (`ui/desktop/src/`): `open_documents.cpp` sets documents aside and shows them, `document_tabs.cpp` makes their tabs, and `open_document.hpp` is what one holds. `model_files.cpp` opens and imports, `model_export.cpp` exports, and `mesh_to_solid.cpp` converts a mesh, with `mesh_conversion`.
- **`PresentationEngine`** (`core/presentation/src/`): `presentation_engine.cpp` keeps the steps and makes their lists. `presentation_json` saves them, `presentation_clearance` checks the way of the parts, and `presentation_export` makes web pages, PDFs, and videos.
- **Commands of drawings and sketches** (`ui/desktop/src/`): `drawing_commands.cpp` shows, leaves, and exports a drawing. The other commands are classes, each with a header of its own: `DrawingViewCommands`, `DrawingItemCommands`, `DrawingSymbolCommands`, `DrawingStyleCommands`, `DrawingTableCommands` (with `drawing_table_panels.cpp`), and `DrawingSheetCommands`. `sketch_commands.cpp` runs the commands of the open sketch and `sketch_open_commands` opens it, beside the classes `SketchShapeCommands` and `SketchConstraintCommands`. `AnnotationCommands` and `PointCloudCommands` work in the 3D view.
- **Aircraft** (`core/aircraft/src/`): `electric_drive` is the motor, propeller, and battery together, `propeller_estimate` makes the values of a propeller from its diameter, pitch, and blades, `battery_types` has the four kinds of battery, and `stall` the slowest speed of a wing. `core/aircraft/flight/src/drive_json.cpp` reads and writes a drive. In `ui/desktop/src/`, `aircraft.cpp` runs the commands of the tab, `aircraft_dialogs` asks for the data, `drive_fields` holds the fields for propellers and batteries that several panels share, `bought_drive_fields` fills in parts of `/core/hobby` (by `bought_drive` in `core/aircraft`), and `aircraft_analysis` shows and exports the results.
- **Rockets**: in `core/document/src/`, `openrocket_import.cpp` makes a document from a design file, with `openrocket_items` and `openrocket_motors` for the rest of its class `RocketImporter`, `PartWeights` (`openrocket_weights`) for what the parts weigh, and `openrocket_parts` for what they mean, and `rocket_features.cpp` makes the features, with the solids in `rocket_solids`. `core/rocketry/src/rail_buttons` has the drag of rail buttons. In `ui/desktop/src/`, `rocket_panel.cpp` asks for a flight, `rocket_results` shows it, `rocket_studies` compares several, `rocket_texts` names things, and `flight_units` shows meters or feet by the unit of the document. Values stay in SI everywhere else.
- **Scans** (`core/scan/src/`): `region_search.cpp` finds the regions of a scan, and `exact_search.cpp` the faces of a mesh from a CAD program. In `core/document/src/`, `known_spaces.cpp` writes and reads the spaces that `scan_solid.cpp` has found.
- **Annotations** (`core/mbd/src/`): `annotations.cpp` says what they are and how they are drawn, `annotation_placing.cpp` finds their plane and the place of their text, and `annotation_json.cpp` saves them. In `ui/desktop/src/`, `annotation_commands.cpp` has the commands, `annotation_editing.cpp` the panel of a size, a sign, or a note, and `annotation_checks.cpp` checks tolerances.
- **Annotations by rules**: in `core/mbd/src/`, `annotation_rules` says what a rule can ask for and checks it, `annotation_rules_json` saves rules, `rule_table` turns them into a table for Excel and back, `annotation_rule_sets` has those of the program, `annotate_by_rules` works out what a part needs by them, and `update_by_rules` what changes when some of it is there already (`Annotation::byRule` marks what rules have written). `screw_holes.hpp` has the clearance holes of screws, which Suggest uses too. `SignOf` (`sign_of.hpp`) gives the datum, tolerance, or texture that an annotation is. In `ui/desktop/src/`, `annotate_by_rules_command.cpp` has the panel, `annotation_rules_dialog` the window of the rules, `rule_rows` the lines of its table, `annotation_rule_store` keeps the rules of this computer and of the company, `rule_files` opens and saves them, `company_rules` shares them through the vault (`vault_annotation_rules` in `services/pdm`, which only knows them as texts), and `advice_list` is the list with check marks that Suggest has too. A new kind of rule gets its name in each of the first three, and the table has it then.
- **Tolerance stack-ups** (`core/mbd/src/`): `stack_up.cpp` finds the chain of sizes, `stack_model_sizes` says which sizes, tolerances, touching faces, and pins connect two places (both share `stack_model.hpp`), `stack_slanted` has distances at an angle to the sizes, `stack_angles` angles, `stack_calculation` works out the results, and `stack_up_report` saves them. The panel is `stack_up_commands.cpp` in `ui/desktop/src/`.
- **Model Based Definition**: in `core/mbd/src/`, `annotation_views` says which annotations a design view shows, `product_data` what the model says about itself, `component_annotations` brings those of placed parts, `control_check` finds faces without a size or place, `size_places` finds where a size is measured, `hole_callout` says all about a hole, `characteristics` numbers what has to be measured, `qif_file` writes it for measuring machines, and `comparison` compares two revisions. In `ui/desktop/src/`, `AnnotationViewCommands` makes the views and `AnnotationReports` the web page, the inspection list, and the colored faces. `model_page.cpp` fills the page in `ui/desktop/web/`, whose 3D picture is `services/pdm/web/scene.js`, which the shared views of the vault use too.
- **Annotations in STEP files**: `core/mbd/step/` turns annotations into `io::StepAnnotation` (`step_annotations`) and back (`step_annotations_reading`). In `core/io/src/`, `step_annotations` writes them with Open CASCADE and `step_annotation_reading` reads them, with `step_annotation_parts`. What Open CASCADE cannot do is changed in the text of the file (`StepFileText` in `step_text`): `step_completion` runs the steps after writing and before reading, with `step_views`, `step_tolerance_details`, `step_sizes` (what the rules of CAx-IF ask of sizes and names, which `step_rules_tests.cpp` checks), `step_callouts`, and `step_cycles`. In `core/mbd/step/src/`, `hole_rims` finds between which faces the depths of a hole are measured. A new kind of data goes into one of these or a new file, never into `brep_io.cpp`.
- **Constraints of assemblies** (`core/assembly/src/`): `constraint_solver.cpp` puts the parts in place. `constraint_terms` says what each kind of constraint asks, `constraint_equations` solves the equations of a group of parts, `free_motions` finds how a part can still move, and `small_matrix` and `solver_math.hpp` have the mathematics. A new kind of constraint goes into `constraint_terms`. `assembly_engine.cpp` keeps the parts, with `assembly_mates` and `assembly_clearance`.
- **Sheet metal** (`core/document/src/`): `sheet_metal_features.cpp` only says which function makes a feature, and makes faces. The others are in `sheet_metal_flanges`, `sheet_metal_edits`, and `sheet_metal_forming`, and share `sheet_metal_support.hpp`. Parts that are made from values are in `generated_features.cpp`, beside `bolted_joints` and `track_features`. In `core/sheetmetal/src/`, `SheetDeveloper` (`sheet_developer`, `sheet_outline`) unfolds a solid, and `sheet_development.cpp` makes the flat pattern of it.
- **IFC files** (`core/bim/src/`): `IfcReader` is in `ifc_reader`, `ifc_reader_types`, and `ifc_reader_parts`, and `IfcWriter` in `ifc_writer`, `ifc_writer_project`, and `ifc_writer_parts`.
- **Sheets of buildings** (`core/bim/src/`): `sheet_composer.cpp` draws them, `default_sheets.cpp` has those that every building gets.
- **`BimMcpServer`** (`core/bim/src/`): `mcp_server.cpp` answers the messages. A new tool gets a function and a line in the table of its file (`mcp_look_tools`, `mcp_edit_tools`, `mcp_check_tools`, or `mcp_file_tools`), and a description in `mcp_tool_list.cpp`.
- **Tools for assistants** (`ui/desktop/src/`): `assistant_files.cpp` lists them, saves, and exports models. Its class `Drawings` (`assistant_drawings`) makes drawings, and `assistant_answers` reads questions and writes answers.
- **Other programs on these modules**: Spark Build has a repository of its own, with this one as a submodule. `ui/shell/program_setup.hpp` says how its main window differs, `help::ProgramFacts` what its manual and About window show, and `icons::UseProgramPictures` which logo it has. Set them before the window is made. CMake files use `SPARK3D_SOURCE_DIR` and `SPARK3D_BINARY_DIR`, never `CMAKE_SOURCE_DIR`. `spark_programs.cpp` (`spark3d_ui_widgets`) finds and starts the other programs of the family.
- **Building tab** (`ui/desktop/src/`): `building_controller.cpp` keeps the building of the document and its picture, `building_start.cpp` opens it in a document of its own and hands it to other programs, and `ui/tablet/src/building_menu.cpp` says where its buttons go on the tablet.
- **`McpServer`** (`services/mcp/src/`): `mcp_server.cpp` answers the messages. `mcp_http.cpp` takes them over HTTP, `builtin_tools` lists and checks the tools, `json_rpc` writes the answers, and `stdout_guard.hpp` keeps other output away from them.
- **`CircuitDialog`** (`ui/desktop/src/`): `circuit_dialog.cpp` runs a circuit and shows its results. `circuit_programs.cpp` has the programs of the chips and what runs them. They share `circuit_dialog_parts.hpp`.

### Header & Compile-Time Hygiene
- Prefer forward declarations in public headers; move `#include`s of concrete types into `.cpp` files.
- Never split a single class's methods across dozens of `.cpp` files as a substitute for decomposition—if a feature has its own state and lifecycle, give it its own class.

---

## 8. OCCT, VTK, and Qt Ownership & Safety Invariants

- **OCCT error handling**:
  - Every `BRep*API_*` builder (`BRepAlgoAPI_*`, `BRepFilletAPI_*`, `BRepOffsetAPI_*`, `BRepBuilderAPI_*`, `BRepPrimAPI_*`) must validate preconditions or wrap OCCT calls in `try { ... } catch (const Standard_Failure&)` and verify `op.IsDone()` before calling `.Shape()`.
  - Never return a null or unvalidated `TopoDS_Shape` as a success `Result<Shape>`; return `Result<T>::Failure(...)` with a clear, actionable message.
  - Prefer `BRepCheck_Analyzer` in geometry tests and in recovery/validation paths.
  - Never silently swallow errors with bare `catch (...)` unless converting them at a C/UI/FFI boundary into a logged failure or `Result::Failure`.
- **Ownership boundaries**:
  - **OCCT objects**: Always use `opencascade::handle<T>` (`Handle(T)`), never raw `new` / `delete`.
  - **VTK objects**: Always use `vtkSmartPointer<T>` / `vtkNew<T>`, never unmanaged raw `::New()` pointers.
  - **Qt objects**: Every heap-allocated `QObject`/`QWidget` must have an explicit parent or be managed by `std::unique_ptr`. Guard asynchronous/deferred Qt lambdas referencing `QObject`s with `QPointer` or receiver-object `connect(sender, signal, receiver, lambda)`.
  - **Non-Qt/non-VTK/non-OCCT heap objects**: Use value semantics, `std::unique_ptr`, or `std::shared_ptr`. Avoid raw owning pointers.
- **Topological stability**: Avoid relying on raw integer sub-shape indices across boolean/fillet rebuilds unless documented as a temporary/local lookup; prefer stable references/naming where persistent feature links are required.
- **No magic casts**: Avoid `const_cast` and `reinterpret_cast` outside narrow C-API/VTK/Qt interop wrappers, and document why each remaining cast is safe.

---

## 9. Refactoring Workflow Rules (For AI & Human Sessions)

When refactoring existing code:
1. **Results stay the same**: A refactoring **NEVER** changes a calculated result, not even in the last digit. Save the results of `spark3d_reference_tests` before the change and compare them exactly after it (`tests/README.md`). A calculation without a saved result gets one first.
2. **Separate structure from behavior**: Never mix a structural refactor (file split, class extraction, rename) with a bug fix or new feature in the same commit or pull request.
3. **One cohesive move per commit/PR**: Keep each refactoring PR small, single-purpose, and reviewable (ideally touching one subsystem or extracting one controller/layer).
4. **Characterization tests first**: Before refactoring any code lacking coverage, add GoogleTest cases in `/tests` locking down its current behavior (validity, volume/area/bounds, topology counts, or command state).
5. **Report faults, don't correct them quietly**: A calculation or physical model that looks wrong is reported with what shows it, and corrected in a commit of its own that says which results change and why.
6. **Older files keep working**: A file from any earlier version must open, be editable, and give the same part. `old_files_tests.cpp` checks it with files that those versions wrote. A new version of the format adds a sample of the version before it.
7. **Preserve public contracts unless explicitly tasked**: Keep existing `ICommandSession`, `KernelAdapter`, and QML contracts intact during internal splits unless a contract change is the explicit goal.
8. **Delete dead code immediately**: Do not leave behind commented-out blocks, unused fallback branches, or orphaned slots/helpers after a refactor.
9. **Update this file**: Whenever a refactor introduces a new module, controller pattern, or shared helper, update the Repository Structure table or Hotspot rules here in the same PR so future sessions follow the new pattern.

---

## Repository Structure

| Path | Purpose | Boundary Rule |
| --- | --- | --- |
| `/core/process` | Out-of-process tool launcher & path helpers (CalculiX, OpenFOAM, ffmpeg, dwg2dxf, cadmpeg) | Headless; zero Qt, zero third-party deps |
| `/core/package` | ZIP container of SPARK3D files with one or several documents (`FILE_FORMAT.md`), addresses of documents inside a file (`documents.hpp`), revisions, safe saving, safe whole numbers from JSON (`json_numbers.hpp`), elements of XML texts (`xml_reader.hpp`), the links between files (`file_links.hpp`), the model of a work instruction from Instructor (`instruction_link.hpp`) and its steps (`instruction_steps.hpp`), what a document says about itself (`property_texts.hpp`) | Headless; zero Qt and OCCT headers |
| `/core/constants` | Physical constants with their sources (`physical_constants.hpp`) | Headers only; needs nothing else |
| `/core/materials` | Materials with physical properties and their sources | Headless; zero Qt headers |
| `/core/kernel` | Open CASCADE (OCCT) adapter & B-Rep modeling operations | Headless; zero Qt headers |
| `/core/bim` | Buildings (BIM): the model, the lines and outlines that parts are made from (`part_form.hpp`; `UpdateShapes` after each change), joining the changes of several people (`shared_building.hpp`), IFC2x3/IFC4/IFC4.3 reading and IFC4 writing, editing, collisions, schedules, checks, and sheets | Headless; zero Qt, zero third-party libraries except nlohmann_json |
| `/core/bim_engines` | Connects buildings with DXF/DWG plans, PDF sheets, OCCT, libslvs, and CalculiX; the program `spark3d-bim` for the command line | Headless; zero Qt headers |
| `/core/machining` | Milling and flat cutting: toolpaths, nesting, G-code programs, and the simulator that reads each program back | Headless; zero Qt and OCCT headers |
| `/core/meshedit` | Mesh booleans, hollowing, smoothing, repair, and sections | Headless; zero Qt and OCCT headers |
| `/core/freeform` | Subdivision / cage editing and freeform sections | Headless; zero Qt headers |
| `/core/sketch` | 2D/3D sketch editor & SolveSpace (`libslvs`) constraint solver adapter | Headless; zero Qt headers |
| `/core/hobby` | Tables of parts that people buy for models: motors, servos, speed controllers, batteries, and electronics, each value with its source. `core/generators/src/hobby_shapes.cpp` draws them | Headless; needs nothing else, because other calculations use the tables too |
| `/core/generators` | Gears, shafts, springs, bearings, bolts, frames, pipes, standard parts library | Headless; zero Qt headers; needs `/core/kernel` and the tables of `/core/hobby` only, because other programs use the library of standard parts |
| `/core/trade` | Builders of cabinets, kitchens, Gridfinity, bricks, fans, and steel connections: bodies in a part, or parts of an assembly. The add-ons in `/ui/desktop/addons` ask the questions | Headless; zero Qt headers |
| `/core/inspection` | Draft, undercut, and wall-thickness surface analysis | Headless; zero Qt headers |
| `/core/scan` | 3D scan region detection (CGAL), alignment, and model comparison | Headless; zero Qt and OCCT headers |
| `/core/connect` | Automatic connecting solids joining chosen faces around obstacles | Headless; zero Qt headers |
| `/core/document` | Parametric feature tree, OCAF/document session, commands, & undo/redo | Headless; zero Qt headers |
| `/core/drawing` | 2D drawing sheets: views, dimensions, notes, title blocks, DXF | Headless; zero Qt headers |
| `/core/mbd` | Model-Based Definition: GD&T, tolerances, datums, welds, STEP MBD | Headless; zero Qt headers |
| `/core/motion` | Motion studies and Free Mode: assemblies as moving bodies, the engine behind `IMotionEngine` (Project Chrono), curves and answers in words | Headless; zero Qt headers; Chrono headers only in its `chrono_*` files |
| `/core/calculators` | Machine-element strength and life calculators | Headless; zero Qt headers |
| `/core/assembly` | Assembly engine, mate constraint solver, and clearance/contact checks | Headless; zero Qt headers |
| `/core/sheetmetal` | Sheet-metal flanges, bends, folds, punches, flat patterns | Headless; zero Qt headers |
| `/core/recognition` | Feature recognition on imported solids, design history, solid comparison | Headless; zero Qt headers |
| `/core/io` | STEP, IGES, BREP, STL, OBJ, glTF, 3MF, DXF, SVG, 2D/3D PDF | Headless; zero Qt headers |
| `/core/meshing` | Gmsh C++ bridge | Headless; zero Qt headers |
| `/core/solvers` | Out-of-process CalculiX & OpenFOAM runners | Headless; zero Qt headers |
| `/core/simulation` | FEA/CFD studies: loads, supports, solver decks, results, and reports | Headless; zero Qt headers |
| `/core/electronics` | Electronic devices, KiCad boards, AVR/ESP32/Pico/Pi/PLC simulation & wiring | Headless; zero Qt headers |
| `/core/aircraft` | Airfoils, wings, flow5 aerodynamics, drone frames, electric propulsion, flight | Headless; zero Qt headers |
| `/core/rocketry` | Model rockets: mass/CG, stability, drag, motor files, altitude & flight; their solids in `/core/rocketry/shapes` | Headless; zero Qt headers |
| `/core/flight` | JSBSim 6-DOF flight dynamics and flight recording | Headless; zero Qt headers |
| `/core/presentation` | Assembly work instructions, sequencer, MBOM/BOP, assembly manual with pictures | Headless; zero Qt headers |
| `/viewport` | Unified VTK + OCCT IVtk rendering, overlays, picking, & ParaView filters | Depends on `/core`; zero `/ui` deps |
| `/viewport/render` | Photorealistic path tracer, Embree/OIDN, material library, lighting | Depends on `/core`; zero VTK, Qt, or `/ui` |
| `/ui/files` | Opens and names files by the addresses that Android's file window returns | Qt 6 Core only; shared by desktop and phone |
| `/ui/sheets` | Reads drawing files and paints sheets | Qt 6 Gui only; shared by desktop, tablet, phone |
| `/ui/icons` | Original SVG command icons and light/dark themes | Qt 6 Gui/Svg only; shared by desktop and tablet |
| `/ui/touch` | Lists and texts that a finger scrolls (`finger_lists.hpp`) | Qt 6 UI library; shared by desktop, tablet, phone, and Spark Vault |
| `/ui/help` | User manuals of SPARK3D and Spark Vault (`manual.md`, `vault_manual.md`), icon help pop-ups, About window, and the startup screen (`startup_screen.hpp`, computers only) | Qt 6 UI library; shared by desktop and tablet |
| `/ui/vault` | Spark Vault browser QML/C++ UI | Qt 6 UI library; depends on `services/pdm` |
| `/ui/vault_app` | Spark Vault as a program of its own for Windows, Linux and Android; opens files in SPARK3D or Instructor (`spark_programs.cpp` of `spark3d_ui_widgets`) | Qt 6 UI; uses `spark3d::ui_vault_windows`, never `spark3d::ui_desktop` |
| `/ui/desktop` | Autodesk Inventor-style ribbon, model browser, docks. Two libraries of its files are shared with `/ui/vault_app`: `spark3d_ui_widgets` (theme, ribbon parts, lists, files) and `spark3d_ui_vault_windows` (`pdm_*`) | Qt 6 desktop UI layer; zero direct OCCT headers; the two shared libraries never use the rest of it |
| `/ui/tablet` | Shapr3D-style minimalist touch/stylus QML interface | Qt 6 tablet UI layer; never depends on `/ui/desktop` |
| `/ui/phone` | Viewer for models, assemblies, and drawings on phones/foldables | Reuses `/ui/tablet` & `/ui/sheets`; never `/ui/desktop` |
| `/ui/shell` | Shared Qt 6 host with live Desktop <-> Tablet switch & command registry; command search words (`command_matching.cpp`) and what each workspace and level shows (`ribbon_presets.cpp`), and how another program differs (`program_setup.cpp`). The main window is the library `spark3d::ui_shell` | Qt 6 host shell; those three files stay Qt-free |
| `/services/mcp` | Model Context Protocol JSON-RPC server | Clean interface; zero Qt headers |
| `/services/automation` | Design rules and parametric trade-study sweeps (`ICommandSession`) | Clean interface; zero Qt headers |
| `/services/scripting` | JavaScript part-modeling runner backed by `ModelApi` | Qt QJSEngine adapter; no `/core` leakage |
| `/services/plugins` | Reads, checks and keeps add-ons (called plugins in the code): commands with questions as data, and scripts or a program of their own | Clean interface; zero Qt headers |
| `/services/ai` | Provider-agnostic LLM client (Cloud + Ollama/llama.cpp), and the conversations of AI Chat: `ChatClient` streams answers, `ChatSession` runs the loop between the model and the tools of `/services/mcp` | Clean interface boundary |
| `/services/voice` | `ISpeechToTextProvider` (Wispr Flow API + whisper.cpp) | Clean interface; zero Qt headers |
| `/services/motors` | Rocket motor lookup on ThrustCurve.org | Clean interface boundary |
| `/services/updates` | New versions of SPARK3D on GitHub: their order, signatures (`scripts/sign_release.py`), and downloads | Clean interface boundary; Windows and Linux only |
| `/services/cloud` | S3/MinIO storage, QtKeychain | Clean interface boundary |
| `/services/pdm` | Spark Vault, `spark3d-pdm-server`, and vault client | Clean interface boundary |
| `/addon-kit` | What people need to write an add-on that is a program of its own: the messages (`README.md`), a C++ and a Python part, and a sample of each. SPARK3D starts the program in `AddonProcess` and answers it in `AddonHost` (`ui/desktop`). `vault` describes the interface of the Spark Vault server for business systems; keep it right when commands change | Nothing but the standard libraries of C++ and Python; MIT license, so no code from other parts of SPARK3D |
| `/designs` | Starter aircraft/drone designs with authors and licenses | Unchanged design files and `design.json` only |
| `/android`, `/ios` | Mobile platform manifests, icons, and packaging glue; `/android/vault` holds what differs for Spark Vault | Platform wrappers only; no business logic |
| `/packaging` | Windows & Linux installers and app icons | Built by `scripts/make_installer.py`; tools pinned |
| `/scripts/startup_pictures` | Makes the pictures of the startup screen: parts, their rendering, and the drawing half with the logo | Not part of the program; built only as the target `spark3d_startup_part` |
| `/external` | Git submodules ONLY for small unaltered libs not in vcpkg (`libslvs`, `simavr`) | No raw vendored dumps |
| `/tests` | GoogleTest headless geometry, mesh, solver, and UI regression tests | Automated regression suite |

---

## Pre-Commit Verification Checklist

1. **No vendored or build artifacts**: Confirm zero upstream sources, binaries, archives, `build/`, `vcpkg_installed/`, or `toolchains/` are staged (`git status` / `git diff --staged`).
2. **Boundary checks pass**: Run `python3 scripts/check_boundaries.py` (and `python3 tests/boundary_tests.py` when editing boundary rules) to confirm:
   - Zero Qt headers or `Qt6::*` linkage under `/core`.
   - Zero OCCT headers in `/core/process`, `/core/package`, `/core/machining`, `/core/meshedit`, `/core/scan`, or `/ui`.
   - Zero Qt or VTK headers in `/viewport/render`; zero `/ui` includes in `/viewport`; zero `/ui/desktop` includes in `/ui/tablet` or `/ui/phone`.
   - Zero Qt headers in `/services/mcp`, `/services/automation`, `/services/plugins`, or `/services/voice`.
3. **Manifest hygiene**: Any dependency change is recorded strictly in `vcpkg.json` (with `builtin-baseline`), `tools-manifest.json`, or as an unaltered Git submodule in `/external`.
4. **Code quality & size**: Modified C++20 files are formatted and checked as section 5 says, compile with zero warnings, and did not grow frozen hotspot classes (`DesktopWorkspace`, `TabletBridge`, `ModelScene`, `DocumentSession`, `KernelAdapter`).
5. **Tests pass**: Relevant GoogleTest suites in `/tests` (and `ctest --preset <preset>`) pass; new or refactored code has test coverage. A change to a file reader also passes `spark3d_damaged_files_tests`, best with the memory checks of the preset `linux-clang-asan` (`tests/README.md`).
6. **Name check**: `python3 scripts/product_name.py` finds no text with the old name.
7. **Privacy check**: `python3 scripts/check_personal_info.py source` (and `python3 tests/personal_info_tests.py`) finds nothing.
8. **Results and QML**: `spark3d_reference_tests` passes, and `scripts/check_qml.py` finds nothing when a QML file changed.
