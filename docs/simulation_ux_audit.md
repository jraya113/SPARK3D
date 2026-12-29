# SPARK3D Simulation UX Audit & Reference Design Spec (Thread 0)

> **Scope:** Read-only audit of SPARK3D `v0.7.5` simulation surfaces paired with online UX research of **PrePoMax**, **Autodesk Inventor Nastran**, **Ansys Mechanical**, **Siemens Simcenter 3D**, **PTC Creo Simulation Live**, and **Shapr3D**. This spec is the handoff contract for **Thread 1** (Simulation Study Tree & real `Gmsh → CalculiX (.frd)` workflow).

---

## 1. Current State Audit (SPARK3D `v0.7.5`)

### What Already Works Under the Hood
- **Meshing ([gmsh_mesher.hpp](../core/meshing/include/spark3d/meshing/gmsh_mesher.hpp), [meshing_types.hpp](../core/meshing/include/spark3d/meshing/meshing_types.hpp))**: In-memory OCCT import via Gmsh C++ API, `NamedFaceGroup` Physical Groups, quadratic `.inp` (CalculiX `C3D10`) and linear `.msh` (OpenFOAM MSH 2.2) export.
- **Solvers ([solver_runner.hpp](../core/solvers/include/spark3d/solvers/solver_runner.hpp))**: Out-of-process `CalculiX (ccx)` and `OpenFOAM` runners with live log callbacks and `std::atomic<bool>* cancelToken`.
- **Post-Processing ([post_processing.hpp](../viewport/include/spark3d/viewport/post_processing.hpp), [vtk_von_mises_filter.hpp](../viewport/include/spark3d/viewport/vtk_von_mises_filter.hpp))**: CalculiX `.frd` ASCII parser, `.vtu` and `vtkOpenFOAMReader`, multi-threaded `vtkVonMisesStressFilter`, `CoolToWarm`/`Viridis` transfer functions, draggable `vtkScalarBarWidget`, `vtkWarpVector` deformation, `vtkImplicitPlaneWidget2` + `vtkCutter` slice, and `vtkStreamTracer`.

### UX Gaps & Friction Points
| Area | Current Behavior (`v0.7.5`) | Friction / Missing Workflow |
|---|---|---|
| **Desktop `Simulate` Ribbon** | Only 2 buttons: `Mesh (Gmsh)` settings dialog and `Stress Field` preview toggle ([desktop_workspace.cpp](../ui/desktop/src/desktop_workspace.cpp)). | No Study creation, no Material assignment, no Constraint/Load face picking, no Solve/Cancel button, no live solver log drawer, no Probe/Warp/Slice/Safety Factor toggles. |
| **Left Browser Tree** | Has `Model` and `iLogic` tabs only. | No `Simulation` Study Tree tab to see setup hierarchy, missing inputs, dirty/stale meshes, or result sets at a glance. |
| **Readiness Feedback** | Users get no visual cue whether a study is ready to solve or broken after a CAD edit. | No traffic-light / icon badges (valid, out-of-date, missing input, running, failed). |
| **Geometry-to-BC Feedback** | No 3D visual glyph overlays for Fixed supports (triangles/pins), Forces (arrows), or Pressures (surface arrows). | Users cannot visually confirm load direction or magnitude on the CAD face. |
| **Results Exploration** | `OnToggleSimulationPreview()` renders synthetic `std::sin(...)` demo scalars instead of real `.frd` output. | No real `.frd` loading, no deformation scale slider, no dynamic hover/click **Probe**, no custom legend min/max clipping, no min/max extrema pins. |
| **Tablet Mode (`Shapr3D`)** | [TabletOverlay.qml](../ui/tablet/qml/TabletOverlay.qml) has `Sketch`, `Add`, `Tools`, `Visuals` rail only. | Heavy solves belong in `/services/cloud` Docker worker, but Tablet mode needs a lightweight **Results Viewer** pill (quantity toggle, deformation slider, probe badge, remote job status). |

---

## 2. Key Patterns Adopted from Industry References

| Reference | Best UX Pattern to Adopt in SPARK3D |
|---|---|
| **PrePoMax** *(Open-source CalculiX GUI)* | **Three-stage mental model** matching our pipeline: *Geometry/Mesh → FE Model (Materials, Steps, BCs, Loads, Interactions) → Results*. Visual 3D load/BC arrow symbols in the viewport and clean right-click actions on every tree node. |
| **Autodesk Inventor Nastran** | Left-to-right **task-ordered ribbon** matching our Inventor desktop shell, plus **Idealizations** linking CAD bodies to material properties and warning badges when an upstream CAD change breaks a face reference. |
| **Ansys Mechanical** | **Outline Tree status badges** — the single highest-clarity UX convention in FEA: Green `✓` (valid/solved), Yellow `⚡` (needs solve / out-of-date), Green `⚡` (solving now), Red `⚡` (failed), `?` (incomplete/missing input), Red `✕` (broken TNaming face link), dimmed/strikethrough (suppressed). |
| **Siemens Simcenter 3D** | **Result Probes as first-class tree objects** that can be linked back to **Expressions (`fx` Parameters)** for parametric design loops and trade studies. |
| **PTC Creo Simulation Live** | **Interactive Results Legend directly in the canvas**: dropdown to swap quantity (`von Mises`, `Displacement`, `Factor of Safety`, `Principal Stress`) & units, double-click/drag to clip min/max, one-click `Min`/`Max` 3D pin toggles, and **hover-query → click-to-pin Probe**. |
| **Shapr3D** | **Selection-first floating contextual menu** for Tablet/touch mode: tapping a face reveals only relevant actions; tapping a result hotspot drops a clean floating probe badge without crowding the viewport with docks. |

---

## 3. Recommended Desktop UX Design (Thread 1 Blueprint)

### A. Left Browser: Add 3rd Tab — `Model | iLogic | Simulation`
```text
Study 1 (Linear Static — CalculiX)          [⚡ Needs Solve]
├── Idealizations & Materials
│   └── Solid_1  [Aluminum 6061, E=69 GPa]  [✓]
├── Mesh (Gmsh C3D10, h=3.0 mm)             [⚡ Out of Date]
│   └── Stats: 14,280 nodes / 8,912 elems
├── Constraints (BCs)
│   └── Fixed_1  (body_1/face/0)            [✓]
├── Loads
│   ├── Force_1  (-1000 N Z, body_1/face/5) [✓]
│   └── Gravity  (9.81 m/s² -Z)             [suppressed]
├── Contacts / Interactions
│   └── (none)
├── Solver Setup & Log
│   └── Target: Local ccx  |  Docker Worker [✓]
└── Results                                 [— Not Solved]
    ├── von Mises Stress (MPa)
    ├── Total Displacement (mm)
    ├── Factor of Safety (Yield / VM)
    └── Probes
        └── Probe_MaxCorner (click to pin)
```

### B. Readiness Status Badges (Ansys-Inspired State Machine)
```mermaid
stateDiagram-v2
    [*] --> Incomplete: Missing material, BC, or load (?)
    Incomplete --> NeedsSolve: All required inputs valid (Yellow bolt)
    NeedsSolve --> Solving: User clicks Solve (Green bolt)
    Solving --> Solved: Exit code 0 + .frd loaded (Green check)
    Solving --> Failed: Non-zero exit / divergence (Red bolt)
    Solved --> NeedsSolve: CAD rebuild / param or BC edit (Yellow bolt)
    Failed --> NeedsSolve: User edits BC, load, or mesh
```

- **`Solve` button gating:** Enabled only when **Material ✓**, **Mesh ✓ (or auto-mesh enabled)**, **≥1 Constraint ✓**, and **≥1 Load ✓**. Hovering a disabled `Solve` button shows the exact missing item tooltip (e.g., *"Add at least one Fixed Support"*).

### C. Grouped `Simulate` Ribbon (Left-to-Right Workflow)
Replace the current 2-button `Simulate` tab with 7 Inventor-style grouped panels:
1. **`Study`**: `New Study` (Linear Static / Modal / Buckling / Thermal) · `Duplicate`
2. **`Material`**: `Assign Material` (linked directly to our QAT material catalog: E, ν, density, yield strength!)
3. **`Constraints`**: `Fixed Support` · `Roller / Sliding` · `Symmetry` · `Pin`
4. **`Loads`**: `Force` · `Pressure` · `Gravity` · `Moment`
5. **`Mesh`**: `Mesh Settings` · `Generate Mesh` · `Toggle Mesh Overlay`
6. **`Solve`**: `Solve` *(green primary button)* · `Cancel` · `Solver Log` · `Local / Docker` target selector
7. **`Results`**: `von Mises` · `Displacement` · `Factor of Safety` · `Deform Scale` · `Slice` · `Probe` · `Min/Max`

### D. In-Viewport Legend, Probe & Live Log Drawer
- **Floating Results Legend (right side, below ViewCube/NavBar):**
  - Quantity dropdown (`von Mises (MPa)`, `Displacement (mm)`, `Factor of Safety`), unit readout, `CoolToWarm` / `Viridis` swatch toggle.
  - Editable Min/Max clamp fields (double-click to highlight yielding regions where `VM > σ_yield`).
  - Toggle buttons for **Max/Min 3D pins**.
- **Interactive Probe:**
  - Hovering over a solved surface shows a lightweight dynamic tooltip (`VM: 42.3 MPa | U: 0.18 mm`).
  - Clicking pins a persistent `Probe` entry into the `Simulation` tree (which can later export to `fx` parameters for optimization).
- **Bottom Collapsible `Solver Log` Drawer:**
  - Hidden until `Solve` starts (or user clicks `Solver Log`).
  - Streams live `Gmsh` and `ccx` stdout/stderr with elapsed timer, progress state, and working **`Cancel`** button wired to `cancelToken`.

### E. Right-Click Context Menus (Matches Inventor & PrePoMax)
- Right-clicking a **Load / Constraint** in the tree: `Edit...`, `Suppress / Unsuppress`, `Zoom To Face`, `Delete`.
- Right-clicking **Mesh**: `Generate Mesh`, `Clear Mesh`, `Show/Hide Wireframe`.
- Right-clicking **Study**: `Solve`, `Export .inp Deck`, `Open Working Folder`, `Delete Results`.
- Right-clicking a **CAD Face** in `Simulate` tab: adds `Apply Fixed Support`, `Apply Force...`, `Apply Pressure...` directly to the existing **8-Sector Marking Menu**.

---

## 4. Recommended Tablet UX Design (`Shapr3D` Mode)
Heavy meshing/solving stays on the remote `/services/cloud` Docker worker so Android/tablet stays light:
- **No heavy left Simulation dock by default.**
- When a study exists, show a single **frosted floating top-right pill**: `Study 1 · [Status Dot] · Solve / Results`.
- In **Results View**, show a minimal bottom pill bar: `von Mises | Disp | FoS`, a compact **Deform Scale** slider, and tap-to-**Probe** floating callout badge anchored to the tapped point.

---

## 5. Thread 1 Implementation Checklist (Acceptance Criteria)
1. Create headless `/core/simulation` (zero Qt headers) defining `SimulationStudy`, `MaterialAssignment`, `BoundaryCondition` (TNaming face IDs), `CalculixDeckGenerator`, and `StudyReadiness` state evaluator.
2. Add the **`Simulation`** tab to the left browser with Ansys-style status badges (`✓`, `⚡`, `?`, `✕`).
3. Expand the Desktop **`Simulate`** ribbon into the 7 left-to-right panels above, reusing the existing QAT material catalog for density/E/ν/yield strength.
4. Wire live asynchronous `Gmsh → ccx` execution with a collapsible **`Solver Log`** drawer and working **`Cancel`** button.
5. Replace synthetic `std::sin(...)` preview with **real `.frd` results** via `PostProcessing::LoadCalculixFrd` + `vtkVonMisesStressFilter`, including Deformation Scale, Slice, Factor of Safety, Min/Max pins, and dynamic Probe.
6. Verify with an honest GoogleTest end-to-end test (`SimulationStudy → Gmsh → ccx → .frd → von Mises`) matching Euler-Bernoulli cantilever beam theory.
