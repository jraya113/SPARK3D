# Closing the gaps with InventCraft

InventCraft (<https://github.com/jraya113/inventcraft>, MIT license) is a parametric CAD program written in Python. This plan covers seven things that it does and SPARK3D does not do, or does only in part. Its behavior is the model, not its code: everything here is designed for the C++20 modules of SPARK3D.

Not part of this work: translations, macOS, Inventor `.iam` and Fusion `.f3d` import, live CNC streaming, and the MyPlasm workflow.

The items are built in the order 7, 6, 1, 2, 3, 4, 5. All of them are written first and tried together afterwards.

## Libraries

| Library | License | vcpkg port | Used for | Decision |
| --- | --- | --- | --- | --- |
| Project Chrono 8.0.0 | BSD-3-Clause | `chronoengine` | Motion studies and Free Mode | Taken, built without the instructions of the building computer's processor (`USE_SIMD=OFF`), see below |
| Bullet | Zlib | part of Chrono | Collisions between parts | Comes inside Chrono, no port of its own |
| V-HACD 4.1.0 | BSD-3-Clause | `v-hacd` | Convex pieces of parts for collisions | Taken, a single header |
| sentry-native 0.17.7 with Crashpad | MIT, Apache-2.0 | `sentry-native` | Reports of crashes, kept on the computer | Taken without its upload part (no `transport` feature) |
| OpenSSL | Apache-2.0 | `openssl`, already there | SHA-256 and Ed25519 for updates | Taken in place of libsodium, because SPARK3D ships it already |
| QtKeychain | BSD-3-Clause | `qtkeychain-qt6`, already there | Keys of AI providers | Taken |
| Jolt Physics | MIT | `joltphysics` | Free Mode | Not needed, Chrono is fast enough |
| WinSparkle | MIT | `winsparkle` | Updates | Not taken: only Windows, and it wants a feed file of its own beside the releases of GitHub |

### Measured: is Chrono fast enough for Free Mode?

A trial with chains of ten bars on hinges, on four processors that were also compiling SPARK3D, in seconds of work for one second of motion:

| Parts | Direct solver, no collisions | Iterative solver, with collisions |
| --- | --- | --- |
| 10 | 0.04 | 0.03 |
| 50 | 0.21 | 0.13 |
| 100 | 0.43 | 0.27 |

The direct solver (SparseLU) keeps the hinges closed to 0.00005 mm. SparseQR is about 15 times slower with 50 parts. The iterative solver left gaps of up to 9 mm with 80 rounds, so Free Mode corrects the places after each step and studies always use the direct solver. One engine does both jobs.

Measured again while building, with stops at the ends of joints and with collisions. ADMM needed 26 seconds for one second of 100 parts, and PMINRES, Barzilai-Borwein and APGD drifted apart. What is used now:

- Without collisions: the direct solver with steps of 0.5 ms, with the places corrected after each step.
- With collisions or a floor: the iterative solver with 200 rounds and steps of 2 ms. Ten parts take 0.4 seconds for one second of motion, forty parts 1.5. Joints open by up to 2 mm on bars of 100 mm for a moment. So numbers for the design come from studies without collisions.
- Parts of the same joint never collide, nor do parts that overlap at the beginning.

Chrono turns on every instruction that the processor of the building computer has. A release made that way would not start on older computers. An overlay port, like those already in `cmake/vcpkg-overlays`, passes `USE_SIMD=OFF`. The sources stay unaltered.

## 7. Crash recovery

**Now:** `RecoveryStore` copies unsaved documents every five minutes into a folder of its own, on a second thread, with a lock file per running program. After a crash, SPARK3D offers the copies with Open, Delete and Later. Android copies when the app goes to the background.

**InventCraft:** copies every minute, and shows a window at the next start.

**What is added**
- One minute instead of five. The time can still be changed or turned off.
- The window gets a picture of each document, the place where it was saved, and Restore, Save As and Discard.
- A limit for the space on the disk, and for the age of copies nobody wanted.
- Crash reports (`CrashReports`), written on the computer only. SPARK3D has no code that sends them. A report holds parts of the program's memory, so the text beside it says to look before giving it to anyone.

**Module:** `ui/desktop/src/recovery_store.*`, new `recovery_window.*`, new `ui/shell/src/crash_reports.*`.

**UI placement:** the window opens at the start. Application Options, General: Automatic Saving. Help: Crash Reports opens the folder. No shortcut.

**Tests:** a program that is killed in the middle of an edit, the copy equals the document, the original file stays the same, old copies go away.

## 6. Editing parts inside the assembly

**Now:** Edit in Place shows the assembly around the part and Return saves it. Open Part switches to a tab that is open already. Adapt Size lets one parameter follow a distance. Local Update compares the content of files, so a cancelled dialog never makes an assembly stale.

**What is added**
- **Parameters across the assembly:** Ctrl+P in an assembly gets a page *Parts* with every parameter of every placed part, such as `Box_width`. A number, or a formula with names of the same part, goes into the part. A formula that reaches outside is kept by the assembly, which gives the part the number.
- Circles are refused, and the message names the parameters.
- Changes in the tab of a part reach the assembly with Local Update (Ctrl+U), without saving the part first. A part is never in memory in two versions.

**Module:** new `core/document/part_parameters.*` (headless), new `ui/desktop/src/part_parameter_page.*`.

**UI placement:** Parameters window, page *Parts*, beside *User Parameters* and *Model Parameters*. Ctrl+P and Ctrl+U as in Inventor. A driven parameter shows its formula in the assembly and in the part's row.

**Tests:** formulas over two parts, save and open, a circle, a part with the same name twice, a part open in another tab.

## 1. Motion and Free Mode

**Now:** joints, constraints, limits, contact sets, Drive, and a mechanism player. Nothing knows about forces.

**What is added**
- `core/motion`: `MotionStudy` (time, gravity, floor, collisions, motors, springs with dampers, forces), its JSON, `IMotionEngine`, and `ChronoEngine` behind it. No Chrono header leaves the module.
- Masses and inertia come from the materials and the exact solids. Constraints and joints become joints of the engine. Parts that a rigid joint or a rigid group holds become one body.
- Results: place, speed and acceleration of every part, force and moment in every joint, force and power of every motor.
- `LiveMotion` for Free Mode, on a thread of its own.

**UI placement**

| Where | What |
| --- | --- |
| Environments tab, *Motion* | Opens the environment with its own tab |
| Tab *Motion*, panel Study | New Study, Study Settings |
| Panel Motors and Loads | Motor, Spring, Force |
| Panel Simulation Player | Run, Keep Position, Save Video |
| Panel Results | Output Grapher, Save Table |
| Panel Exit | Finish (green check), as in every environment |
| Assemble tab, panel Position | Free Mode, with a bar over the view: direction of gravity, Collisions, Keep Position, Put Everything Back |
| Motion panel (dock at the right) | The studies, with the folders Joints, and Motors and Loads. Below them what is done and what comes next, the answer in words, and the player |
| AI programs | `list_motion_studies`, `set_motion_study`, `run_motion_study` |

**Known differences:** joints have no friction. The load on the teeth of gears is not in the loads of joints. Hinges that hold the same part twice share its load in no certain way. Motors reach their speed within 0.05 seconds. Constraints that a study releases bring the parts back after *Keep Position*. The tablet has neither Free Mode nor motion studies yet. Android has no motion studies, because Chrono is not built for it.

**Tests:** time of a pendulum, a spring with a weight, free fall, a four-bar linkage, the load in a joint of a hanging bar, and *Stop* gives back the exact places.

## 2. More studies

**Now:** stress, vibration, buckling, heat, flow, warping, impact and cooling. A stress study can already let the material yield and show what stays after the load, and parts can touch with friction. Lighter Shapes works in the window.

**What is added**
- **Fatigue** as a kind of study: S-N points of the material where they were measured, else an estimate from the tensile strength; Goodman, Gerber or Soderberg; Miner's rule; rainflow counting after ASTM E1049 for a load history.
- **Permanent bending** and **Contact and bolts** as entries of *New Study*. Both are stress studies with the settings already made.
- **Bolt preload** as a load.
- **Refine:** solves again with smaller elements until the highest stress settles, and says when it is a sharp corner that never will.
- **Study Guide:** a dock with what is done, what comes next, and the answer in words.
- **AI programs:** `list_studies`, `set_study`, `solve_study`, `refine_study`, `make_lighter_shape`. *Lighter Shapes* also saves an STL file.

**Bolt preload without `*PRE-TENSION SECTION`:** a trial with CalculiX 2.24 gave 138 N in place of 1,000 N with that card on a cut through a free mesh. The deck instead ties the two sides of the cut by equations with one reference node, and the force on that node is exact: 1,000 N, also after the bolt is locked and the outside load comes.

**Module:** `core/simulation/fatigue.*`, `rainflow.*`, `refine.*`, `preload` in the deck, and the answers in words; in `ui/desktop/src` `study_choices.*`, `fatigue_fields.*`, `study_guide.*`, `simulation_guide.cpp`, `simulation_refine.cpp`, `simulation_solve.cpp`, `assistant_studies.*`.

**UI placement**

| Where | What |
| --- | --- |
| Tab *Simulate*, New Study | *Fatigue*, *Permanent bending*, *Contact and bolts* |
| Panel Loads | Bolt Preload |
| Panel Mesh | Refine |
| Panel Results | Study Guide, which opens the dock at the right |
| Lighter Shapes window | Save as STL |

**Known differences:** measured S-N points exist for three alloys only, all other materials use the estimate and say so. The estimate has no factor for the size of the part.

**Tests:** cantilever, plate with a hole, notched bar, a bolted joint, the example of ASTM E1049.

## 3. AI chat

**Now:** `McpServer` has the tools, `AssistantJob` joins an AI program's work into one undo step, and there are Stop, Continue and allowed folders. `llm_client` sends single questions, without tools and without streaming, and nothing uses it.

**What is added**
- `services/ai`: `ChatClient` with streaming and tool calls for Anthropic, OpenAI and Gemini, and for Ollama and llama.cpp on the computer. `ChatSession` runs the loop between model and tools, and doesn't know Qt widgets.
- The chat calls `McpServer::HandleJsonRpc` in the same process. It is the same set of tools, with the same limits, so there is no second one to keep in step.
- Keys are kept in the password store of the system. If there is none, they are kept until SPARK3D closes and never written.

**UI placement:** dock *AI Chat* on the right, from the Manage tab, beside AI Assistant. Shows tool calls as single lines, Stop, and Undo Job. Ctrl+F finds it by words such as "claude", "ollama" and "prompt".

**Files:** `chat_types`, `chat_formats`, `chat_client`, `chat_session` and one file per provider in `services/ai`; `assistant_tools` (the tools, shared by AI Assistant and AI Chat), `chat_controller`, `chat_panel`, `chat_settings` and `chat_text` in `ui/desktop`.

**Known differences:** the conversation is not kept when SPARK3D closes. The tablet has no panel yet.

**Tests:** answers of every provider cut at any place; a provider that replays an answer; features appear; one undo takes them away; Stop; the key is in no file.

## 4. Add-ons that come with SPARK3D

**Now:** the Addons tab with add-ons as scripts or as programs, and two samples.

**What is added:** *Cabinet & Kitchen Builder*, *Gridfinity*, *Brick Builder*, *Fans*, *Steel Connections*, off until switched on. *New Add-On* writes a folder to start from, and *Reload* reads it again. *Send to 3D Printing* knew PrusaSlicer, OrcaSlicer, Bambu Studio and Cura already, and now also finds them in Flatpak on Linux.

**Module:** `core/trade` makes the parts. It is beside `core/generators` and not inside it, because it needs `core/document`, and `core/generators` must not. An entry `builder` in `addon.json` names a builder of SPARK3D itself, so that it gets the same panel, preview, undo step and tools for AI programs. Only add-ons that come with SPARK3D may use it.

**Tried first:** whether Open CASCADE makes these shapes from ordinary features. Tapers of 45 degrees, blades as lofts in a circular pattern, bolted end plates and a kitchen without overlaps all work.

**UI placement:** Addons tab, one panel per add-on: *Cabinet*, *Kitchen*; *Bin*, *Baseplate*; *Brick*, *Brick Model*; *Fan Guard*, *Fan Opening*, *Fan Wheel*; *Base Plate*, *End Plates*, *Fin Plate*. The Add-On Manager lists them first. The browser shows ordinary features in a part and ordinary occurrences in an assembly. No keys of their own; Customize can give them some.

**Known differences:** a size changes by running the command again or editing the features, not in a form of the finished cabinet. Placed parts are grounded and have no joints. AI programs use the builders in parts only. Welds stay the existing symbols, and gussets the existing command *Gusset*.

**Tests:** every solid passes `BRepCheck_Analyzer`, the number of parts, no overlaps, and the same again after a size changed and changed back.

## 5. Updates

**Now:** nothing looks for a new version.

**What is added**
- `services/updates`: reads the releases of GitHub, compares versions, downloads, and checks SHA-256 and an Ed25519 signature in the format of minisign before anything is opened. The public key is part of the program. The signature names its version, so that an old one cannot pass as new.
- `SPARK3D_RELEASE`, a CMake variable: a review version did not know its own number before.
- Once a day at most, can be turned off, and sends nothing about the user or the computer.
- Windows: *Install and Restart*. Linux: gives the checked package to `apt-get` through `pkexec`. Android: nothing.
- `scripts/sign_release.py` writes `SHA256SUMS` and `SHA256SUMS.minisig` for a release. The private key stays on the computer that makes releases.

Drafts on GitHub cannot be seen without signing in, so only published releases are offered.

**UI placement:** *Check for Updates* in the File menu, beside *Crash Reports*, and in the search for commands, because the ribbon has no Help tab. A button in the status bar when there is a new version. Application Options, General: check by itself, and Stable or Review.

**Known differences:** until the owner has made a signing key, SPARK3D only shows the page of a new version.

**Tests:** order of versions, a wrong sum, a wrong signature, an answer without the package, and no network.

## Order of the branches

Each branch contains the ones before it: `claude/gap-plan`, `claude/crash-recovery`, `claude/part-parameters`, `claude/motion`, `claude/more-studies`, `claude/ai-chat`, `claude/trade-addons`, `claude/updates`, `claude/inventcraft-trials`. The last one holds the corrections of the trials.

## What the trials showed

Everything was tried in the running program on Linux, in the order 7, 6, 1, 2, 3, 4, 5, in the light and the dark theme.

| Item | Tried | Corrected on the way |
| --- | --- | --- |
| 7 Crash recovery | Program killed with a part and an assembly open, both restored with their studies | Restored documents open on the right ribbon tab |
| 6 Parameters across the assembly | A height that follows the length of another part, saved and opened again | *Parameters* had no shortcut in assemblies |
| 1 Motion | Motor, spring, force, grapher, Keep Position, Free Mode | *Keep Position* did nothing. Loose parts that tumbled fast broke the study off |
| 2 Studies | Fatigue, bending for good, Refine, Lighter Shapes | Long lines in the Study Guide were cut off |
| 3 AI chat | A plate with a post, Undo All of This, Stop, with a stand-in for a local model | Colors did not follow the theme. The chat was squeezed beside other panels |
| 4 Add-ons | All five sets, New Add-On, Reload; a kitchen of 30 different parts in 69 places | Bins bulged at two corners. Kitchen parts had no color and no number |
| 5 Updates | Stable and Review, download, a changed file, a signature of another version, with a stand-in for GitHub | Nothing |

Not tried: installing on Windows, a cloud model with a real key, a printer program from Flatpak, bolted joints by hand (tests cover them), and dragging parts in Free Mode with a real mouse.

## SPARK3D and InventCraft now

| | InventCraft | SPARK3D before | SPARK3D now |
| --- | --- | --- | --- |
| **1 Motion** | Studies with gravity, motors, springs and dampers; speeds and forces | Drive and a player, no forces | The same, with Project Chrono, and the load in every joint, forces on faces, a table, a video, and tools for AI programs |
| **Free Mode** | One button, grab parts with the mouse | None | The same, with collisions, any direction of gravity, Keep Position and Put Everything Back |
| **2 Studies** | Fatigue, staying bent, bolts and contact, lighter shapes, answers in words | Yielding and contact only as settings, no fatigue | All of them as entries of New Study, load histories (ASTM E1049), bolt preload, Refine, Study Guide |
| **3 AI chat** | Claude with a key of one's own | Only from outside, through MCP | Claude, OpenAI, Gemini and services like them, and local models through Ollama or llama.cpp |
| **4 Add-ons** | Cabinet, Gridfinity, bricks, fans, steel, slicers | Two samples | The five sets, switched on in the Add-On Manager, New Add-On and Reload; four slicers, also from Flatpak |
| **5 Updates** | Updates itself | None | Windows installs and restarts, Linux gives the package to the system. Every download is checked for its signature. It works once the release key is made |
| **6 In the assembly** | Ctrl+P lists the parameters of all parts, formulas across parts | Edit in Place, Adapt Size, Local Update | The same page *Parts*, formulas across parts, and circles are refused |
| **7 Recovery** | A copy every minute, offered after a crash | A copy every five minutes | Every minute, with pictures, Restore, Save As and Discard, and crash reports that stay on the computer |

**What is still missing:** joints in a motion study have no friction, which InventCraft has. The tablet and phone versions of SPARK3D have no motion studies, Free Mode or AI Chat yet. A cabinet changes by its features or by running the command again, not in a form of its own. The AI chat forgets its conversation when SPARK3D closes.
