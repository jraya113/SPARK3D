# Spark Designer user manual {#start}

Spark Designer is a 3D design program. You model parts and sheet metal, put them together in assemblies, draw them on paper, test them in simulations, and make pictures and videos of them. It also has tools for circuit boards, drones, airplanes and model rockets.

This manual is for Spark Designer 2027.1.1. See [what is new](#whats-new) in this version.

New here? Start with [your first part](#first-part). To see what else there is, go to [Find the right tab](#tabs).

Lengths are in millimeters and angles in degrees, unless a field shows another unit. A document can also use [inches](#unitsButton).

**Find help while you work:** rest the mouse on an icon to see what it does, then click **Open in the manual** for more. In Tablet mode, press and hold an icon. **F1** opens this manual, at the command whose description is showing. Click the microphone in a description to [ask a question](#askManual).

## Getting started

### Install and start the program {#start-program}

See [what your computer needs](#computer) first.

Spark Designer was called SPARK3D before. Its setup replaces an installed SPARK3D, and your files, settings and vaults stay as they are. If you pinned SPARK3D to the taskbar, pin Spark Designer instead.

**On Windows 10 or 11:**

1. Open the file that ends in `-setup.exe`. If Windows shows "Windows protected your PC", choose **More info** and then **Run anyway**. This appears because the program is not signed.
2. Follow the steps. If the free Visual C++ runtime from Microsoft is missing, choose **Yes** to download and install it.
3. Start Spark Designer from the Start menu. A double-click on a Spark Designer file, such as `bracket.SPARK`, opens it too.

A newer version replaces the installed one, and your files and settings stay. To remove Spark Designer, open **Settings > Apps > Installed apps** in Windows.

You can also use Spark Designer without installing it: unpack the whole zip file into a folder and open `SparkDesigner.exe` there. If Windows says that `VCRUNTIME140.dll` or `MSVCP140.dll` is missing, install the [Microsoft Visual C++ Redistributable](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist) for X64.

**On Linux:** it needs Ubuntu 24.04 or a system at least as new. Open a terminal in the folder of the file that you downloaded, run the line for your system, then start Spark Designer from the menu.

- **Ubuntu, Debian and Linux Mint:** `sudo apt install ./` and the name of the `.deb` file. You can also open that file with the software center.
- **Fedora, Red Hat 10 and its relatives:** `sudo dnf install --nogpgcheck ./` and the name of the `.rpm` file.
- **openSUSE:** `sudo zypper install --allow-unsigned-rpm ./` and the name of the `.rpm` file.
- **Arch Linux and Manjaro:** `sudo pacman -U ./` and the name of the `.pkg.tar.zst` file.
- **Others:** the `.AppImage` file runs without installing. Allow it to run as a program in its properties, then open it. The first time, it asks whether it should be in the menu and open its files with a double-click. Keep the file in one place after that, for example in a folder `Applications` of your own. If you delete it, the entry in the menu disappears too. If it doesn't start, unpack the `.tar.gz` file and start `bin/SparkDesigner`.

**On an Android tablet or phone:** open the `.apk` file and allow the installation. It needs 64-bit Android 9 or newer. If Android refuses because an older version is installed, remove that one first. This also deletes the files that are kept inside the app, so save them elsewhere before. Tablets get [Tablet mode](#tablet), and phones get [a viewer](#phone).

**On other systems:** there is no app for Mac, iPhone or iPad.

[CalculiX](#calculix), which solves most simulations, comes with Spark Designer on Windows and Linux. Only the simulation of flows needs a program that you install yourself, [OpenFOAM](#newStudyButton).

Spark Designer opens with the [Home page](#home). Click **Part** to start. To practice, add a block with **Box** in the **3D Model** tab.

### What your computer needs {#computer}

The versions of Windows, Ubuntu and OpenGL in this table are fixed by how Spark Designer is made. Everything else in it is an estimate, and was not tested on different computers.

| | Minimum | Recommended | Large assemblies, simulations, realistic pictures |
| --- | --- | --- | --- |
| System, 64-bit | Windows 10 or Ubuntu 24.04 | Windows 11 | Windows 11 |
| Processor | 4 cores | 8 cores, a recent Core i7 or Ryzen 7 | 12 to 16 fast cores |
| Memory | 8 GB | 32 GB | 64 GB |
| Graphics | Built into the processor, with OpenGL 3.2 | Separate card with 6 to 8 GB | Separate card with 8 to 12 GB |
| Storage | SSD with 10 GB free | SSD with 512 GB | NVMe SSD with 1 TB |

The processor and the memory matter most. [Realistic pictures](#render) and [simulations](#simulate) are calculated on the processor, not on the graphics card.

**Measured numbers.** These were measured on one computer with Windows 11, a Ryzen 9 6900HX processor (8 cores), 32 GB of memory and the graphics of the processor. Spark Designer itself starts in about 1.6 seconds there, or 4 seconds the first time, and takes about 415 MB of memory.

| Assembly | Time to open | Most memory | Pictures per second while the view turns |
| --- | --- | --- | --- |
| 10 parts | 0.3 s | 465 MB | 169 to 185 |
| 100 parts | 1 s | 579 MB | 127 to 143 |
| 1,000 parts | 3.5 s | 1.4 GB | 42 to 49 |

| Calculation | Time | Most memory |
| --- | --- | --- |
| Stress study with 8,455 elements | 3 s | 253 MB, and Spark Designer itself |
| Stress study with 24,032 elements | 14 s | 788 MB, and Spark Designer itself |
| Realistic picture of 10 parts, 1920 × 1080, 128 passes | 43 s | 2.2 GB |

The assemblies were simple: plain housings, many of them alike, all fixed in place and without joints. Real assemblies take longer, above all when every part is different. Except for the start, a test program with the same window and libraries did the measuring, and the files had been opened before. Computers with a separate graphics card or less memory were not measured.

### Make your first part {#first-part}

This makes a plate of 60 × 40 × 15 mm with two holes and one rounded corner.

1. Press **Ctrl+N**, keep **Metric (millimeters)** and click **OK**. A new, empty part opens.
2. In the **3D Model** tab, click **Start 2D Sketch**. The planes appear. Click **XY Plane** in the 3D view, or under **Origin** in the model browser.
3. Click **Rectangle**, then click the center point, where the red and green lines meet.
4. Move the pointer up and to the right. Type 60, press **Tab**, type 40 and press **Enter**. Press **Esc** to put the tool away, and **Home** to see the whole sketch.
5. Click **Circle**. Click a place inside the rectangle, move the pointer a little, type 12 and press **Enter**. Press **Esc**.
6. Click **Finish Sketch**.
7. Click **Extrude**. Click the plate beside the circle in the 3D view. Set **Distance A** to 15, or drag the arrow on the plate, and click **OK**. The circle becomes a hole.
8. Click an upright edge at a corner of the plate, then **Fillet**. Set **Radius** to 5 and click **OK**.
9. Click **Hole**, then click the top face where the small hole goes, clear of the first one. Set **Diameter** to 6 and **Termination** to **Through All**, and click **OK**.
10. Press **Ctrl+S**, choose a folder and a name, and save.

If a step goes wrong, press **Ctrl+Z**. To change a size later, double-click **Extrusion1**, **Fillet1** or **Hole1** in the model browser at the left.

![The finished plate with a large hole, a small hole and one rounded corner. The model browser at the left lists Extrusion1, Fillet1 and Hole1.](images/finished-part.png)

### What is new in this version {#whats-new}

These came with 2027.1.1, after v0.8.0-review.15. [Versions](#updates) are now numbered by year, month and build:

- **Update all devices together:** older versions can't read everything that this version saves. Spark Designer, Spark Vault and a vault server must have the same version.
- **New name:** SPARK3D is now called Spark Designer. Your files, settings and vaults stay as they are.
- **Annotations instead of a drawing:** [views](#newAnnotationViewButton) that keep their annotations, a [hole callout](#holeCalloutButton), a [web page](#modelWebPageButton) of the model for everyone, an [inspection list](#inspectionListButton), and [Open Faces](#checkControlButton), which finds what has no size yet.
- **Imported parts:** [Find Features](#findFeaturesButton) makes patterns, shells and threads of them, and ties sizes that belong together.
- **Buildings:** [New Building](#newBuildingButton) starts one in a document of its own, and **File > Open** opens IFC files.
- **Blueprint:** a [third theme](#blueprintThemeButton) in the blue of old blueprints.
- **Fasteners:** the [Content Center](#fastenerButton) puts the same screws, washers or nuts into many holes at once. It also has motors, servos, batteries and other parts for models.
- **Cut Parts:** it also takes [rods, tubes and other parts](#cutPartsButton) as tools.
- **Vehicles:** a [Vehicle](#vehicleButton) calculator, and a [Track](#trackButton) made of links.
- **Aircraft and rockets:** propellers with a pitch and blades, the [stall speed and the center of gravity](#analyzeAircraftButton), [two parachutes](#rocketLoadButton), and [rail buttons](#railButtonsButton).
- **Electronics:** [libraries of SparkFun and Espressif](#kicadLibrariesButton) in KiCad, and an [editor for PLC programs](#newPlcButton).
- **Holes stay in place:** a hole or sketch on a face stays there when the size of the part changes.

New in the version before: [AI Chat](#chatButton), the [Motion tab](#motion), [solid welds](#weldButton), and [KiCad](#kicadButton).

## The window {#window}

![The desktop window with a block: ribbon at the top, model browser at the left, 3D view in the center, and the view cube with the navigation buttons at the right.](images/desktop-window.png)

| Area | What it is for |
| --- | --- |
| Quick access bar (top) | New, Open, Save, Undo, Redo, Home View, the selection filter, [Select More](#selectMoreButton), the material and the appearance |
| Document name (top center) | The document you are working on. A `*` after the name means unsaved changes |
| Search commands (top right) | Type part of a command’s name and press **Enter** to run the first match |
| Top right corner | The manual, **About Spark Designer**, and the button that switches between Desktop and Tablet mode |
| File | New, Open, Save, Export and Parameters |
| Ribbon | All commands, grouped in [tabs](#tabs). In a narrow window, some groups fold into one button |
| [Model browser](#browser) (left) | The bodies, the origin planes and the history of features. For a drawing, the sheets and their views. Right-click a row for what you can do with it |
| 3D view (center) | Your model, with the view cube and the navigation buttons at the right |
| Tabs below the 3D view | [Home](#home) starts new documents and shows recent files. Every [open document](#documentTab) has a tab of its own |
| Status bar (bottom) | What the last command did, or why it was refused, and the [unit](#unitsButton) at the right |

### Home page {#home}

While Spark Designer starts, a picture shows its version. Click anywhere to close it early.

Spark Designer starts with the Home page. Click **Home** at the bottom left to come back to it.

![The Home page with buttons for a new part, sheet metal part, assembly, drawing and presentation, and the recent files below.](images/home-page.png)

- **New** starts a part, a sheet metal part, an assembly, a building, a drawing or a presentation.
- **Recent** shows the files you used last, each with a picture. Double-click one to open it. Type a part of its name in **Search recent files**, or show only one kind of file.

To start with an empty part instead, clear **Start with the Home page** in the [Application Options](#optionsButton).

### Find the right tab {#tabs}

The ribbon only has the tabs that fit what is open:

- A part has **Sheet Metal**, an assembly has **Assemble**, and a [presentation](#presentation) has **Presentation**.
- **Sketch** is there while you draw a sketch.
- A drawing with a [file of its own](#drawingBrowser) has the tabs for drawings.
- Simulate, Electronics, Aircraft, Rocket, Drawing and Render open from [Environments](#environments). **Finish** at their right end closes them again.

| Tab | Use it to |
| --- | --- |
| [3D Model](#modeling) | Make solids, surfaces and freeform shapes, and change them |
| [Sketch](#sketching) | Draw the flat outlines that solids are made from |
| [Sheet Metal](#sheet-metal) | Fold and unfold sheets, and get the flat pattern |
| [Assemble](#assemblies) | Put saved parts together, connect them and move them |
| [Design](#design) | Add frames, pipes, gears, shafts, springs, bolted joints and molds |
| [Inspect](#checks) | Measure, and check walls, draft and surfaces |
| [Annotate](#annotate) | Write sizes, tolerances and weld symbols on the model |
| [Tools](#tools) | Set your preferences, keys, own ribbon panel and right-click menus |
| [Manage](#manage) | Set parameters, materials and versions, write rules and scripts, and work by voice or with an AI program |
| [View](#view-tab) | Change how the model and the window look |
| [Environments](#environments) | Open Simulate, Electronics, Aircraft, Rocket, Drawing and Render |
| [Simulate](#simulate) | Calculate stress, vibration, heat and flow |
| [Electronics](#electronics) | Open circuit boards from KiCad and simulate them |
| [Aircraft](#aircraft) | Design drones and airplanes and fly them |
| [Rocket](#rockets) | Design a model rocket and calculate its flight |
| [Drawing](#drawings) | Make drawings on paper, with sizes and parts lists. While a sheet is shown, it is called **Place Views** |
| [Render](#render) | Make photorealistic pictures |
| [Presentation](#presentation) | Make exploded views, assembly instructions and videos |
| [Addons](#addons) | Use commands that you or other people added to Spark Designer |
| [Spark Vault](#pdm) | Keep every version of your models in a vault, alone or with a team |

The **File** button opens, saves, imports and exports. See [Files](#files).

### Move around the model {#navigate}

| To do this | Do this |
| --- | --- |
| Turn the view | Hold **Shift** and drag with the middle mouse button |
| Pan | Drag with the middle mouse button |
| Move a part of an assembly | [Drag it](#drag-parts) with the left mouse button |
| Zoom | Turn the mouse wheel. The view zooms at the pointer |
| See everything | Press **Home**, or double-click the middle mouse button |
| Go to the home view | Press **F6**, or click the house next to the view cube |
| Go back to the previous view | Press **F5** |
| Look straight at a face | Select a flat face and press **Page Up**, or click a side of the view cube |
| Look from an edge or a corner | Click it on the [view cube](#viewCube) |
| Pan, zoom or turn with the left button | Hold **F2**, **F3** or **F4** while you drag |

The buttons under the view cube do the same with the left mouse button. Press **Esc** to put them away.

### Select {#select}

- **One item:** point at a face, an edge, a corner point or a sketch until it is outlined, then click it. Planes and axes are clicked the same way.
- **Several items:** hold **Ctrl** or **Shift** and click. Click a selected item again to remove it.
- **Everything in a window:** press the left button beside the model and drag. Drag to the right to select what lies completely inside the window. Drag to the left to select everything the window touches.
- **Something that lies behind:** use [Select Other](#selectOtherButton).
- **What belongs together:** use [Select More](#selectMoreButton).
- **A whole body:** click it in the model browser, or set the selection filter to **Bodies**.
- **Nothing:** press **Esc**, or click an empty part of the 3D view.

A small toolbar with fitting commands appears next to the selection. Double-click a face to edit the feature that made it, or a sketch to edit the sketch. In an assembly, double-click a part to open it.

Double-click an edge of a part to select all edges that go on from it without a corner. Double-click it again to select the whole border of the face, and once more for the border of the face on the other side. **Shift** with the double-click selects the border at once.

#### Selection filter {#selectionFilter icon=select}

Chooses what a click or a window in the 3D view selects, such as only edges, corner points, sketches or whole bodies.

- **Everything** takes the smallest item under the pointer: a corner point, then an edge, a sketch, a face.
- **Features** selects all faces of a feature at once and marks it in the model browser. **Delete** then deletes the feature.

An open command panel uses its own filter, for what it asks for.

#### Select Other {#selectOtherButton select.other icon=select-other}

Lists everything that lies under the pointer, from front to back, also what is hidden behind the model.

1. Keep the pointer still over the model for a second and click the button that appears beside it. Or right-click and choose **Select Other**.
2. Move along the list. The 3D view outlines each item.
3. Click the one you want.

#### Select More {#selectMoreButton select.more icon=select-more}

Selects what belongs with the selected items, such as all edges that go on from an edge without a corner.

Select an item and click the button at the top of the window, or right-click and choose **Select More**. It also works while a command panel asks for several items.

| Selected | What can be added |
| --- | --- |
| Faces | Tangent faces, the whole pocket, hole or boss, the neighbors, faces of the same size, all faces of the feature |
| Several faces of a body | The region around the face selected last, up to the other ones |
| Edges | Tangent edges, the loop on either side, edges of the same size |
| Bodies | Bodies of the same shape or volume |
| Parts of an assembly | Every place of the same part, and the parts that constraints or joints hold to it |

Round faces and edges have the same size when their radius is the same. A hole and a pin of the same radius are kept apart.

#### Select Bodies {#select.bodies icon=select-body}

Selects bodies, or the parts of an assembly, by their size, position or relationship.

1. Click **Select More** at the top of the window and choose **By Size, Position or Relationship**.
2. Choose the rule in **Select**. **By size** uses the longest side of each body. The other rules start from a body that you click. A distance of 0 finds the bodies that touch it.
3. The panel says how many bodies fit. Click **OK** to select them.

### Use a command panel {#panel}

Most modeling commands open a panel over the 3D view and show a preview of the result.

1. If the panel asks for a face, edge or body, click it in the 3D view. An item that was selected before is already filled in.
2. Set the values. Drag an arrow on the model, type in the box beside the arrow, or type in the panel. The first click into a number field selects the whole value, so just type the new one. Click again to change a single digit. A number field also takes a formula, such as `width / 2`.
3. Choose the options by their icons. Point at an icon to read what it does.
4. Click **OK** or press **Enter**. Click **+** instead to apply and start the same command again with the same settings. **Cancel** or **Esc** closes the panel without a change.

![The Extrude panel over the 3D view, with a preset list, the profile, icons for direction, extents and result, and fields for distance and taper. The preview shows the plate, with an arrow and a number box on it.](images/extrude-panel.png)

In the preview, what a command adds to a body is green, what it takes away is red, and what it keeps of an overlap is blue. A new body is yellow.

The status bar and a note at the pointer say what to click next. When nothing is missing, digits that you type go to the box beside the arrow, **Tab** moves to the next arrow, and **Enter** finishes.

Click the right mouse button while a panel is open for **OK**, **Cancel**, **Apply and New** and the options of the command.

Settings that you use often can be kept as a preset. Set the values, click the disk at the top of the panel and type a name. Choose the name from the list the next time. **Last Used** brings back the values from the last time. A preset does not keep what you clicked, nor the result.

**Move the panel out of the way:** drag it by its title.

- Let go at the left or right edge of the 3D view to dock it there. A frame shows where it goes. Drag the edge of the column to make it wider.
- Drag it out of the Spark Designer window, for example to another monitor, and it becomes a window of its own.
- The button with three dots in the title has the same choices: **Over the 3D View**, **Dock on the Left**, **Dock on the Right** and **Separate Window**. Use it when Spark Designer fills the whole screen and you have only one.

The next panels open in the same place, also after a restart. If the other monitor is gone, they open in front of the Spark Designer window.

In Tablet mode, the rows are larger and a number pad is at the bottom of the panel. Tap a value, then its digits.

You can turn and zoom the view while a panel is open. Drag the panel by its title if it is in the way. If the feature cannot be made, the panel stays open and the reason appears at the bottom of the 3D view.

### Use the marking menu {#marking-menu}

Click the right mouse button in the 3D view and choose a command. The commands depend on what is selected, and the menu also repeats the last command. Once you know where a command is, hold the right button, drag toward it and let go. [Customize](#customizeButton) puts other commands in the ring.

![The marking menu over a selected face, with Extrude, Offset Face, Sketch on Face, Shell, Hole Wizard, Delete/Heal, Undo and Fit All in a ring.](images/marking-menu.png)

### Quick access and search

#### Undo {#undoButton edit.undo icon=undo}

Takes back the last change to the model.

Spark Designer keeps the last 100 steps of each document until you close it. While a sketch is open, it takes back the last change to the sketch.

After **Finish Sketch**, Undo goes on edit by edit: it takes back the last dimension, line or other change of the sketch, and the solid follows. The status bar says what was taken back. Up to 50 edits of a sketch are kept like this. In a large model that takes long to rebuild there are fewer, and earlier edits go back in one step.

#### Redo {#redoButton edit.redo icon=redo}

Brings back the change that Undo took away.

It works until you make a new change.

#### Local Update {#localUpdateButton doc.local_update icon=local-update}

Takes over parts that were saved after this document read them.

The lightning bolt lights up when a file that the document uses has changed, no matter if you saved it in another tab or someone else did with another program. It also lights up for changes in another tab that are not saved yet. Point at the bolt to see which parts changed. Nothing changes in your document until you click it or press **Ctrl+U**.

The tabs of other open documents turn amber when their parts have changed. Click the tab, then the bolt.

#### Search commands {#commandSearch edit.find_command tablet.search icon=search}

Finds a command and runs it.

Press **Ctrl+F** or click the field, and type what you are looking for. Part of the name is enough, and small slips such as "filet" are fine. Other common words work too: "round" finds Fillet, "bevel" finds Chamfer and "hollow" finds Shell.

The list shows the tab and the keys of each command. **Enter** runs the marked one, the up and down arrow keys mark another, and **Esc** ends the search. Commands that cannot be used right now are gray and say why. In Tablet mode, tap **Search**.

#### Sizes of the selection {#liveReadout icon=measure}

Shows the sizes of what is selected, in the status bar at the bottom. A click copies them.

No command is needed. The sizes are in the units of the document:

| Selected | Shown |
| --- | --- |
| An edge | Length, and radius and diameter of a circle or an arc |
| A face | Area, and radius and diameter of a cylinder or a ball |
| A corner | X, Y and Z |
| Two of them | Shortest distance, the angle between flat faces or straight edges, and the distance between two centers |
| Three or more edges, or faces | Total length or total area |

It is hidden while a command or a sketch is open. [Measure](#measureButton) shows more, and also measures whole bodies.

#### Desktop and Tablet {#tabletModeButton ui.toggle_mode icon=desktop-tablet}

Switches between the desktop layout and the touch layout. Your model and the view stay the same.

See [Tablet mode](#tablet).

#### Manual {#helpButton help.manual icon=help}

Opens this manual in its own window. It is part of the program and needs no internet connection.

When the description of an icon is showing, the shortcut opens the manual at that command.

#### About Spark Designer {#aboutButton help.about icon=about}

Shows the version and date of Spark Designer, its license, and the open source software in it.

Each entry has a link to the website of the project and to the text of its license. In Tablet mode, open the **File** menu and tap **About Spark Designer**.

## Learn by example {#examples}

Five examples show every step from an empty document to the finished drawing. Each step names what to click under **Where** and what to type or choose under **Enter**. Sizes are in millimeters unless another unit is given. The letters in brackets after a command are its keys: type them instead of clicking.

The examples use Desktop mode. Each one has videos, too. A video opens on the internet once it is there. Until then, Spark Designer asks once for the folder with the videos. The page that opens can play a video more slowly, or stop after each step until you click.

### Steel from the library {#example-steel}

The Content Center makes standard parts, such as steel sections in any length, bolts, screws, washers and nuts.

#### Content Center - steel beam {#example-001 icon=fastener}

How to place a structural steel beam from the library of standard parts in Spark Designer.

1. Place a steel beam from the Content Center. Start in an assembly. **Where:** Assemble tab.
2. Open the library of standard parts. **Where:** Assemble > Content Center.
3. Choose the kind of part: structural steel. **Where:** Category. **Enter:** Structural steel.
4. Choose the section. HEA is a European wide flange beam. **Where:** Type. **Enter:** HEA beam, EN 10365.
5. Choose the size. **Where:** Size. **Enter:** HEA 200.
6. Type the length of the beam and press Tab. **Where:** Length. **Enter:** 2000 mm.
7. The beam is larger than the view. Fit the view to see all of it. **Where:** Zoom All {key:view.fit_all}, at the right edge.
8. Add the beam to the assembly. It appears in the model browser. **Where:** OK.

![Content Center - steel beam: the panel of step 6](images/example-001-panel.png)

![Content Center - steel beam](images/example-001.png)

[Watch the video: Content Center - steel beam (0:29)](watch/SPK-D-001)

### Flange coupling {#example-coupling}

Two flanges, two shafts with keys and four M10 bolts. The bore is 25 mm, and the bolts sit on a circle of 85 mm.

#### Sketch and extrude - shaft key {#example-002 icon=extrude}

How to sketch a rectangle with exact sizes and extrude it into a solid in Spark Designer.

1. Model a shaft key, 8 x 7 x 36 mm. Start with a sketch. **Where:** 3D Model > Start 2D Sketch {key:sketch.on_face}.
2. Click the plane to draw on. **Where:** YZ Plane, in the view.
3. Choose a rectangle that is drawn from its center. **Where:** Sketch > Rectangle > Two Point Center Rectangle.
4. Click the center, then type the width, press Tab, type the height and press Enter. **Where:** Origin, in the view. **Enter:** 8  Tab  7  Enter.
5. The status bar says Fully constrained: every size is set. Close the sketch. **Where:** Finish Sketch {key:sketch.finish}.
6. Pull the rectangle into a solid. Type the length and click OK. **Where:** 3D Model > Extrude {key:model.extrude}. **Enter:** Distance A: 36 mm.
7. Fit the view. The key is finished. **Where:** Zoom All {key:view.fit_all}, at the right edge.

![Sketch and extrude - shaft key](images/example-002.png)

[Watch the video: Sketch and extrude - shaft key (0:34)](watch/SPK-D-002)

#### Chamfer and cut - shaft with a keyway {#example-003 icon=chamfer}

How to model a shaft with beveled ends and a keyway in Spark Designer.

1. Model a shaft with a keyway. Start a sketch and click the YZ plane. **Where:** 3D Model > Start 2D Sketch {key:sketch.on_face}. **Enter:** YZ Plane.
2. Draw a circle. Click the origin, type the diameter and press Enter. **Where:** Sketch > Circle {key:sketch.circle}. **Enter:** 25  Enter.
3. Pull the circle into a round bar. Type the length and click OK. **Where:** 3D Model > Extrude {key:model.extrude}. **Enter:** Distance A: 100 mm.
4. Bevel both ends. Click the round edge at each end, then type the size. **Where:** 3D Model > Chamfer {key:model.chamfer}. **Enter:** Distance: 1 mm.
5. Sketch the keyway on the same plane, at the end of the shaft. **Where:** 3D Model > Start 2D Sketch {key:sketch.on_face}. **Enter:** YZ Plane.
6. Type where the center goes: 0 across and 11 up. Then type the width and the height. **Where:** Sketch > Rectangle > Two Point Center Rectangle. **Enter:** 0  Tab  11  Enter,  8  Tab  5  Enter.
7. Extrude the rectangle, choose Cut, and point the arrow into the shaft. Red shows what is removed. **Where:** 3D Model > Extrude {key:model.extrude} > Result: Cut. **Enter:** Distance A: 40 mm.

![Chamfer and cut - shaft with a keyway](images/example-003.png)

[Watch the video: Chamfer and cut - shaft with a keyway (1:07)](watch/SPK-D-003)

#### Revolve, hole and pattern - coupling flange {#example-004 icon=revolve}

How to model a coupling flange with a bolt circle, a rounded corner and a keyway in Spark Designer.

1. Model a coupling flange. Start a sketch and click the YZ plane. **Where:** 3D Model > Start 2D Sketch {key:sketch.on_face}. **Enter:** YZ Plane.
2. Draw half of the cross-section with Line. First type the start point: across, Tab, up, Enter. **Where:** Sketch > Line {key:sketch.line}. **Enter:** -3  Tab  12.5  Enter.
3. Type each line: length, Tab, angle, Enter. 0 is right, 90 is up, -90 is down. **Where:** Boxes beside the pointer. **Enter:** 7.5/90, 3/0, 40/90, 15/0, 35/-90, 25/0, 12.5/-90.
4. Click the start point to close the outline. Press Esc, then fit the view. **Where:** Zoom All {key:view.fit_all}, at the right edge.
5. Finish the sketch and spin it around the center line. Set Around to the horizontal axis. **Where:** Finish Sketch {key:sketch.finish}, 3D Model > Revolve {key:model.revolve}. **Enter:** Around: Horizontal axis of the sketch; Angle: 360 deg.
6. Add the first bolt hole. Click the flange face, then set the position, diameter and Through All. **Where:** 3D Model > Hole {key:model.hole}. **Enter:** Offset along 1: 0; Offset along 2: 42.5 mm; Diameter: 11 mm.
7. Click OK. Then repeat the hole around the center: choose Circular and tick Hole1. **Where:** 3D Model > Pattern > Circular {key:model.pattern_circ}. **Enter:** Repeat: Chosen features; Features: Hole1.
8. Choose the axis through the bore and type how many holes. Click OK. **Where:** Circular Pattern panel. **Enter:** Around: Y Axis; Count: 4; Angle: 360 deg.
9. Turn to the back: click RIGHT on the view cube, then its upper right corner. **Where:** View cube. **Enter:** RIGHT, then the corner.
10. Round the inside corner. Type the radius, then click the edge where the hub meets the flange. **Where:** 3D Model > Fillet {key:model.fillet}. **Enter:** Radius: 5 mm.
11. Sketch the keyway on the end of the hub. Type the center, then the width and height. **Where:** 3D Model > Start 2D Sketch {key:sketch.on_face}, Sketch > Rectangle > Two Point Center Rectangle. **Enter:** Center 0  Tab  7.9  Enter; Size 8  Tab  15.8  Enter.
12. Finish the sketch and cut it through the hub: Extrude, then Cut and Through All. Click OK. **Where:** Finish Sketch {key:sketch.finish}, 3D Model > Extrude {key:model.extrude}. **Enter:** Result: Cut; Extents: Through All.
13. Check the finished flange. Its volume is 195,364.364 mm3. **Where:** Inspect > Mass Properties.

![Revolve, hole and pattern - coupling flange](images/example-004.png)

[Watch the video: Revolve, hole and pattern - coupling flange (2:09)](watch/SPK-D-004)

#### Revolve with a recess - mating flange {#example-005 icon=revolve}

How to model the mating flange of a coupling, with a recess, bolt circle and keyway, in Spark Designer.

1. Model the mating flange. It has a recess instead of a raised ring. Sketch on the YZ plane. **Where:** 3D Model > Start 2D Sketch {key:sketch.on_face}. **Enter:** YZ Plane.
2. Draw half of the cross-section with Line. Type the start point, then each length and angle. **Where:** Sketch > Line {key:sketch.line}. **Enter:** Start 3 Tab 12.5, then 7.5/90, 3/180, 40/90, 15/0, 35/-90, 25/0, 12.5/-90.
3. Click the start point to close the outline. Press Esc, then fit the view. **Where:** Zoom All {key:view.fit_all}, at the right edge.
4. Finish the sketch and spin it around the horizontal axis. **Where:** Finish Sketch {key:sketch.finish}, 3D Model > Revolve {key:model.revolve}. **Enter:** Around: Horizontal axis of the sketch; Angle: 360 deg.
5. Add the first bolt hole on the flange face. Use the same position as on the first flange. **Where:** 3D Model > Hole {key:model.hole}. **Enter:** Offset along 1: 0; Offset along 2: 42.5 mm; Diameter: 11 mm; Through All.
6. Repeat the hole four times around the bore. **Where:** 3D Model > Pattern > Circular {key:model.pattern_circ}. **Enter:** Repeat: Chosen features, Hole1; Around: Y Axis; Count: 4.
7. Turn to the back: click RIGHT on the view cube, then its upper right corner. **Where:** View cube. **Enter:** RIGHT, then the corner.
8. Round the inside corner between the hub and the flange. **Where:** 3D Model > Fillet {key:model.fillet}. **Enter:** Radius: 5 mm.
9. Sketch the keyway on the end of the hub. Type the center, then the width and height. **Where:** 3D Model > Start 2D Sketch {key:sketch.on_face}, Sketch > Rectangle > Two Point Center Rectangle. **Enter:** Center 0  Tab  7.9  Enter; Size 8  Tab  15.8  Enter.
10. Finish the sketch and cut it through the hub: Extrude, then Cut and Through All. Click OK. **Where:** Finish Sketch {key:sketch.finish}, 3D Model > Extrude {key:model.extrude}. **Enter:** Result: Cut; Extents: Through All.
11. Check the finished flange. Its volume is 190,938.588 mm3. **Where:** Inspect > Mass Properties.

![Revolve with a recess - mating flange](images/example-005.png)

[Watch the video: Revolve with a recess - mating flange (2:05)](watch/SPK-D-005)

#### Place and constrain - join two flanges {#example-006 icon=constrain}

How to place parts in an assembly and join them with Insert and Flush constraints in Spark Designer.

1. Place the first part: click Place, choose the file, then click in the view. Press Esc. **Where:** Assemble > Place {key:asm.place}. **Enter:** FC01\_flange\_male.SPARK.
2. Place the mating flange beside it. Press Esc, then fit the view. **Where:** Assemble > Place {key:asm.place}, Zoom All {key:view.fit_all}. **Enter:** FC02\_flange\_female.SPARK.
3. Join them with Insert. Click the ring edge on one flange, then the recess edge on the other. **Where:** Assemble > Relationships > Constrain {key:asm.align}. **Enter:** Type: Insert (bolt in a hole).
4. The + button keeps the panel open. In the browser, open each flange, then its Origin. **Where:** +, then the browser arrows.
5. Stop it from turning: set Type to Flush, then click the XY Plane of both flanges. Click OK. **Where:** Place Constraint panel, browser. **Enter:** Type: Flush (level); XY Plane, XY Plane.

![Place and constrain - join two flanges](images/example-006.png)

[Watch the video: Place and constrain - join two flanges (1:01)](watch/SPK-D-006)

#### Content Center - generate a bolt, washers and nut {#example-007 icon=fastener}

How to generate a standard bolt, washers and nut and place them in a hole in Spark Designer.

1. Generate a washer: set Category to Washers, then click the edge of a bolt hole. **Where:** Assemble > Content Center. **Enter:** Category: Washers; Type: Plain washer, ISO 7089.
2. + keeps the panel open. Generate the bolt: set Category and Type, then click the hole edge of the washer. **Where:** +, then Content Center panel. **Enter:** Category: Bolts and screws; Type: ISO 4014; Length: 50 mm.
3. Turn to the back: click RIGHT on the view cube, then its upper right corner. Add a washer there. **Where:** View cube, then Content Center panel. **Enter:** Category: Washers; Type: Plain washer, ISO 7089.
4. Generate the nut: set Category to Nuts, then click the hole edge of the washer. Click OK. **Where:** Content Center panel. **Enter:** Category: Nuts; Type: Hex nut, ISO 4032.

![Content Center - generate a bolt, washers and nut: the panel of step 2](images/example-007-panel.png)

![Content Center - generate a bolt, washers and nut](images/example-007.png)

[Watch the video: Content Center - generate a bolt, washers and nut (0:54)](watch/SPK-D-007)

#### Ground, Mate and Flush - fit a shaft in a hub {#example-008 icon=constrain}

How to hold the first part in place, center a shaft in a bore, set its depth and stop it from turning in Spark Designer.

1. Hold the first part in place: right-click it in the browser and choose Grounded. **Where:** Model browser > right-click > Grounded. **Enter:** FC01\_flange\_male.
2. Place the shaft. Before you click, right-click and turn it so that it points along the bore. **Where:** Assemble > Place {key:asm.place}, then right-click. **Enter:** FC03\_shaft.SPARK; Rotate Z 90°.
3. Center the shaft with Mate. Click the round face of the shaft, then the inside of the bore. Click +. **Where:** Assemble > Relationships > Constrain {key:asm.align}. **Enter:** Type: Mate (against each other).
4. Set the depth with Flush. In the browser, pick the YZ Plane of the shaft, then the XZ Plane of the first flange. Click +. **Where:** Constrain panel, then Model browser > part > Origin. **Enter:** Type: Flush; Distance: 1 mm.
5. Stop the shaft from turning: set Flush again and pick the XY Plane of the flange, then of the shaft. Click OK. **Where:** Constrain panel, then Model browser > part > Origin. **Enter:** Type: Flush; Distance: 0 mm.

![Ground, Mate and Flush - fit a shaft in a hub](images/example-008.png)

[Watch the video: Ground, Mate and Flush - fit a shaft in a hub (1:16)](watch/SPK-D-008)

#### Interference - find overlaps and tight gaps {#example-009 icon=interference}

How to check an assembly for overlapping parts and for gaps that are too small in Spark Designer.

1. Check that no parts overlap. With nothing selected, Spark Designer checks every part against every other. **Where:** Assemble > Inspect > Interference {key:interferenceButton}.
2. Find tight spots: type the smallest gap that you allow and click Check. Click a row to see the two parts. **Where:** Interference and Clearance panel. **Enter:** Smallest gap: 0.4 mm.

![Interference - find overlaps and tight gaps](images/example-009.png)

[Watch the video: Interference - find overlaps and tight gaps (0:31)](watch/SPK-D-009)

#### Drawing - views and dimensions of a shaft {#example-010 icon=base-views}

How to make a part drawing in Spark Designer by hand: a base view, a projected view, dimensions, a note and a PDF.

1. Start a drawing: on the Home tab, click Drawing. Keep the A3 metric sheet and click Create. **Where:** Home > Drawing > Create. **Enter:** Sheet: A3 landscape, millimeters.
2. Click Base View. Choose the part in the File list. The view goes on the sheet and its scale is set for you. Click OK. **Where:** Place Views > Base View {key:baseViewsButton}. **Enter:** File: FC03\_shaft; Scale: automatic, 2:1.
3. Click Projected View, then the shaft. Move left until the end view shows, click to place it and press Esc. **Where:** Place Views > Projected View {key:projectedViewButton}.
4. Overall length: click Annotate, then Dimension. Click the two ends of the shaft, then click below it to place the size. **Where:** Annotate > Dimension {key:drawingDimensionButton}. **Enter:** Result: 100 mm.
5. Dimension stays on. Roll the wheel to zoom in. Diameter: click the outer circle once, then click where the size goes. **Where:** Dimension. **Enter:** Result: 25 mm diameter.
6. Keyway: click both sides of the slot and place the 8. Click the slot line at the right and place the 40. **Where:** Dimension. **Enter:** Results: 8 mm and 40 mm.
7. Keyway depth: click the slot bottom, then the outer circle, and place it. This size goes to the center of the circle. **Where:** Dimension. **Enter:** Result: 8.5 mm to the center.
8. Shops measure to the far side: double-click the 8.5, choose Farthest side and click OK. It becomes 21. **Where:** Double-click the dimension. **Enter:** To the circle's: Farthest side; Result: 21 mm.
9. Beveled ends: click Leader Text, click the bevel, then click where the note goes. Type the note and click OK. **Where:** Annotate > Leader Text {key:leaderTextButton}. **Enter:** Text: 2X 1 X 45°.
10. Click Save and give the drawing a name. Export PDF on the Place Views tab makes a file to send or print. **Where:** Save {key:file.save}, then Place Views > Export PDF.

![Drawing - views and dimensions of a shaft](images/example-010.png)

[Watch the video: Drawing - views and dimensions of a shaft (1:28)](watch/SPK-D-010)

#### Drawing - assembly with section, parts list and balloons {#example-011 icon=parts-list}

How to make an assembly drawing in Spark Designer by hand: a base view, a section view, parts that are not cut, a parts list and balloons.

1. In a new drawing, click Base View and choose the assembly in the File list. **Where:** Place Views > Base View {key:baseViewsButton}. **Enter:** File: FC00\_coupling.
2. Set the scale to 1:1 and turn off Hidden lines. Drag the view to the upper left corner and click OK. **Where:** Base View panel. **Enter:** Scale: 1:1; Hidden lines: off.
3. Click Section, then the view. Click above and below it for the cutting line, then click at the right. **Where:** Place Views > Section {key:drawingSectionButton}.
4. Bolts stay whole. To keep shafts and keys whole too, double-click the cut view and check them. **Where:** Double-click the section view. **Enter:** Checked parts are not cut: FC03\_shaft, FC04\_key.
5. Click Annotate, then Table > Parts List. It counts every part and goes above the title block. **Where:** Annotate > Table > Parts List {key:partsListButton}.
6. Click Balloon > Balloon. Click an edge of a part, then click where its number goes. **Where:** Annotate > Balloon > Balloon {key:balloonButton}.
7. Roll the wheel to zoom in and number the other parts. The numbers match the parts list. Press Esc. **Where:** Balloon.
8. Click Save and name the drawing. The title block takes the name. Export PDF makes a file to print. **Where:** Save {key:file.save}, then Place Views > Export PDF.

![Drawing - assembly with section, parts list and balloons](images/example-011.png)

[Watch the video: Drawing - assembly with section, parts list and balloons (1:25)](watch/SPK-D-011)

### Bearing housing {#example-housing}

A base and a cap hold a bushing. Two M10 screws with washers join them.

#### Hole, slot and mirror - bearing housing base {#example-012 icon=hole}

How to model a bearing housing base with a bore, threaded holes, mounting slots and rounded corners in Spark Designer.

1. Model a bearing housing base. Start a sketch and click the XY plane. **Where:** 3D Model > Start 2D Sketch {key:sketch.on_face}. **Enter:** XY Plane.
2. Draw the foot around the origin. Click the center, then type the width, Tab, the height, Enter. **Where:** Sketch > Rectangle > Two Point Center Rectangle. **Enter:** 160  Tab  50  Enter.
3. Finish the sketch and give the foot its thickness: click Extrude and type 15. **Where:** Finish Sketch {key:sketch.finish}, 3D Model > Extrude {key:model.extrude}. **Enter:** Distance: 15 mm.
4. Add the block on top. Click Start 2D Sketch, then the top face of the foot. **Where:** 3D Model > Start 2D Sketch {key:sketch.on_face}. **Enter:** Top face.
5. Draw a second center rectangle on the origin: 90 wide and 50 high. **Where:** Sketch > Rectangle > Two Point Center Rectangle. **Enter:** 90  Tab  50  Enter.
6. Finish the sketch and extrude it 30. Spark Designer joins it to the foot by itself. Then fit the view. **Where:** Finish Sketch {key:sketch.finish}, 3D Model > Extrude {key:model.extrude}, Zoom All {key:view.fit_all}. **Enter:** Distance: 30 mm; Result: Join.
7. Sketch the bore on the front face. Click Start 2D Sketch, then the front of the block. **Where:** 3D Model > Start 2D Sketch {key:sketch.on_face}. **Enter:** Front face.
8. Draw the circle. Type its center first: 0 across, Tab, 45 up, Enter. Then type the diameter. **Where:** Sketch > Circle {key:sketch.circle}. **Enter:** 0  Tab  45  Enter; 40  Enter.
9. Finish the sketch and cut it through: click Extrude, then Cut and Through All. Click OK. **Where:** Finish Sketch {key:sketch.finish}, 3D Model > Extrude {key:model.extrude}. **Enter:** Result: Cut; Extents: Through All.
10. Add a threaded hole for the screw. Click Hole, the top of the right block, then two edges to measure from. **Where:** 3D Model > Hole {key:model.hole}. **Enter:** Top face, back edge, outer edge.
11. Type both distances: 25 and 12.5. Then choose Tapped and the thread size M10 x 1.5. **Where:** Hole panel. **Enter:** From the 1st edge: 25 mm; From the 2nd edge: 12.5 mm; Hole: Tapped, M10x1.5.
12. Scroll down. Set the hole 25 deep and the thread 20 deep. Click OK. **Where:** Hole panel. **Enter:** Depth: 25 mm; Thread depth: 20 mm.
13. Cut a slot in the foot for the mounting bolt. Click Slot, then the top of the right foot. **Where:** 3D Model > Slot. **Enter:** Length between centers: 9 mm; Turned by: 90 deg; Offsets: 0.
14. Type 9 between centers, 90 deg, offsets 0 and 0, and width 11. Choose Through All and click OK. **Where:** Slot panel. **Enter:** 9  Tab  90  Tab  0  Tab  0  Tab  11; Termination: Through All.
15. Copy the hole and the slot to the other side. Click Pattern, Mirror, and choose Chosen features. **Where:** 3D Model > Pattern > Mirror {key:model.mirror}. **Enter:** Repeat: Chosen features.
16. Tick Hole1 and Slot1, keep the YZ plane, and click OK. **Where:** Mirror panel. **Enter:** Features: Hole1, Slot1; Mirror plane: YZ Plane.
17. Round the inside corners. Click Fillet, type 5, and click the edge where the block meets the foot. **Where:** 3D Model > Fillet {key:model.fillet}. **Enter:** Radius: 5 mm.
18. Turn to the other side: click the left upper corner of the view cube. Click the second edge, then OK. **Where:** View cube, then the edge. **Enter:** Edges: 2.
19. Go back to the home view and check the part. Its volume is 215,365.727 mm3. **Where:** Home {key:view.iso}, above the view cube, then Inspect > Mass Properties.

![Hole, slot and mirror - bearing housing base: the panel of step 12](images/example-012-panel.png)

![Hole, slot and mirror - bearing housing base](images/example-012.png)

[Watch the video: Hole, slot and mirror - bearing housing base (2:30)](watch/SPK-D-012)

#### Clearance holes and rounded edges - bearing housing cap {#example-013 icon=hole}

How to model the cap of a bearing housing with a bore, screw holes, an oil hole and rounded edges in Spark Designer.

1. Model the cap of the bearing housing. Start a sketch and click the XY plane. **Where:** 3D Model > Start 2D Sketch {key:sketch.on_face}. **Enter:** XY Plane.
2. Draw a center rectangle on the origin. Type 90, Tab, 50, Enter. **Where:** Sketch > Rectangle > Two Point Center Rectangle. **Enter:** 90  Tab  50  Enter.
3. Finish the sketch and extrude it 30 up. Then fit the view. **Where:** Finish Sketch {key:sketch.finish}, 3D Model > Extrude {key:model.extrude}, Zoom All {key:view.fit_all}. **Enter:** Distance: 30 mm.
4. Start a sketch on the front face for the bore. **Where:** 3D Model > Start 2D Sketch {key:sketch.on_face}. **Enter:** Front face.
5. Draw a circle on the origin. Click the center, type the diameter 40, and press Enter. **Where:** Sketch > Circle {key:sketch.circle}. **Enter:** 40  Enter.
6. Finish the sketch and cut it through: click Extrude, then Cut and Through All. Click OK. **Where:** Finish Sketch {key:sketch.finish}, 3D Model > Extrude {key:model.extrude}. **Enter:** Result: Cut; Extents: Through All.
7. Add the screw hole. Click Hole and the top face, then the back edge and the right edge. **Where:** 3D Model > Hole {key:model.hole}. **Enter:** Top face, back edge, right edge.
8. Type the distances: 25, Tab, 12.5. Then choose Clearance to size the hole for a screw. **Where:** Hole panel. **Enter:** From the 1st edge: 25 mm; From the 2nd edge: 12.5 mm; Hole: Clearance.
9. Choose M10. Spark Designer sets the hole to 11 mm. Choose Through All and click OK. **Where:** Hole panel. **Enter:** Size: M10; Fit: Normal; Termination: Through All.
10. Copy the hole to the other side: Pattern, Mirror, Chosen features. Tick Hole1 and click OK. **Where:** 3D Model > Pattern > Mirror {key:model.mirror}. **Enter:** Repeat: Chosen features; Features: Hole1; Mirror plane: YZ Plane.
11. Add the oil hole in the middle: Hole, the top face, offsets 0 and 0, diameter 6, Through All. **Where:** 3D Model > Hole {key:model.hole}. **Enter:** Offset along 1: 0; Offset along 2: 0; Diameter: 6 mm.
12. Round the two short top edges. Click Fillet, type 2, click both edges, and click OK. **Where:** 3D Model > Fillet {key:model.fillet}. **Enter:** Radius: 2 mm; Edges: 2.
13. Check the finished cap. Its volume is 97,511.904 mm3. **Where:** Inspect > Mass Properties.

![Clearance holes and rounded edges - bearing housing cap](images/example-013.png)

[Watch the video: Clearance holes and rounded edges - bearing housing cap (1:53)](watch/SPK-D-013)

#### Symmetric extrusion and centered hole - bushing {#example-014 icon=extrude}

How to model a bushing with a centered bore and an oil hole in Spark Designer.

1. Model the bushing. Start a sketch and click the XZ plane, which faces the front. **Where:** 3D Model > Start 2D Sketch {key:sketch.on_face}. **Enter:** XZ Plane.
2. Draw a circle on the origin. Click the center, type the diameter 40, and press Enter. **Where:** Sketch > Circle {key:sketch.circle}. **Enter:** 40  Enter.
3. Finish the sketch and click Extrude. Choose Symmetric and type the full length, 50. Click OK. **Where:** Finish Sketch {key:sketch.finish}, 3D Model > Extrude {key:model.extrude}. **Enter:** Direction: Symmetric; Distance: 50 mm.
4. Add the bore. Click Hole and the front end. Then click its round edge to center the hole. **Where:** 3D Model > Hole {key:model.hole}. **Enter:** End face, round edge.
5. Type the diameter 30, choose Through All, and click OK. **Where:** Hole panel. **Enter:** Diameter: 30 mm; Termination: Through All.
6. Add the oil hole at the top. Start a sketch on the XY plane, which runs through the middle. **Where:** 3D Model > Start 2D Sketch {key:sketch.on_face}. **Enter:** XY Plane.
7. Draw a circle on the origin with the diameter 6. **Where:** Sketch > Circle {key:sketch.circle}. **Enter:** 6  Enter.
8. Finish the sketch and click Extrude. Choose Cut and Through All, with the arrow pointing up. **Where:** Finish Sketch {key:sketch.finish}, 3D Model > Extrude {key:model.extrude}. **Enter:** Result: Cut; Extents: Through All; Direction: up only.
9. Check the finished bushing. Its volume is 27,347.028 mm3. **Where:** Inspect > Mass Properties.

![Symmetric extrusion and centered hole - bushing](images/example-014.png)

[Watch the video: Symmetric extrusion and centered hole - bushing (1:29)](watch/SPK-D-014)

#### Place, Mate and Flush - assemble a bearing housing {#example-015 icon=constrain}

How to place parts, hold the first one, and join round faces, ends and screw holes with Mate and Flush in Spark Designer.

1. Start a new assembly. Click Place, choose the base, and click in the view. Press Esc. **Where:** Assemble > Place {key:asm.place}. **Enter:** PB01\_base.SPARK.
2. Hold the base in place: right-click it in the browser and choose Grounded. **Where:** Model browser > right-click > Grounded. **Enter:** PB01\_base.
3. Place the bushing and the cap beside the base. Then click Zoom All to see everything. **Where:** Assemble > Place {key:asm.place}, Zoom All {key:view.fit_all}. **Enter:** PB03\_bushing.SPARK, PB02\_cap.SPARK.
4. Center the bushing with Mate. Click its round face, then the bore of the base. Click +. **Where:** Assemble > Relationships > Constrain {key:asm.align}. **Enter:** Type: Mate (against each other).
5. Level the ends: set Type to Flush. Click the end of the bushing, then the front of the base. Click +. **Where:** Place Constraint panel. **Enter:** Type: Flush (level); Distance: 0 mm.
6. Stop the bushing from turning. In the browser, open both parts and their Origin. **Where:** Model browser, small arrows. **Enter:** PB03\_bushing > Origin, PB01\_base > Origin.
7. Click the YZ Plane of the bushing, then the YZ Plane of the base. Click +. **Where:** Model browser > part > Origin. **Enter:** Type: Flush; YZ Plane, YZ Plane.
8. Now the cap. Set Type to Mate, then roll the mouse wheel to zoom in on its bore. **Where:** Place Constraint panel, mouse wheel. **Enter:** Type: Mate (against each other).
9. Click the round face of the bore, not the straight edge below it. Then click the bushing. Click +. **Where:** Place Constraint panel. **Enter:** Bore of the cap, round face of the bushing.
10. Line up the screw holes: click inside the hole of the cap, then the threaded hole below it. Click OK. **Where:** Place Constraint panel. **Enter:** Type: Mate; Hole of the cap, hole of the base.

![Place, Mate and Flush - assemble a bearing housing](images/example-015.png)

[Watch the video: Place, Mate and Flush - assemble a bearing housing (1:37)](watch/SPK-D-015)

#### Content Center - washers and socket head screws {#example-016 icon=fastener}

How to generate washers and socket head cap screws and place them in several holes in Spark Designer.

1. Open the Content Center. Roll the mouse wheel over the cap to zoom in on the screw holes. **Where:** Assemble > Content Center, mouse wheel.
2. Generate a washer: click the edge of a screw hole and set Category to Washers. Click +. **Where:** Content Center panel. **Enter:** Category: Washers; Type: Plain washer, ISO 7089; Size: M10.
3. The panel stays open and keeps your choices. Click the edge of the other screw hole. Click +. **Where:** Content Center panel, +. **Enter:** Plain washer, ISO 7089; Size: M10.
4. Generate a screw: click the inner edge of a washer, then set Category and Type. **Where:** Content Center panel. **Enter:** Category: Bolts and screws; Type: Socket head cap screw, ISO 4762.
5. Spark Designer chooses the size and length that fit the hole: M10 x 45. Click +. **Where:** Content Center panel, +. **Enter:** Size: M10; Length: 45 mm.
6. Click the inner edge of the other washer and click OK. Then click Zoom All. **Where:** Content Center panel, Zoom All {key:view.fit_all}. **Enter:** Socket head cap screw, ISO 4762; M10 x 45.

![Content Center - washers and socket head screws](images/example-016.png)

[Watch the video: Content Center - washers and socket head screws (0:39)](watch/SPK-D-016)

#### Drawing - hole distances, slots and a thread note {#example-017 icon=hole-note}

How to dimension a bearing housing base by hand in Spark Designer: views, center distances, slots, radii and a thread note.

1. In a new A3 drawing, click Base View. Drag the front view down a little and click OK. **Where:** Place Views > Base View {key:baseViewsButton}. **Enter:** File: PB01\_base; Orientation: Front; Scale: automatic, 1:1.
2. Click Projected View, then the front view. Move up, click to place the top view, and press Esc. **Where:** Place Views > Projected View {key:projectedViewButton}.
3. Click Annotate, then Dimension. Overall sizes: click both ends, then click where the size goes. **Where:** Annotate > Dimension {key:drawingDimensionButton}. **Enter:** Results: 160 mm, 45 mm, 15 mm and 50 mm.
4. Center distance: zoom in with the wheel. Click both threaded holes, then click above the view. **Where:** Dimension, mouse wheel. **Enter:** Result: 65 mm between the centers.
5. Slots: click the round ends for the center sizes. Click both long sides for the width. **Where:** Dimension. **Enter:** Results: 9 mm, 134 mm and 11 mm.
6. Click a round line once for its size. Add the pillar width and the distance from hole to edge. **Where:** Dimension. **Enter:** Results: 40 mm diameter, 2X R5, 90 mm and 25 mm.
7. Thread: click Hole and Thread, then the circle of the hole. Click where the note goes. **Where:** Annotate > Hole and Thread. **Enter:** Result: 2X M10x1.5 with drill and thread depth.
8. Press Esc and zoom out. Click Save and name the drawing, then click Export PDF for a file to print. **Where:** Save {key:file.save}, then Place Views > Export PDF.

![Drawing - hole distances, slots and a thread note](images/example-017.png)

[Watch the video: Drawing - hole distances, slots and a thread note (1:39)](watch/SPK-D-017)

### Welded machine base {#example-base}

A frame of square tube, 860 x 560 mm and 640 mm high. The legs stand completely under the top frame, flush with its outside. Each leg gets a foot plate and a gusset, and everything is welded.

#### Frame - square tube with mitered corners {#example-018 icon=frame}

How to generate structural steel along the lines of a sketch in Spark Designer: section, size and mitered corners.

1. Build a frame from square tube. In a new part, first choose the steel in the material list. **Where:** Material list. **Enter:** Steel, Mild (A36).
2. Members follow the lines of a sketch. Click Start 2D Sketch, then the XY plane. **Where:** 3D Model > Start 2D Sketch {key:sketch.on_face}. **Enter:** XY Plane.
3. Open the Rectangle list and choose Two Point Center Rectangle. Click the origin for the middle. **Where:** Sketch > Rectangle > Two Point Center Rectangle. **Enter:** Middle on the origin.
4. Type 800, press Tab, type 500 and press Enter. These lines will be the middle of the tubes. **Where:** Keyboard. **Enter:** 800, Tab, 500, Enter.
5. The sketch is fully constrained. Click Finish Sketch, then open Frame on the Design tab. **Where:** Design > Frame.
6. The new sketch is ticked. Choose the section Square tube and the size SHS 60x60x4. **Where:** Frame > Size. **Enter:** SHS 60x60x4.
7. Corners: Mitered cuts both ends at 45 degrees. The line runs through the middle of the tube. Click OK. **Where:** Frame > Corners, OK. **Enter:** Mitered.
8. Each tube is a body of its own, named after its size. Next come the legs under the corners.

![Frame - square tube with mitered corners: the panel of step 6](images/example-018-panel.png)

![Frame - square tube with mitered corners](images/example-018.png)

[Watch the video: Frame - square tube with mitered corners (1:01)](watch/SPK-D-018)

#### Work plane and Frame - put a leg flush under a frame {#example-019 icon=frame}

How to add a work plane through the middle of a tube, sketch the leg line and generate a leg that sits completely under the frame with flush sides.

1. Put a leg under the frame. It needs a sketch plane through the middle of the front tube. Click Plane. **Where:** 3D Model > Plane {key:model.work_plane}.
2. Choose the XZ plane and type the offset -250, half the width of the frame. Minus goes to the front. **Where:** Work Plane > Parallel to, Offset. **Enter:** XZ Plane, -250.
3. Click Start 2D Sketch, then Work Plane1 in the model browser. **Where:** 3D Model > Start 2D Sketch {key:sketch.on_face}. **Enter:** Work Plane1.
4. Draw an upright line below the frame, near its right end. Type the length 570 and press Enter. **Where:** Sketch > Line {key:sketch.line}. **Enter:** 570.
5. Click Dimension, the origin and the lower end. Type 400: the leg stands flush under the frame corner. **Where:** Sketch > Dimension {key:sketch.dimension}. **Enter:** 400.
6. Now the origin and the upper end. Type 30, half a tube: the leg starts right at the underside of the frame. **Where:** Sketch > Dimension {key:sketch.dimension}. **Enter:** 30.
7. Click Finish Sketch, open Frame again and choose the same size, SHS 60x60x4. **Where:** Design > Frame. **Enter:** SHS 60x60x4.
8. Check the corner: the leg is completely under the frame, and both outer sides are flush. **Where:** Mouse wheel. **Enter:** Zoom in on the corner.

![Work plane and Frame - put a leg flush under a frame: the panel of step 2](images/example-019-panel.png)

![Work plane and Frame - put a leg flush under a frame](images/example-019.png)

[Watch the video: Work plane and Frame - put a leg flush under a frame (1:30)](watch/SPK-D-019)

#### End Cap - foot plate on a leg {#example-020 icon=end-cap}

How to close the end of a steel tube with a rectangular plate that is larger than the tube in Spark Designer.

1. Put a foot plate on the leg. Click the bottom corner of the view cube to look from below, and zoom in. **Where:** View cube, mouse wheel. **Enter:** Bottom corner.
2. Open End Cap on the Design tab and click the narrow end face of the tube, not its inside wall. **Where:** Design > End Cap. **Enter:** End of the leg.
3. Choose the shape Rectangle. Type the thickness 10, the width 120 and the height 120, with Tab between. **Where:** End Cap > Shape, sizes. **Enter:** Rectangle, 10 x 120 x 120.
4. Click OK. The plate sits centered on the leg and is named after its size in the browser. **Where:** End Cap > OK.

![End Cap - foot plate on a leg](images/example-020.png)

[Watch the video: End Cap - foot plate on a leg (0:56)](watch/SPK-D-020)

#### Gusset - stiffen a corner of a frame {#example-021 icon=gusset}

How to put a gusset plate between a tube and a leg in Spark Designer, with its inner corner cut off for the weld.

1. A gusset stiffens the corner. Turn the view with the cube until you see the tube and the leg from below. **Where:** View cube, mouse wheel. **Enter:** Lower corners.
2. Open Gusset on the Design tab. Click the underside of the tube, then the inner side of the leg. **Where:** Design > Gusset. **Enter:** Two faces that stand at an angle.
3. Type both lengths 100, the thickness 8 and cut off the inner corner by 15. That leaves room for the weld. **Where:** Gusset > sizes. **Enter:** 100, 100, 8, 15.
4. Click OK. The gusset sits in the middle of the tube and is a body of its own. **Where:** Gusset > OK.

![Gusset - stiffen a corner of a frame](images/example-021.png)

[Watch the video: Gusset - stiffen a corner of a frame (0:59)](watch/SPK-D-021)

#### Mirror - four legs from one {#example-022 icon=mirror}

How to mirror several bodies together, twice, so that one finished leg becomes four in Spark Designer.

1. One leg is ready. Mirror makes the other three. Open the Pattern list and choose Mirror. **Where:** 3D Model > Pattern > Mirror {key:model.mirror}.
2. Click the leg, the foot plate and the gusset. The YZ plane in the middle is right. Click OK. **Where:** Mirror > Bodies, OK. **Enter:** Leg, plate, gusset; YZ Plane.
3. Open Mirror again and click the same three bodies. The mirrored leg belongs to them and comes along. **Where:** 3D Model > Pattern > Mirror {key:model.mirror}. **Enter:** Leg, plate, gusset.
4. Choose the XZ plane as the mirror plane and click OK. The base now stands on four legs. **Where:** Mirror > Mirror plane, OK. **Enter:** XZ Plane.

![Mirror - four legs from one](images/example-022.png)

[Watch the video: Mirror - four legs from one (0:42)](watch/SPK-D-022)

#### Weld Symbol - fillet welds on a frame {#example-023 icon=model-weld}

How to add fillet welds and their symbols to a model in Spark Designer: foot plate, gusset and leg, with All around and a note for places that repeat.

1. Weld the foot plate to the leg. Zoom in on the foot and open Weld Symbol on the Annotate tab. **Where:** Annotate > Weld Symbol.
2. Click the two faces that meet: a side of the leg and the top of the plate. **Where:** Weld Symbol > On. **Enter:** Leg side, plate top.
3. Type the size 4 and tick All around. The note TYP 4 PLACES covers the other three legs. **Where:** Weld Symbol > Size, note, All around. **Enter:** 4, TYP 4 PLACES.
4. The weld symbol appears on the model. Now turn the view and zoom in to weld the gusset. **Where:** View cube, mouse wheel. **Enter:** Lower corners.
5. Open Weld Symbol again. Click the side of the gusset and the underside of the tube. Size 5, All around. **Where:** Annotate > Weld Symbol. **Enter:** 5, TYP 4 PLACES, All around.
6. Weld the gusset to the leg in the same way: click its side and the inner side of the leg. **Where:** Annotate > Weld Symbol. **Enter:** 5, TYP 4 PLACES, All around.
7. Weld the leg to the frame. The outer sides are flush, so only the inner sides get a fillet, size 4. **Where:** Annotate > Weld Symbol. **Enter:** 4, INNER SIDES TYP 4 PLACES.
8. All four symbols are in the browser under Annotations. A drawing can list them in a Weld Table. **Where:** View cube > Home {key:view.iso}, Zoom All {key:view.fit_all}.

![Weld Symbol - fillet welds on a frame](images/example-023.png)

[Watch the video: Weld Symbol - fillet welds on a frame (1:43)](watch/SPK-D-023)

#### Cut List - lengths, angles and mass {#example-024 icon=cut-list}

How to list the steel members, plates and gussets of a frame with length, end angles and mass in Spark Designer.

1. The saw needs lengths and angles. Open Cut List on the Design tab. **Where:** Design > Cut List.
2. Equal pieces share a line. 45 degrees at both ends is a miter; 0 degrees is a square cut. **Where:** Cut List.
3. Below are the total length and mass. Save as CSV writes the list for a spreadsheet. Click Close. **Where:** Cut List > Save as CSV, Close.

![Cut List - lengths, angles and mass](images/example-024.png)

[Watch the video: Cut List - lengths, angles and mass (0:18)](watch/SPK-D-024)

#### Base View - front, side and 3D view of a frame {#example-025 icon=base-views}

How to put a front view, a side view and a smaller isometric view of a welded frame on a drawing in Spark Designer.

1. Draw the welded base. In a new drawing, size A2, click Base View. The open part is already chosen. **Where:** Place Views > Base View {key:baseViewsButton}. **Enter:** MB01\_base, Front.
2. Drag the front view to the left. Click to the right of it to add the side view, then click OK. **Where:** Base View > OK. **Enter:** Front and right side.
3. Add a small 3D view: open Base View again, choose Isometric and untick Hidden lines. Drag it to the corner. **Where:** Base View > Orientation. **Enter:** Isometric.

![Base View - front, side and 3D view of a frame](images/example-025.png)

[Watch the video: Base View - front, side and 3D view of a frame (0:28)](watch/SPK-D-025)

#### Dimensions and weld symbols on a drawing {#example-026 icon=weld-symbol}

How to add length, height and width by hand and put weld symbols on the drawing of a frame in Spark Designer.

1. Click Dimension. For the length, click the outer lines of both legs, then the place above the view. **Where:** Annotate > Dimension {key:drawingDimensionButton}. **Enter:** 860.
2. The height goes from the top of the frame to the underside of the foot plate. Then add the width at the side view. **Where:** Annotate > Dimension {key:drawingDimensionButton}. **Enter:** 640, 560.
3. Zoom in and check: 860 and 560. A smaller number means that a dashed inside line was picked. **Where:** Mouse wheel. **Enter:** 860, 560.
4. Now the welds. Click Weld, then the joint of leg and foot plate, then the place for the symbol. **Where:** Annotate > Weld {key:weldSymbolButton}.
5. Type the size 4 and the note TYP 4 PLACES, tick All around and click OK. **Where:** Weld Symbol > Size, note, All around. **Enter:** 4, TYP 4 PLACES.
6. Do the same at the gusset: size 5, All around. TYP 8 PLACES: four gussets, two welded edges each. **Where:** Annotate > Weld {key:weldSymbolButton}. **Enter:** 5, TYP 8 PLACES.
7. The last symbol goes to the joint of leg and frame: size 4, inner sides only. Keep it clear of the view. **Where:** Annotate > Weld {key:weldSymbolButton}. **Enter:** 4, INNER SIDES TYP 4 PLACES.

![Dimensions and weld symbols on a drawing](images/example-026.png)

[Watch the video: Dimensions and weld symbols on a drawing (1:09)](watch/SPK-D-026)

#### Cut List and Weld Table on a drawing {#example-027 icon=cut-list}

How to put the cut list and the weld table of a frame on its drawing in Spark Designer.

1. The shop also needs lists. Open the Table list and choose Cut List. It finds a free place by itself. **Where:** Annotate > Table > Cut List.
2. Choose Weld Table for the welds of the model with size, length and weight. Both tables follow the model. **Where:** Annotate > Table > Weld Table.
3. Drag a table to where you want it. Zoom in with the mouse wheel to read it. **Where:** Drag, mouse wheel.
4. Note: the weld total counts each symbol once. For TYP 4 PLACES, multiply it by four yourself. **Where:** Weld Table.

![Cut List and Weld Table on a drawing](images/example-027.png)

[Watch the video: Cut List and Weld Table on a drawing (0:22)](watch/SPK-D-027)

### Bolted beam joint {#example-joint}

A steel beam with a welded end plate is bolted to a column with four M16 bolts.

#### Frame - steel column from a 3D sketch {#example-028 icon=frame}

How to generate a wide flange steel column in Spark Designer: type two points in a 3D sketch, then choose section and size in Frame.

1. Choose the material from the list at the top. Here it is mild steel (A36). **Where:** Material list. **Enter:** Steel, Mild (A36).
2. Click 3D Sketch on the 3D Model tab. Then click Add Point to put the first point at 0, 0, 0. **Where:** 3D Model > 3D Sketch > Add Point. **Enter:** 0, 0, 0.
3. Type 800 for Next point Z and click Add Point again. This makes a line 800 mm tall. Click OK. **Where:** Next point Z > Add Point > OK. **Enter:** Z 800 mm.
4. On the Design tab, click Frame. It takes the line of the 3D sketch and shows a preview. **Where:** Design > Frame. **Enter:** 3D Sketch1.
5. For Section choose HEB beam, a wide flange beam. For Size choose HEB 200. Click OK. **Where:** Section > Size > OK. **Enter:** HEB beam, HEB 200.

![Frame - steel column from a 3D sketch: the panel of step 5](images/example-028-panel.png)

![Frame - steel column from a 3D sketch](images/example-028.png)

[Watch the video: Frame - steel column from a 3D sketch (0:47)](watch/SPK-D-028)

#### Hole and Rectangular Pattern - bolt holes in a beam {#example-029 icon=pattern-rect}

How to drill bolt holes in the flange of a steel beam in Spark Designer: place one hole from two edges, then repeat it in two directions.

1. On the 3D Model tab, click Hole. Then click the outside of the flange. **Where:** 3D Model > Hole {key:model.hole}. **Enter:** Flange face.
2. Click the side edge and the bottom edge of the flange. The hole is now measured from them. **Where:** From edges. **Enter:** Side edge, bottom edge.
3. Type 50 and 430 for the distances, 18 for the diameter and 25 for the depth. Click OK. **Where:** From the 1st edge, 2nd edge, Diameter, Depth > OK. **Enter:** 50, 430, 18, 25 mm.
4. Open Pattern and click Rectangular. For Repeat choose Chosen features and tick Hole1. **Where:** 3D Model > Pattern > Rectangular {key:model.pattern_rect} > Repeat. **Enter:** Chosen features, Hole1.
5. For the 1st direction choose Z Axis. Type 2 for Count and 140 for Distance. **Where:** 1st direction, Count, Distance. **Enter:** Z Axis, 2, 140 mm.
6. Scroll down. The 2nd direction is Y Axis with 2 copies. Type 100 for its Distance. Click OK. **Where:** 2nd direction, Count, Distance > OK. **Enter:** Y Axis, 2, 100 mm.

![Hole and Rectangular Pattern - bolt holes in a beam: the panel of step 6](images/example-029-panel.png)

![Hole and Rectangular Pattern - bolt holes in a beam](images/example-029.png)

[Watch the video: Hole and Rectangular Pattern - bolt holes in a beam (1:23)](watch/SPK-D-029)

#### End Cap and Weld Symbol - welded end plate on a beam {#example-030 icon=end-cap}

How to put an end plate on a steel beam in Spark Designer and weld it all around, with the length and weight of the weld.

1. On the Design tab, click End Cap. Then click the end of the beam. For Shape choose Rectangle. **Where:** Design > End Cap > Shape. **Enter:** Beam end, Rectangle.
2. Type 15 for Thickness, 280 for Width and 160 for Height. The preview shows which way each one runs. **Where:** Thickness, Width, Height. **Enter:** 15, 280, 160 mm.
3. Tick Shorten the member by the thickness, so the total length stays 600 mm. Click OK. **Where:** Shorten the member by the thickness > OK. **Enter:** On.
4. On the Annotate tab, click Weld Symbol. Click a corner of the view cube to see the back of the plate. **Where:** Annotate > Weld Symbol, view cube. **Enter:** Left corner.
5. Click the top of the beam, then the back of the plate. These are the two faces of the weld. **Where:** On. **Enter:** Top of beam, back of plate.
6. Type 6 for the size and tick All around. The weld goes around the whole beam. Click OK. **Where:** Size, All around > OK. **Enter:** 6 mm, on.

![End Cap and Weld Symbol - welded end plate on a beam: the panel of step 3](images/example-030-panel.png)

![End Cap and Weld Symbol - welded end plate on a beam](images/example-030.png)

[Watch the video: End Cap and Weld Symbol - welded end plate on a beam (1:01)](watch/SPK-D-030)

#### Place - ground the first part and turn the second {#example-031 icon=insert-component}

How to start an assembly in Spark Designer: place the first part grounded at the origin, then turn the second part while placing it.

1. Click Place and open the column. Right-click and choose Place Grounded at Origin. **Where:** Assemble > Place {key:asm.place}, right-click menu. **Enter:** BJ01\_column.
2. Click Place again and open the beam. Right-click and choose Rotate Z 90°. Do this twice. **Where:** Assemble > Place {key:asm.place}, right-click > Rotate Z 90°. **Enter:** BJ02\_beam, 2 times.
3. Click beside the column to put the beam down. Press Esc, because each click would add one more. **Where:** Click in the view, Esc.

![Place - ground the first part and turn the second](images/example-031.png)

[Watch the video: Place - ground the first part and turn the second (0:22)](watch/SPK-D-031)

#### Constrain - fit a beam to a column with Insert and Angle {#example-032 icon=constrain}

How to join two parts at their bolt holes in Spark Designer with an Insert constraint, then stop the part from turning with an Angle constraint.

1. Click Relationships, then Constrain. For Type, choose Insert (bolt in a hole). **Where:** Assemble > Relationships > Constrain {key:asm.align}, Type. **Enter:** Insert (bolt in a hole).
2. Zoom in with the mouse wheel. Click the edge of the upper front hole of the column. **Where:** On the 1st part. **Enter:** Edge of the upper front hole.
3. Turn the view with a corner of the view cube. Click the matching hole on the plate's contact side. **Where:** View cube corner, On the 2nd part. **Enter:** Edge of the matching hole.
4. Click +. It keeps this constraint and leaves the panel open. Now choose Angle for Type. **Where:** +, Type. **Enter:** Angle.
5. Turn to the front view. Click the web of the column and the web of the beam. Leave 0 deg. Click OK. **Where:** View cube FRONT, both parts, Angle > OK. **Enter:** 0 deg.

![Constrain - fit a beam to a column with Insert and Angle](images/example-032.png)

[Watch the video: Constrain - fit a beam to a column with Insert and Angle (1:05)](watch/SPK-D-032)

#### Fill Holes - bolts, washers and nuts in one step {#example-033 icon=fill-holes}

How to put bolts, washers and nuts into all matching holes of an assembly in Spark Designer with one command.

1. Open the Design tab and click Fill Holes. Spark Designer finds the holes and the size that fits: 4 x M16. **Where:** Design > Fill Holes. **Enter:** Hex head, What fits best.
2. Click OK. Every hole gets a bolt, two washers and a nut. The length follows the thickness. **Where:** OK.
3. Turn the view with a corner of the view cube. Zoom in to see the washers and nuts behind the flange. **Where:** View cube corner, mouse wheel.

![Fill Holes - bolts, washers and nuts in one step: the panel of step 1](images/example-033-panel.png)

![Fill Holes - bolts, washers and nuts in one step](images/example-033.png)

[Watch the video: Fill Holes - bolts, washers and nuts in one step (0:20)](watch/SPK-D-033)

## View tab {#view-tab}

### Appearance of the model

#### Object Visibility {#objectVisibilityButton icon=object-visibility}

Hides or shows all things of one kind in the 3D view: origin planes, origin axes, the center point, work planes, sketches, surfaces, 3D annotations and welds.

What you have hidden one by one in the model browser stays hidden. **Show All** shows every kind again.

#### Visual Style {#visualStyleButton icon=shaded-edges}

Chooses how the bodies and their edges are drawn. Spark Designer remembers the choice.

#### Realistic {#realisticButton icon=style-realistic}

Shows each material with its shine and the reflections of its surroundings.

#### Shaded {#shadedButton icon=shaded}

Shows the surfaces of the model without lines on the edges.

#### Shaded with Edges {#shadedEdgesButton icon=shaded-edges}

Shows the surfaces of the model and draws its edges on top.

#### Shaded with Hidden Edges {#shadedHiddenEdgesButton icon=style-shaded-hidden}

The same, and edges behind the surfaces show as dashed lines.

#### Wireframe {#wireframeButton icon=wireframe}

Shows only the edges, so that you can see through the model.

#### Wireframe with Hidden Edges {#wireframeHiddenEdgesButton icon=style-wireframe-hidden}

Shows only the edges. Those that a surface would hide are dashed.

#### Wireframe with Visible Edges Only {#wireframeVisibleEdgesButton icon=style-wireframe-visible}

Shows only the edges that no surface hides.

#### Monochrome {#monochromeButton icon=style-monochrome}

Shows the model in shades of gray.

#### Watercolor {#watercolorButton icon=style-watercolor}

Shows the model as if painted with water colors on paper.

#### Sketch Illustration {#sketchIllustrationButton icon=style-sketch}

Shows the model as a pencil drawing.

#### Technical Illustration {#technicalIllustrationButton icon=style-technical}

Shows the model in flat, light colors with a thick outline, as in a printed manual.

#### Shadows {#shadowsButton icon=shadows}

Switches three kinds of shadows on and off. Spark Designer remembers the choice.

| Shadow | Where it falls |
| --- | --- |
| Ground Shadows | On the ground below the model |
| Object Shadows | From one part of the model onto another |
| Ambient Shadows | In corners and cavities that little light reaches |

#### Ground Plane {#groundPlaneButton icon=ground-plane}

Shows a floor with a grid below the model. You do not see it when you look from below.

#### Reflections {#reflectionsButton icon=reflections}

Mirrors the model in the ground.

#### Orthographic {#orthographicButton icon=orthographic}

Shows the model without perspective. Parallel edges stay parallel, which makes sizes easy to compare.

#### Perspective {#perspectiveButton icon=perspective}

Shows the model as the eye sees it. Parts that are farther away look smaller.

An open sketch that you look at squarely is always shown without perspective, so that the model lines up with it.

#### Perspective with Ortho Faces {#perspectiveOrthoFacesButton icon=perspective-ortho-faces}

Perspective, but without it while you look squarely at a side of the view cube, so that such a view shows true shapes.

#### Appearance {#appearanceButton appearanceChoice icon=appearance}

Chooses the finish of the bodies, such as polished or brushed. Only finishes that fit the material are listed.

It changes how the whole document looks, not its mass. The same list is in the quick access bar.

### Visibility {#view-visibility}

#### Isolate {#isolateButton view.isolate icon=isolate}

Hides every body except the selected ones, so that you can work on a part inside an assembly.

**Show All** brings the others back.

#### Hide {#hideBodyButton view.hide icon=hide}

Hides the selected bodies, so that you can see what is behind them. The shortcut is **Alt+V**.

Hidden bodies stay in the model. Drawings, mass properties, simulations and exported files still have them. In the model browser, they are grey: right-click one and choose **Visibility** to bring it back alone.

Each document remembers its hidden bodies until you close it. They are not saved in the file.

#### Show All {#showAllButton view.show_all icon=show}

Shows every body that is hidden.

#### Part Colors {#partColorsButton view.part_colors icon=part-colors}

Gives every part a color of its own, so that you can tell the parts of an assembly apart. Choose it again to see the materials.

Copies of the same part share a color. There are ten colors, so they repeat in a larger assembly.

#### Degrees of Freedom {#freedomButton view.freedom icon=degrees-of-freedom}

Shows with arrows how each part of an assembly can still move. Choose it again to take the arrows away.

A blue arrow means that the part can slide that way. A brown arrow means that it can turn around that line. A part without arrows is fully held, or grounded.

### Navigate {#view-navigate}

#### Pan {#nav.view.pan view.pan icon=pan}

Moves the view sideways while you drag with the left mouse button.

You can also hold **F2**, or drag with the middle mouse button at any time. Press **Esc** to put the tool away.

#### Zoom {#nav.view.zoom view.zoom icon=zoom}

Zooms while you drag up or down with the left mouse button.

You can also hold **F3**, or turn the mouse wheel at any time. Press **Esc** to put the tool away.

#### Orbit {#nav.view.orbit view.orbit icon=orbit}

Turns the view around the model while you drag with the left mouse button.

You can also hold **F4**, or hold **Shift** and drag with the middle mouse button. Press **Esc** to put the tool away.

The view can tilt while it turns. **Constrained Orbit** keeps the model upright, and **Home View** sets it upright again.

#### Constrained Orbit {#nav.view.constrained_orbit view.constrained_orbit icon=constrained-orbit}

Turns the view around the model like **Orbit**, but keeps the model upright.

Drag sideways to go around the model, and up or down to look at it from higher or lower. It stops when you look straight down or straight up. Press **Esc** to put the tool away.

#### Zoom All {#fitButton nav.view.fit_all view.fit_all icon=fit}

Zooms so that the whole model fits in the view.

While a sketch is open, it fits the sketch.

#### View cube {#viewCube viewCubeButton icon=iso-view}

Turns the view. Click a side, an edge or a corner to look at the model from there, or drag the cube. Right-click it for its menu.

The cube turns with the model, so it also shows which way you are looking. The button in the **View** tab shows or hides it.

| To do this | Do this |
| --- | --- |
| Look from a side, an edge or a corner | Click it. The part under the mouse is highlighted |
| Turn the model freely | Drag the cube. Close to a side, edge or corner, it snaps there |
| Go to the home view | Click the house |
| Roll the view by a quarter | Look squarely at a side, then click a round arrow |
| Go to the next side | Look squarely at a side, then click a triangle beside the cube |
| Turn around a part of the model | Select the part first, then drag the cube |

To open the menu, right-click the cube or click the small button at its lower right.

| Menu entry | What it does |
| --- | --- |
| Go Home | Goes to the home view |
| Orthographic, Perspective, Perspective with Ortho Faces | The same as in the **View** tab |
| Lock to Current Selection | Keeps the view centered on what is selected now, until you choose it again |
| Set Current View as Home | Makes this view the home view. **Fixed Distance** keeps the zoom, **Fit to View** always shows the whole model from this side |
| Reset Home | Makes the corner between front, right and top the home view again |
| Set Current View as > Front, Top | Turns the cube on the model, so that what you see now is its front or its top |
| Reset Front | Puts the cube back as it was at first |
| Options | Position, size and opacity of the cube, snapping, fitting, smooth turns, which axis is up in new documents, and a compass |

The home view, the front and the compass are saved with the document. The options are the same for all documents.

#### Home View {#homeButton homeViewButton view.iso icon=home-view}

Goes back to the home view: a corner with the whole model in sight, unless you have set another one.

To set it, right-click the view cube and choose **Set Current View as Home**.

#### Look At {#lookAtButton nav.view.look_at view.look_at tablet.look_at icon=look-at}

Turns the view so that you look straight at the selected flat face. While a sketch is open, it turns the view back to the sketch.

Select a flat face first.

#### Previous View {#previousViewButton view.previous icon=previous-view}

Goes back to the view before the last move, turn or zoom.

#### Zoom Window {#zoomWindowButton nav.view.zoom_window view.zoom_window icon=zoom-window}

Zooms in on a box that you drag with the left mouse button.

#### Section View {#sectionButton tools.section sectionFlip sectionTurn sectionContinue sectionOk sectionCancel icon=section-view}

Cuts the 3D view open at a plane, so that you can look inside. The model itself stays whole.

1. Start the command. On the desktop it is in the **View** tab. In Tablet mode it is at the bottom of the screen.
2. Click a flat face, or a plane in the view or the model browser. You can also select it first.
3. Drag the arrow to move the section, roll the mouse wheel, or type a distance.
4. Press **Enter**, or right-click and choose **OK**. **Esc** cancels.

| Button in the small toolbar | What it does |
| --- | --- |
| Half, Quarter, Three Quarter | Changes the kind of section |
| Flip Section | Cuts away the other side |
| Turn | Turns the section with two round handles, or by a typed angle |
| Continue | Goes on to the second plane of a quarter |

The same commands are in the right-click menu. In Tablet mode, move the plane with the arrow on the model, and start the command again to show the whole model.

#### Quarter Section View {#quarterSection tools.quarter_section icon=section-quarter}

Cuts the 3D view at two planes, so that only a quarter of the model stays.

Set up the first plane as for a half section, press **Enter** to continue, and then set up the second one.

#### Three Quarter Section View {#threeQuarterSection tools.three_quarter_section icon=section-three-quarter}

Cuts a quarter out of the picture of the model. It has the same steps as the quarter section.

#### End Section View {#endSection tools.end_section icon=section-end}

Shows the whole model again.

### Several documents at once

#### Side by Side {#sideBySideButton icon=windows-side-by-side}

Shows all open documents beside each other, for example a part and its drawing. Click it again to show only one.

- You work on the document with the blue line above its name. Click another one to go on there.
- The others are pictures of how they looked when you left them. A drawing takes over the changes of its parts when you click it.
- With more than three documents, they stand in rows and columns.
- The cross beside a name closes that document.

![A part at the left and the drawing that shows it at the right. The blue line above the drawing says that it is the one to work on.](images/side-by-side.png)

The [Home page](#home) and the **Spark Vault** tab use the whole window.

#### Stacked {#stackWindowsButton icon=windows-stacked}

Shows all open documents below each other. Click it again to show only one.

It works like [Side by Side](#sideBySideButton).

### Colors and options

#### Light {#lightThemeButton icon=light-theme}

Shows the desktop layout in light colors.

Spark Designer remembers the choice.

#### Dark {#darkThemeButton icon=dark-theme}

Shows the desktop layout in dark colors.

Spark Designer remembers the choice.

#### Blueprint {#blueprintThemeButton icon=blueprint-theme}

Shows the desktop layout in the blue of old blueprints, with white lines in sketches.

Lines that can still move are thin and have light blue ends. Lines that are held by constraints and dimensions are thicker, with white ends. Spark Designer remembers the choice.

#### Workspace {#workspaceButton icon=workspace-preset}

Chooses which tabs and commands the ribbon shows.

**Workspace** fits the ribbon to your kind of work. It hides tabs and panels that this work seldom needs:

- **General** shows everything. Spark Designer starts with it.
- **Mechanical** is for machined parts, assemblies and machine elements.
- **Sheet Metal** is for bent and cut sheets, frames and pipes. A part begins with the **Sheet Metal** tab.
- **3D Printing** is for printed parts, plastic parts and meshes.
- **Aerospace** is for surfaces, light structures, aircraft and rockets.
- **Building** is for buildings with their drawings, pictures and parts. New parts begin on the [Building tab](#building).

**Commands Shown** sets how much there is in it:

- **Simple** shows only what most models need. A command panel for a new feature also keeps inputs that are seldom needed behind **More Options**.
- **Advanced** leaves out only what specialists use.
- **Expert** shows every command. Spark Designer starts with it.

Nothing is taken away. The command search (**Ctrl+F**) finds and runs every command, the keys work as before, and documents open and change the same way. Spark Designer remembers your choice.

#### Reverse Zoom {#reverseZoomButton icon=reverse-zoom}

Swaps the direction of the mouse wheel. Rolling it away from you then zooms out instead of in.

Spark Designer remembers the choice.

## Sketching {#sketching}

A sketch is a flat drawing that commands such as Extrude, Revolve, Sweep and Loft turn into a solid.

![An open sketch of a rectangle of 60 by 40 mm with a circle of 12 mm. H and V mark level and upright lines, and the status bar shows that two sizes are still open.](images/sketch.png)

The view turns so that you look straight at the sketch, and the model stays in sight behind it. You can turn the view at any time and draw on in the turned view: hold **Shift** and drag with the middle mouse button, or use the view cube. [Look At](#lookAtButton) turns it back. Turn the wheel to zoom, drag with the middle button to pan, and press **Home** to see everything.

While a sketch is open, the ribbon has the Sketch tab. A command from another tab, such as **Extrude**, finishes the sketch first and then uses it. A green ring shows that your click will attach to an existing point or curve.

When the window is not wide enough, the constraints and Construct are in the **Constrain** and **Format** buttons.

### Start and finish a sketch {#sketch-start}

#### Start 2D Sketch {#startSketchButton sketchTabStartButton sheetSketchButton mini.sketch.on_face sketch.on_face tablet.sketch sketch:0 sketch:1 sketch:2 icon=sketch}

Opens a flat drawing on a face or on a plane, and turns the view to look straight at it. Other commands turn it into a solid.

- **Select first:** click a flat face of the part, the outside of a round one, a plane in the 3D view, or a plane in the model browser. Then start the command. The sketch opens there.
- **Start first:** with nothing selected, all planes appear in the 3D view. Click a flat or a round face or a plane, there or in the model browser. **Esc** cancels.

On a round face, such as a shaft, the sketch lies on the plane that touches the face where you clicked, to the nearest degree. The **Angle** of the sketch in [Parameters](#parametersButton) turns it around the axis.

The XZ plane and planes offset from it open from the front, with Z up.

You can also right-click a plane in the model browser and choose **New Sketch**.

#### Edit Sketch {#tablet.edit_sketch icon=edit-sketch}

Opens a finished sketch again. Solids made from it follow the change.

In Desktop mode, double-click the sketch in the model browser. A sketch that a solid uses is listed under that solid’s feature. In Tablet mode, tap the sketch, then **Edit Sketch**.

#### Finish Sketch {#sketch.finish icon=finish-sketch}

Keeps the sketch and goes back to the tab that you started it from, such as Sheet Metal.

The view turns back to where it was, unless you turned it while the sketch was open. It zooms out if the sketch would not fit.

**Esc** stops the tool and then clears the selection. It does not finish the sketch.

#### Cancel Sketch {#sketch.cancel icon=cancel-sketch}

Closes the sketch without keeping your changes to it.

### Origin planes and axes {#origin}

Every part has the X axis (red), the Y axis (green), the Z axis (blue), the YZ, XZ and XY planes, and the center point where they meet. They are listed in the model browser under **Origin**. Work planes are in the list of features.

- **Show or hide one:** right-click it and choose **Visibility**. Hidden ones have a gray name.
- **Show or hide several:** right-click **Origin** and choose **Show Planes**, **Hide Planes**, **Show All** or **Hide All**.

At first the axes, the center point and work planes are visible, and the three origin planes are hidden. The choice is saved with the document. Selecting a hidden one shows it until you select something else.

### Draw {#sketch-draw}

In Desktop mode, one button holds all kinds of a shape. Its picture draws the kind you used last. Click the name below it to choose another one.

**Type exact sizes:** while you draw, the sizes show beside the pointer. Type a number or a formula for the marked size, press **Tab** for the next one or click it, and press **Enter** or click in the drawing. Each size you typed becomes a dimension of the sketch. Before the first click, the sizes are X and Y, the distances from the center point.

![A rectangle while it is drawn. Two boxes beside the pointer show the typed width of 60 and height of 40.](images/sketch-sizes.png)

**Snap to places:** the pointer snaps to ends, middles, centers, crossings, curves, the axes and the center point, also to corners and edges of the model. A mark with a name shows the place, and what you draw there stays attached. [Snaps](#sketch.snaps) sets which places count. Hold **Ctrl** to draw without snapping.

**What a click takes** lights up in orange as soon as the pointer is close enough: a line, a point, a size or the sign of a constraint.

#### Line {#sketch.line icon=line}

Draws straight lines. Click the start, then each next corner.

Press **Esc** to stop. Lines that are nearly level or upright snap straight.

**Draw an arc without leaving the tool:** press the mouse button on the end of a line and drag. Drag along the line for an arc that continues it smoothly, or to the side for one that leaves at a right angle. Let go where the arc ends. Lines go on from there.

#### Spline {#sketch.spline icon=spline}

Draws a smooth curve through the points you click. Double-click the last point.

Click the first point again to close the curve.

#### Control Point Spline {#sketch.spline_control icon=spline-control}

Draws a smooth curve that the points you click pull towards them. Double-click the last point.

The curve starts at the first point and ends at the last one. A dotted line joins the points while the sketch is open. Drag a point to change the form.

#### Equation Curve {#sketch.equation icon=equation-curve}

Draws a curve from formulas. Double-click the curve to change them.

Choose how the curve is given:

- **x(t) and y(t):** the place for each value of t, in mm.
- **Radius and angle:** the distance from the center point in mm and the angle in degrees, for spirals and cams.
- **y(x):** the height for each x.

Then enter where t or x starts and ends. The formulas may use the parameters of the part, and the curve follows when a parameter changes. **sin** and **cos** take radians, so a full turn is 2 * pi.

The curve stays where its formulas put it. A copy of it is a normal spline that can be moved.

#### Center Point Circle {#sketch.circle icon=circle}

Draws a circle. Click the center, then a point on the circle.

#### Two Point Circle {#sketch.circle_two_point icon=circle-two-point}

Draws a circle between two points. Click both ends of its diameter.

#### Three Point Circle {#sketch.circle_three_point icon=circle-three-point}

Draws the circle that goes through the three points you click.

#### Tangent Circle {#sketch.circle_tangent icon=circle-tangent}

Draws a circle that touches three lines. Click the lines.

#### Ellipse {#sketch.ellipse icon=ellipse}

Draws an ellipse. Click the center, the end of one axis, and a point for the other width.

#### Three Point Arc {#sketch.arc3 icon=arc-3-point}

Draws an arc through three points. Click the start, the end, and a point between them.

#### Tangent Arc {#sketch.arc_tangent icon=arc-tangent}

Continues a line or an arc smoothly. Click its end, then where the new arc ends.

#### Center Point Arc {#sketch.arc icon=arc}

Draws an arc around a center. Click the center, the start and the end.

#### Two Point Rectangle {#sketch.rect icon=rectangle}

Draws a rectangle. Click two opposite corners.

#### Three Point Rectangle {#sketch.rect_three_point icon=rectangle-three-point}

Draws a rectangle at any angle. Click both ends of one side, then a point on the opposite side.

#### Two Point Center Rectangle {#sketch.rect_center icon=rectangle-center}

Draws a rectangle around its center. Click the center, then a corner.

#### Three Point Center Rectangle {#sketch.rect_center_three_point icon=rectangle-center-three-point}

Draws a rectangle around its center at any angle. Click the center, the middle of one side, then a point on the side next to it.

#### Center to Center Slot {#sketch.slot icon=slot}

Draws a long hole with round ends. Click the centers of both ends, then a point on the side.

#### Overall Slot {#sketch.slot_overall icon=slot-overall}

Draws a slot by its full length. Click both outer ends, then a point on the side.

#### Center Point Slot {#sketch.slot_center icon=slot-center}

Draws a slot around its middle. Click the middle, the center of one end, then a point on the side.

#### Three Point Arc Slot {#sketch.slot_arc_three_point icon=slot-arc-three-point}

Draws a bent slot along an arc. Click the centers of both ends, a point on the arc between them, then a point on the side.

#### Center Point Arc Slot {#sketch.slot_arc_center icon=slot-arc-center}

Draws a bent slot around a center. Click the center of the arc, the centers of both ends, then a point on the side.

#### Polygon {#sketch.polygon icon=polygon}

Draws a shape with 3 to 120 equal sides. Type the number of sides, then click the center and a corner.

Choose **circumscribed** to click the middle of a side instead of a corner.

#### Point {#sketch.point icon=sketch-point}

Marks a place in the sketch. Click where the point goes.

[Hole](#holeButton) and [At Points](#sketchPatternButton) can use the points of a sketch.

#### Snaps {#sketch.snaps icon=sketch-snaps}

Sets the places that the pointer snaps to while you draw.

Switch off **Snap while drawing**, or only some places:

- **Corners, ends and points**, and the center point of the sketch
- **Midpoints of lines**
- **Centers of circles and arcs**
- **Quadrants of circles and arcs:** their right, top, left and bottom
- **Intersections** of two curves
- **Anywhere on a curve**
- **Also on edges of the model:** the same places there. Drawing from one adds its edge to the sketch, as [Project Geometry](#sketch.project) does.

Click **OK**. The choice stays for the next sketches.

#### Text {#sketch.text icon=sketch-text}

Adds text to the sketch. Click where the text starts, then set the text, font, height and angle.

Double-click the text to change it. Use [Emboss](#embossButton) to raise or engrave it.

#### Project Geometry {#sketch.project icon=project-edge}

Uses edges of the model, a whole face, an axis, a plane, the origin or a work point in the sketch.

Click a face, away from its edges, to add all of its edges at once. Click close to an edge to add only that one. What the click would add lights up first.

While the tool is on, the planes and axes of the model show as dash-dotted lines, and points as small circles. Their name shows at the pointer. You can also click them in the model browser, under Origin or in the list of features. This helps when an edge lies at the same place. The browser takes nothing else until you choose another tool.

- **A plane** gives the line where it crosses the sketch. A plane that is parallel to the sketch gives nothing.
- **An axis** gives a line, or a point when it stands upright on the sketch.
- **The center point and work points** give a point.

These lines have no ends. Use them for dimensions, for constraints such as Coincident and Symmetric, and as the mirror line. Work features that come after the sketch in the model browser can't be used.

The sketch follows when the model changes. The lines are only references, so a projected circle cuts no hole. Draw on them to cut or add material.

#### Insert Picture {#sketch.insert_picture icon=insert-picture}

Puts a photo or a scan under the sketch, so that you can trace it. Choose the file, then its width and place.

The picture stands on a construction line, its lower edge. Drag that line to move or turn the picture. To set its exact width, give that line a size with [Dimension](#sketch.dimension). Double-click the lower edge to change how strongly the picture shows. Delete the line to remove the picture.

The picture is saved in the document, without the place and camera details that photos often hold. It shows only while the sketch is open.

#### Insert Drawing {#sketch.insert_drawing icon=insert-drawing}

Adds the lines and curves of a DXF, SVG or PDF file to the sketch. Choose the file, its units, the layers and the place.

Ends that meet are joined, so closed outlines can be extruded straight away. Lines, polylines, circles, arcs, ellipses, splines and points are read. Text, dimensions and hatches are left out, and a message says how many.

Layers whose names sound like a border, a title, texts, center lines or dimensions are not checked, and a note names them. Check them if you need them.

Of a PDF file you choose the page. Only lines that a program drew can be read, not a scanned page, which is a picture.

A drawing with more than 800 circles and arcs is fixed in place, because it is too large to move.

#### Construction {#sketch.construction icon=construction-line}

Turns the selected curves into dashed helper lines, or draws new ones that way. Helper lines are not part of the profile.

#### Centerline {#sketch.centerline icon=centerline}

Turns the selected lines into centerlines, or draws new ones that way.

A centerline is not part of the profile, and [Revolve](#revolveButton) uses it as the axis.

### Change a sketch {#sketch-change}

With no tool active, click curves, points or constraint signs to select them. Each click adds or removes one. Drag a box to select every curve that lies completely inside it, and drag a point to move it. Press **Delete** to remove the selection.

#### Select {#sketch.select tablet.drawing_select icon=select}

Puts the tool away, so that a tap or click selects things and a drag moves them.

In Desktop mode, press **Esc** instead.

#### Sketch Fillet {#sketch.fillet icon=sketch-fillet}

Rounds a corner where two lines meet. Type the radius, then click each corner.

#### Sketch Chamfer {#sketch.chamfer icon=sketch-chamfer}

Cuts off a corner where two lines meet. Type the distance, then click each corner.

#### Trim {#sketch.trim icon=trim}

Removes the piece of a curve that you click, up to the next curves.

#### Extend {#sketch.extend icon=extend}

Lengthens a line or arc to the next curve, at the end you click.

#### Split {#sketch.split icon=split}

Cuts a line or arc in two where you click.

#### Move / Copy {#sketch.move icon=move}

Shifts the selected curves, or a copy of them, by the distances you type.

Select the curves first.

#### Rotate / Scale {#sketch.rotate icon=rotate}

Turns and resizes the selected curves, or a copy of them.

Select the curves first.

#### Offset {#sketch.offset icon=offset}

Draws the selected connected curves again at a distance. A negative distance goes inwards.

Select the curves first.

#### Rectangular Sketch Pattern {#sketch.pattern_rect icon=sketch-pattern-rect}

Repeats the selected curves in rows and columns.

Select the curves first.

#### Circular Sketch Pattern {#sketch.pattern_circ icon=sketch-pattern-circ}

Repeats the selected curves around a center.

Select the curves first.

#### Sketch Mirror {#sketch.mirror icon=sketch-mirror}

Mirrors the selected curves across a line. Select the mirror line last.

#### Delete {#sketch.delete icon=delete}

Removes the selected curves, points or constraints from the sketch.

In Desktop mode, press **Delete**.

#### Insert Points {#sketch.insert_points icon=insert-points}

Adds points from an Excel or CSV file, as single points, joined by lines, or as a smooth curve.

Put X in the first column and Y in the second, one point in each row. The unit, such as **mm** or **in**, can stand in the first cell. Without one, the numbers are millimeters. The columns may have the headings **X** and **Y**.

#### Mesh Section {#sketch.mesh_section icon=mesh-section}

Draws where the plane of the sketch cuts a mesh, as lines, arcs and circles.

Set how far they may be from the mesh. A larger value gives fewer and longer curves.

#### Stretch {#sketch.stretch icon=sketch-stretch}

Moves what is selected, and the lines that join it to the rest get longer or shorter.

Drag a box around the part that moves, or click its points. Sizes between the moved part and the rest take their new value.

#### Slice Graphics {#sketch.slice icon=sketch-slice}

Leaves out the part of the model that lies in front of the sketch, so that you can see into it. Press **F7**, and again to show it.

Only the view changes, not the model. Finishing the sketch shows everything again.

#### Keep Relations {#sketch.keep_relations icon=keep-relations}

Keeps the drawing in shape while you drag a point, also where it has no constraints.

Lines that are level, upright, parallel or square stay so, and tangent, concentric and equal curves too. The sketch stores nothing of this, so you can draw freely again when it is off.

#### Show Open Ends {#sketch.open_ends icon=open-ends}

Puts a red ring around every place where the outline is not closed. Click it again to take the rings away.

An outline must be closed before it can become a solid. A ring goes away as soon as the end meets another curve.

#### Check Profile {#sketch.check_profile icon=check-profile}

Finds what may keep a sketch from becoming a solid, and closes small gaps.

The panel lists gaps, open ends, curves that lie on each other, and curves that cross. Click a line of the list to see the place in the sketch. **Largest gap** says how far apart two ends may be to count as a gap. Construction lines are left out.

**Close Gaps** joins the ends with a constraint. The panel says before how many gaps it closes and how far the points move. It never moves a point further than the largest gap. When three ends lie close together, join them yourself with [Coincident](#sketch.coincident).

Crossings can be intended, because Extrude lets you choose the areas between the curves.

### Sizes and constraints {#sketch-constrain}

Constraints keep a relation true while you change the sketch. In Desktop mode, click the constraint and then the items, or select the items first. After the first way, the constraint stays on for the next items until you press **Esc**. In Tablet mode, select the items first.

**Colors:** a curve is blue while it can still move or change its size. It turns dark, or white on a dark background, as soon as its place and size are fixed. The status bar says how many dimensions or constraints are still needed, and **Fully Constrained** when nothing can move any more. You can extrude a sketch either way.

The signs beside the curves are the icons of the constraint buttons. Click a sign to select its constraint, and press **Delete** to remove it.

To hold a sketch in place, attach it to the center point, the axes or projected edges, or use [Fix](#sketch.fix).

#### Dimension {#sketch.dimension icon=dimension}

Sets a size. Click what to measure, click where the size goes, type it and press **Enter**.

In Tablet mode, select what to measure first. To measure between two things, click both first. **Esc** keeps the size as it is.

For a slanted line or two points, the place you click decides what is measured: above or below gives the width, beside gives the height, and elsewhere gives the straight length. Drag a size to move it.

You can dimension a line, a circle, an arc, two points, two lines, or a point and a line. The origin counts as a point. A circle gets its diameter and an arc its radius. From a [centerline](#sketch.centerline), the size is the diameter of the turned part. Double-click a dimension to change it.

**Make a size follow another one:** while the box for the size is open, click another dimension. Its name, such as `d5`, goes into the box, and every dimension shows its name. Leave it at that for an equal size, or type a formula such as `d5 / 2 + 3`. When the first size changes, the other one follows. Rest the pointer on a dimension to read its name and formula. Formulas can also use your [parameters](#parametersButton).

**The first dimension sets the scale:** when you give a sketch its first dimension, the whole sketch grows or shrinks with it and keeps its shape. This happens only in a part without solids, for a length and not for an angle. Projected and fixed geometry stays as it is. You can turn it off in the [Application Options](#optionsButton), on the page **Sketch**.

Two sizes cannot follow each other in a circle. When you delete a dimension that others use, they keep their present size.

#### Auto Dimension {#sketch.auto_dimension icon=sketch-auto-dimension}

Adds the constraints and sizes that a sketch still needs, so that nothing in it can move by accident.

Select curves first to do only those. In the panel, choose whether to add dimensions, constraints, or both. **Place from the center point** also fixes where the sketch lies. The sizes take their present value. Double-click one to change it.

#### Driven Dimension {#sketch.driven icon=driven-dimension}

Makes the selected dimensions only show a size, in brackets, or adds new ones that way. They follow the sketch and do not hold it.

A dimension becomes driven by itself when the other constraints already set its size.

#### Fix Conflict {#sketch.fix_conflict icon=fix-conflict}

Shows which constraints contradict each other, and lets you choose what gives way.

When a new size or constraint does not fit, the sketch stays as it was and a red **Conflict — Fix** button appears in the status bar. Click it. The constraints that cannot all hold are marked in red, with your last change chosen. Delete one of them, or make a dimension [driven](#sketch.driven), so that it only shows the size. **Cancel** changes nothing.

#### Show Constraints {#sketch.show_constraints icon=constraints-show}

Shows the small signs of the constraints in the sketch. Press **F8**.

Click a sign and press **Delete** to remove its constraint.

#### Hide Constraints {#sketch.hide_constraints icon=constraints-hide}

Hides the signs of the constraints, so that a full sketch is easier to read. Press **F9**. The constraints still hold.

#### Coincident {#sketch.coincident icon=coincident}

Joins two points, or puts a point on a curve.

#### Collinear {#sketch.collinear icon=collinear}

Puts two or more lines on one straight line.

#### Concentric {#sketch.concentric icon=concentric}

Gives two circles or arcs the same center.

#### Fix {#sketch.fix icon=fix-point}

Keeps a point or curve where it is.

#### Parallel {#sketch.parallel icon=parallel}

Makes two lines run in the same direction.

#### Perpendicular {#sketch.perp icon=perpendicular}

Makes two lines meet at a right angle.

#### Horizontal {#sketch.horiz icon=horizontal}

Makes a line level, or puts two points at the same height.

#### Vertical {#sketch.vert icon=vertical}

Makes a line upright, or puts two points above each other.

#### Tangent {#sketch.tangent icon=tangent}

Makes a circle or arc touch a line or another circle or arc smoothly.

#### Symmetric {#sketch.symmetric icon=symmetric}

Keeps two items at the same distance on both sides of a line.

Click two points, two lines or two circles, then the line between them.

#### Equal {#sketch.equal icon=equal}

Gives two lines the same length, or two circles or arcs the same radius.

#### Midpoint {#sketch.midpoint icon=sketch-midpoint}

Puts a point in the middle of a line. Click the point, then the line.

## 3D Model tab {#modeling}

Commands in the **3D Model** tab create bodies or change them. Every step is added to the [history](#history) in the model browser, where you can change it later.

### Curves in space {#space-sketches}

A flat sketch stays in its plane. These curves don't, so they suit bent tubes, wires, grips and other shapes that turn in every direction.

Each one is a step in the [history](#history) and follows the model. Use it as the path or guide rail of a [Sweep](#sweepButton), as a guide rail or centerline of a [Loft](#loftButton), as the path of a [pattern](#pathPatternButton), or fill it with a [Patch](#patchButton).

#### 3D Sketch {#sketch3dButton sketch.space icon=sketch-3d}

Draws lines and curves through points anywhere in space.

1. Click **3D Sketch**. Choose lines or a spline at the top of the panel.
2. Click in the 3D view. A click on a body lands on it, and a click on an edge or a corner stays attached to it. A click in empty space lands on the plane that you choose in the panel, through the last point.
3. For an exact place, type X, Y and Z and click **Add Point**. The distances count from the last point unless you turn that off.
4. Click the first point of a spline again to close it. **Start Somewhere Else** begins a new line.

To change the sketch, choose **Select and change**. Then click points and lines in the view or in the list.

- One point: type its place, drag its arrows, or let it stay in place. Where two straight lines meet, a radius rounds the corner.
- Lines: choose a constraint and click **Add Constraint**. With two lines, the second one follows the first.
- **Smooth join**, with a spline and a line: the spline leaves the line without a corner.
- A length or an angle: select it in the list to type its value. Formulas work too.

**Undo the Last Step** takes back single steps while the panel is open.

#### Helical Curve {#helixCurveButton sketch.helix icon=helix-curve}

Adds a line that winds around an axis, for springs, threads and coiled tubes.

Choose the axis, the radius, and two of pitch, turns and height. **Taper** makes the winding wider, or narrower with a negative angle.

To make a solid, sweep a profile along it. [Coil](#coilButton) does both in one step.

#### Project to Surface {#projectSurfaceButton sketch.project_surface icon=project-surface}

Lays the lines of a sketch on the faces of a body.

Select the sketch, and a whole body or some of its faces. The lines go straight out of the sketch and stop at the first face. **Choose the direction** sends them another way. With **The shortest way**, each point goes to the nearest place on the faces.

#### Intersection Curve {#intersectionCurveButton sketch.crossing icon=intersection-curve}

Adds the line where two shapes cross.

- **Body and plane**, with an offset from the plane. Instead of the whole body you can choose some of its faces.
- **Two bodies**, which stay as they are.
- **Two sketches** that lie in different planes. The line looks like the first sketch from one side and like the second one from the other side.

#### Bridge Curve {#bridgeCurveButton sketch.bridge icon=bridge-curve}

Joins two edges or sketch lines with one smooth curve.

Select an edge, or a sketch, for each side. The curve joins the ends that are nearest to each other. **Leaves at** and **Arrives at** move it along the lines, and **Leave the other way** turns it around there. A higher tension keeps it longer in its first direction. The curve can be the path of a sweep or pipe, or a rail of a loft.

### Create solids {#create}

Extrude, Revolve, Sweep and Coil ask for the **Result**: make a new solid, join it to a body, cut it from a body, keep only the overlap with a body, or make a surface.

Without a sketch to use, these commands and Emboss start one: click a flat face or a plane, draw the shape, and click **Finish Sketch**. The command then goes on.

Click the closed areas of the sketch that you want to use, one or several. A sketch with a single area is taken without a click.

#### Box {#boxButton add:box icon=box}

Draws a block from its center, on a flat face or a plane.

Click a flat face or a plane, click the center, and click a corner or type the width and height. Then drag the arrow or type how tall the block is, and click **OK**. On a body, the block joins it.

#### Cylinder {#cylinderButton add:cylinder icon=cylinder}

Draws a cylinder from its center, on a flat face or a plane.

Click a flat face or a plane, click the center, and click a point on the circle or type the diameter. Then drag the arrow or type how tall the cylinder is, and click **OK**. Pull the arrow into a body to drill it.

#### Sphere {#add:sphere icon=sphere}

Adds a ball beside the model. It is in the **Add** menu of Tablet mode.

#### Extrude {#extrudeButton mini.model.extrude model.extrude edit.extrude edit.extrude_sketch icon=extrude}

Pulls areas of a sketch into a solid. With a flat face selected and no sketch to use, it starts a sketch on that face.

- **Direction:** out of the sketch plane, into it, half each way, or a distance for each way. Dragging the arrow past the sketch turns it around.
- **Extents:** a distance, through everything, to the next face, or to a face you choose.
- **Result:** for a sketch on a face, pulling out joins and pushing in cuts, until you choose a result yourself.
- **Taper:** a positive angle makes the shape narrower towards its end.
- **Start:** at the sketch, at a distance from it, or at a face that is parallel to it, also of another body. The shape follows that face when it moves.
- **Thin wall along the lines:** makes a wall of even thickness instead of a full body. It goes outside, inside or half to each side, and also along an open line. A thin wall has no taper.

To move a face instead, use [Direct](#directEditButton).

See it done step by step: [Sketch and extrude - shaft key](#example-002), [Symmetric extrusion and centered hole - bushing](#example-014).

#### Revolve {#revolveButton model.revolve icon=revolve}

Turns areas of a sketch around one of its axes or lines, up to 360°.

It starts with a centerline of the sketch, or else with an axis that does not run through the profile. Drag the round arrow or type the angle.

See it done step by step: [Revolve, hole and pattern - coupling flange](#example-004), [Revolve with a recess - mating flange](#example-005).

#### Sweep {#sweepButton model.sweep icon=sweep}

Moves areas of a sketch along a path. The path is an open sketch, a [curve in space](#space-sketches) or a chain of edges.

- **Twist:** turns the profile from the start of the path to its end. More than one full turn is possible.
- **Taper:** makes the profile narrower towards the end, or wider with a negative angle.
- **Size and twist: From a table** changes both along the path. Each row holds for one place, from 0 % at the profile to 100 % at the end. In between, the shape changes smoothly, or evenly with **Straight between the rows**.
- **Guide rail:** a second line beside the path. The same side of the profile always points to it. With **Grow with the distance to the rail**, the profile also gets larger where the rail moves away from the path.

A twist, a taper or a table needs a path without sharp corners. A guide rail can't be used together with them, and it must reach from one end of the path to the other.

#### Loft {#loftButton model.loft icon=loft}

Blends two or more sketches or flat faces into one solid, in the order of the list.

Drag the sketches in the list to change the order. Another sketch can guide the shape as a centerline.

- **Guide rails:** lines that the sides follow from the first section to the last one. Draw each as an open sketch that touches every section, then tick it in the list. The side between two rails moves along with them.
- **Begin at a face** and **End at a face:** click a flat face without holes. The loft begins or ends at its outline, so it can bridge two bodies without a sketch. With **Smooth from the face**, the sides go on from the faces around it, also when those lean or are round.
- **First section** and **Last section:** choose **At a right angle** to let the sides of a sketch leave the end straight. **Strength** sets how far this reaches. At a section that is a single point, it makes a rounded tip like a dome.
- **Match Points:** says which points of the sections belong together, for example to take a twist out. Click the line of a section to put the point there. It snaps to corners and to the middle of a side.

Guide rails and these ends work for smooth solids, and not together with a centerline. In a part without a sketch and with no more than one body, it makes a solid between two circles.

#### Rib {#ribButton model.rib icon=rib}

Adds a thin supporting wall from an open sketch line.

It grows within the plane of the sketch, or out of it at a right angle. A rib that grows out of the sketch can have a **Draft angle**, which makes it wider away from the sketch, so that a molded part comes out of its mold.

Without a sketch, it adds a straight wall that stands on a flat face.

#### Coil {#coilButton model.coil icon=coil}

Winds a sketch around an axis, for example for a spring. It needs a sketch.

Under **Method**, choose which two sizes you know: pitch and turns, turns and height, or pitch and height. The height counts between the middles of the first and the last profile. **Spiral** winds outwards in one plane, by the pitch with every turn.

**Flat at the start** and **Flat at the end** add turns that lie flat, like those of a ground spring. The rise fades out over the transition angle, and then the coil goes on level over the flat angle.

#### Emboss {#embossButton model.emboss icon=emboss}

Raises or engraves a sketch or text on a flat or round face. It needs a sketch.

On a flat face, a **Taper** makes the shape smaller away from the face.

#### From Drawing {#partFromDrawingButton model.from_drawing icon=part-from-drawing}

Makes a part from its views in a flat drawing. Draw the views in one sketch, or insert a DXF, SVG or PDF file into it, and leave a gap between them.

1. Click **From Drawing** and choose the sketch. The picture in the panel numbers the views.
2. Choose the **Projection** and check which side each view shows.
3. Say what the lines inside a view are. By default, circles are holes.

Views that belong together must have the same size and be in line. Otherwise a message names both sizes, and no part is made. Delete the border of the sheet from the sketch first.

Each view becomes a sketch on its side of the part, and the part is what all views have in common. A pocket that no outline shows is not in it. Add that with the usual commands, and change the part with its sketches.

#### Derive {#deriveButton model.derive icon=derive}

Takes over bodies, sketches or parameters of another document, and follows them when they change there.

1. Choose the file. If it has a [Table of Sizes](#configurationsButton), choose the version.
2. Tick what you need under **Bodies**, **Sketches** and **Parameters**, and choose **OK**.
3. Use it like your own: cut into the body, extrude the sketch, or write the parameter in a formula.

This keeps parts in step that belong together, such as a cover and its housing, or several parts with the same width.

- When the other file has changed, choose [Update Parts](#updateComponentsButton). When you open the document, a message names what has changed.
- What was derived can only be changed in its own file. Right-click it in the browser and choose **Open Part**.
- A parameter whose name is taken here gets the name of the file behind its own.
- Two files cannot derive from each other.

### Freeform shapes {#freeform}

A form is a smooth body, such as a grip or a housing with soft curves. It starts as a simple shape, and you pull its faces and edges until it is right. The surface stays smooth by itself. A form is a step in the history like any other, so you can drill, shell, round or combine it afterwards.

#### Form {#formButton model.form icon=form}

Adds a smooth body to start from.

1. Choose a box, cylinder, sphere, ring or flat sheet, and enter its sizes.
2. Enter how many faces it has in each direction. Start with few: they are easier to keep smooth, and you can add more later.
3. Click **OK**. A flat sheet has no volume until you extrude it or thicken it.

**Start with** also has forms that follow something you made: an **Extrusion**, **Revolution** or **Sweep** of a sketch, a **Loft** through several sketches, or a **Mesh**. Corners of the sketch stay sharp. The form does not follow later changes of the sketch or mesh.

#### Edit Form {#editFormButton model.edit_form icon=edit-form}

Changes the shape of a form. Double-clicking the form in the model browser does the same.

1. Select faces or edges of the form. Several at once move together. Near corners, a face can be drawn as four small ones. They count as one, and so do the lines between them.
2. Choose what to do:
   - **Move** pulls them to another place, and turns or scales them. You can also drag them in the 3D view.
   - **Extrude** pulls faces out and adds new faces around them, for a handle or a leg.
   - **Add edge loop** cuts a row of faces in two, through the selected edge.
   - **Sharpen edges** and **Smooth edges** set where the surface has an edge.
   - **Delete faces** opens the form. It is a sheet without volume then.
   - **Divide faces** makes four faces from each selected one, or from all of them when none is selected. This gives finer control.
   - **Bridge** connects two openings, or two groups of faces, with new faces. Both sides need the same number of edges.
   - **Fill hole** closes the opening at each selected edge.
   - **Weld edges** joins two openings edge to edge. They meet halfway.
   - **Merge to a point** shrinks each selected edge or face to one point.
   - **Slide edges**, **Flatten** and **Straighten edges** even the shape out.
   - **Pull to a face** and **Match an edge** fit the form to another body. That body has to be above the form in the model browser.
   - **Freeze** keeps parts of the form from changing, until you choose **Unfreeze**.
   - **Symmetry** keeps both halves alike in every later change.
3. **Same on the other side** makes the change on both sides of the middle, so that the form stays symmetric.
4. Click **OK**, or **+** to make the next change right away.

**Good to know**: Shell can open a form anywhere while the rest of it has no sharp edge. Later steps that hold on to faces of the form, such as a hole, may need new picks after you add or delete faces.

#### Connect Faces {#connectFacesButton model.connect_faces icon=connect-faces}

Suggests a shape that joins two or more faces, of one body or of several. The faces can be flat, or the outside of round parts.

Select the faces, and the bodies to avoid, such as screws or a motor. Then try the shapes and the amount of material until one fits. The result is a new body. Use **Combine** to join it with the others.

The shapes do not know the loads. Check their strength on the **Simulate** tab.

### Refine a solid {#modify}

#### Hole {#holeButton mini.model.hole model.hole icon=hole}

Drills a hole into a flat or a round face, or at every point of a sketch.

1. Click the place on a flat face, or on the outside of a round one. Click again to move the hole. On a round face, the hole points at the axis, **Angle around the axis** turns it, and the first offset moves it along the axis from the middle of the face.
2. Click one or two straight edges to give the distances from them, or a round edge to put the hole at its center. Type the distances, or drag their arrows.
3. Under **Hole**, choose what it is for, and under **Seat**, what the head of the screw needs.

The kinds of holes are:

- **Simple:** any diameter.
- **Clearance for a screw:** choose the fastener, its size and a close, normal or loose fit. The diameter follows ISO 273 or ASME B18.2.8. The seat gets the size that the head needs.
- **Tapped:** choose the standard, the size and the class. Spark Designer drills the hole for that thread: 6.75 mm for M8. **Own values** takes any diameter and pitch. The 3D view draws the thread on the wall of the hole, and the solid stays smooth. Check **Cut the thread into the solid** to model it. Cut threads make the model slower, so keep them for parts that you 3D print.
- **Tapped for a pipe:** NPT or Rc threads. The hole gets narrower by 1 in 16. The 3D view shows the thread, but it can't be cut into the solid.

The seat is a counterbore, a countersink or a spotface. The depth of a hole with a spotface counts from the bottom of the spotface.

To drill several holes at once, draw a sketch with points and set **Place** to **At the points of a sketch**.

See it done step by step: [Hole, slot and mirror - bearing housing base](#example-012), [Clearance holes and rounded edges - bearing housing cap](#example-013).

#### Fillet {#filletButton mini.model.fillet model.fillet edit.fillet icon=fillet}

Rounds edges, or a whole face between two others. Select one or more edges, or a face to use all its edges.

- **Radius** gives the same radius everywhere. Tick **Change the radius along the edge** for another one at the end, and **Another radius in between** for a third one at any place of the edge.
- **Width** keeps the rounded face equally wide where the angle between the two faces changes. The radius then follows from the angle.
- **Smooth curvature (G2)** lets the rounding go on evenly from the faces beside it. Reflections run over it without a step, as on the housing of a phone. It has one radius for all edges. It cannot go around a corner where three selected edges meet.
- **Add edge set 2** and so on give other edges a radius of their own in the same command.
- **All rounds** takes every outer edge of the body, and **All fillets** every inner corner. Edges that come later in front of this step are rounded too.

**Full round** replaces a face by a rounding that touches the faces on both sides, such as the top of a rib. Click the face on one side, the face to round and the face on the other side. The radius follows from the distance between the sides.

#### Chamfer {#chamferButton mini.model.chamfer model.chamfer edit.chamfer icon=chamfer}

Bevels one or more edges. A face stands for all of its edges.

Set one distance, two distances, or a distance and an angle. With **Only a part of one straight edge**, the chamfer begins at a distance from the end and has a length of its own.

See it done step by step: [Chamfer and cut - shaft with a keyway](#example-003).

#### Shell {#shellButton model.shell edit.shell icon=shell}

Hollows a body out and leaves the selected faces open.

The walls go inside the shape, outside, or to both sides with a thickness for each. Tick **Another thickness for some faces** to give the walls at some faces a thickness of their own. Walls around two holes must not overlap, so keep them thinner than half the gap between the holes. Parts of a body that are too narrow for two walls, such as the teeth of a gear, stay full.

Use Shell before you round small details. Fillets on grooves or teeth can keep it from finding the walls.

#### Draft {#draftButton model.draft icon=draft}

Tilts side faces by an angle, so that a molded part comes out of its mold. Select one or more faces.

- **From the base of the body:** the faces keep their size at the lowest place along the pull direction, and get smaller from there.
- **From a plane:** the faces keep their size at a plane, a work plane or a flat face, which you can move by an offset.
- **Both sides of a parting plane:** the body gets smaller on both sides of the plane, for a mold that opens in the middle. The side behind the plane can have an angle of its own.

#### Tilt Face {#edit.tilt_face icon=tilt-face}

Turns a flat face about its middle by an angle. It is in the list of a selected face in Tablet mode.

Drag one of the round arrows, or tap its value and type the angle.

#### Thread {#threadButton model.thread icon=thread}

Notes a standard thread on a round face.

Choose the standard, the size and the class. Spark Designer starts with the size that fits the face: M8 for a hole of 6.8 mm. The thread covers the full length, or a length from one end. **Own values** takes any pitch. Drawings write the size and the class, such as `M8x1.25-6H`.

The 3D view draws the thread on the face, and the solid stays smooth. Turn on **Cut the thread into the solid** to model it.

#### Press Pull {#pressPullButton model.press_pull mini.model.press_pull icon=push-pull}

Pulls a face, and changes the size that it comes from.

1. Select a face and start Press Pull, or press `Q`.
2. Drag the arrow, or type the distance or the new size.

Spark Designer finds what holds the face: the distance of an extrusion, the diameter of a hole, the radius of a fillet, or a dimension in the sketch. The panel says what changes, and from which size to which. The history gets no new step. A size with a formula keeps it, and the pull is added to it.

A face that no single size holds, such as one of an imported part, is moved in a new step, as with **Direct**. Set **Change** to **Only the face** to do so for any face. Several faces also move this way.

On an edge, Press Pull opens **Fillet**.

#### Direct {#directEditButton model.offset_face mini.model.offset_face edit.offset icon=offset-face}

Moves, turns, resizes, aligns or copies faces of any solid, also of an imported one. Fillets and faces beside them follow.

Select faces, start the command, and choose the change. Drag an arrow or type the value. **Move Face** in the small toolbar beside a selected face does the same. A negative distance pushes a face in. The boxes below let faces in the same plane, around the same axis, of the same size or on the mirrored side change too.

#### Delete Face {#deleteFaceButton model.delete_heal tablet.delete_face icon=delete-face}

Removes the selected faces and closes the gap. Use it to take away a hole or a fillet.

The faces around the gap have to meet when they are lengthened. That is why a pocket or a boss needs all of its faces selected, and why the side of a plain box cannot be deleted. Spark Designer then says so and leaves the body as it is.

#### Split Face {#splitFaceButton model.split_face icon=split-face}

Divides faces at a plane, a flat face or the lines of a sketch. The body keeps its shape.

Use it to draft or move only a part of a face, or to load only a part of it in a study. A single open line in a sketch is lengthened across the face. Closed shapes cut out their own outline.

#### Slot {#cutSlotButton model.slot icon=cut-slot}

Cuts slots into a flat face, or along the lines of a sketch.

1. Click the place on a flat face, then type the length and turn the slot. Drag the arrows to move it or to set its depth.
2. Or draw a sketch with lines, arcs or circles and set **Place** to **Along the lines of a sketch**. Every line becomes a slot with round ends.
3. Choose **Plain**, **Wide at the top** for the head of a screw, or **T-slot** for a sliding nut.

The length counts between the centers of the round ends. Slots do not follow splines.

#### Rule Fillet {#ruleFilletButton model.rule_fillet icon=rule-fillet}

Rounds every edge that fits a rule. Edges that an earlier step gets later are rounded too.

- **Round** takes all edges of a body, the edges of chosen faces, or the edges that chosen features made.
- **Edges** leaves only the outer or only the inner corners.
- **Direction** leaves only the straight edges along X, Y or Z.

All edges get the same radius. If one of them has no room for it, the command says so and rounds none.

#### Mark {#markButton model.mark icon=mark}

Draws the lines of a sketch on faces, such as for a laser or a milling cutter that engraves.

Draw the sketch in front of the faces and select them. The lines are projected at a right angle to the sketch. The body keeps its volume. Lines may end inside a face, and closed ones divide it.

#### Finish {#finishButton model.finish icon=finish}

Notes how a body or some of its faces are treated, such as painted or plated, and shows its color.

Choose the process, and describe it if you like, such as `RAL 5015, matte`. The coating thickness is a note: the shape and the weight stay the same. When a later step divides a face, all its pieces keep the finish. Photorealistic pictures in the Render tab do not show these colors.

#### Decal {#decalButton model.decal icon=decal}

Puts a picture or a logo on a face. It wraps around round faces, and shows in assemblies and photorealistic pictures.

Choose a PNG or JPEG file and click the face. Drag the arrows to move the picture or to change its width. Add further faces when it should reach onto them. See-through parts of a PNG file stay see-through. The picture becomes part of the document, without the place and the camera that a photo may name.

#### Grill {#grillButton model.grill icon=grill}

Cuts an opening for air into a wall, with ribs across it.

1. Draw the border as a closed sketch on the wall. Draw the ribs, and the spars that cross them, as open lines in sketches of their own on the same plane.
2. Start the command, select the area of the border, and check the sketches under **Ribs along** and **Spars along**.
3. Set their thickness. With a height of 0 they are as thick as the wall.

**Islands** are closed sketches whose area stays filled. A frame around the opening stands out from the wall. Every part must touch the border or another rib, or it would fall out.

### Change whole bodies {#bodies}

#### Combine {#combineButton model.combine icon=union}

Joins other bodies to one body, cuts them away from it, or keeps only the overlap.

#### Split Body {#splitBodyButton model.split_body icon=split-body}

Cuts a body in two at a plane, a flat face, a work plane or a sketch. Keep both halves or one.

#### Move Body {#moveBodyButton model.move_body edit.move_body icon=move-body}

Shifts a body in X, Y and Z, and turns it around an axis.

In Tablet mode, double-tap a body. Drag a straight arrow to shift it, or a round arrow to turn it.

#### Align {#alignButton model.align icon=align}

Moves a body so that one of its faces meets a face of another body, such as a pin in a hole.

1. Select a flat or round face of the body that moves.
2. Select the face to put it on. That body stays where it is.
3. Set a **Gap**, a **Turn** around the middle of the face, or **Turn it over**.

The centers of two flat faces come together. Two round faces get the same axis. The body follows when the other face moves later. To hold parts together in an assembly, use [joints](#jointButton) instead.

#### Copy Object {#copyObjectButton model.copy_object icon=copy-object}

Copies a body, or some of its faces as a surface. The copy follows when the original changes.

The copy lies on top of the original. Use [Move Body](#moveBodyButton) to shift it, or hide the original in the model browser.

#### Bend Part {#bendPartButton model.bend_part icon=bend-part}

Bends a finished body along a line of a sketch, such as a molded lever or a bar.

1. Draw a straight line across the flat side of the body, where the bend begins.
2. Start the command and set the radius and the angle, or give the length of the arc in place of one of them.
3. Bend down, bend the other side of the line, or put the line in the middle of the bend if you need to.

For sheet metal use [Fold](#sheetFoldButton), which also makes a flat pattern.

#### Scale Body {#scaleBodyButton model.scale_body edit.scale_body icon=scale}

Makes a body larger or smaller around a point.

#### Find Features {#findFeaturesButton model.find_features icon=find-features}

Turns an imported part, or a solid made from a 3D scan, into features that you can edit.

A STEP, IGES or BREP file holds only the finished shape. This command finds its extrusions, turned bodies, pockets, holes, fillets and chamfers, and builds the part again from them. It also finds even walls around one open face (Shell), bent pipes whose path stays in one plane (Sweep), and smooth shoulders between two round ends (Loft). Walls that all lean by the same angle become one extrusion with a taper.

1. Open the file and start the command. In Tablet mode it is in the **Tools** menu. With several parts, select one first.
2. A panel shows what was found, and how well the new part matches the original. **Cancel** leaves everything as it was.
3. Click **OK**. The features take the place of the import in the model browser. Double-click one to change it.

**Sizes that belong together**

- **Patterns**: equal holes, posts, pockets and spokes in rows or circles become one feature and a pattern or a mirror. Change the first one, and the others follow. To get more holes in a circle, change the number in the pattern.
- **Arms and blades**: a hub with blades or spokes becomes one blade and a pattern. To get more blades, change the number in the pattern.
- **Shared positions**: when holes sit in the middle of posts, both use the same parameter, such as `spacing_x`. Change it in [Parameters](#parametersButton), and both move.
- **Sketches**: shapes that are the same on both sides of the middle stay so, and one dimension sets the whole width. Equal ribs and fins share their height and thickness.

Whatever the command can't explain stays as a fixed shape at the start of the history, with the features that it found on top. The new history is one way to make the part, and may differ from how it was designed. Other free-form surfaces stay as they are. Threads that are cut into the solid come back as a [Coil](#coilButton), so you can change the sizes of the part or use Shell before the thread. Difficult parts take a minute or longer.

**Solids from a 3D scan**

After [Make Solid](#scanSolidButton), this is the last step from a scan to a normal part. The new sketches and features don't need the scan, and their sizes can be changed like those of any other part.

- **Round sizes**: a scan never measures quite right. A size such as 7.98 mm becomes 8 mm when the errors of the scan allow it. With inches, Spark Designer uses fractions. Compare important sizes with a caliper, because the real part may not have been made with round sizes.
- **How well it fits**: the panel says how far 98 % of the scan is from the new part at most. The scan stays in the document, so [Scan Deviation](#scanDeviationButton) can show the differences in color.
- The surfaces of the scan go away, unless another step needs them. **Undo** brings them back.

It works best on parts with flat and round faces, such as brackets, plates, flanges and shafts. Solids with many small flat faces, as sculpted castings have, stay a fixed shape for the most part, or nothing is found. Spark Designer doesn't try it with more than 300 faces.

A scan has to be fine enough for small faces: ten or more points across a hole or the end of a pin. If a small face is missing, correct the regions in [Find Regions](#findRegionsButton) and fit the surfaces again.

### Plastic parts {#plastic}

These commands add what the shells of a molded housing need: posts for screws, arms that snap in, a lip along the seam, and flat landings. Most of them shape two bodies in one step, so both halves always fit.

Before you start, hollow the part with [Shell](#shellButton) and cut it in two with [Split Body](#splitBodyButton). The flat face where the halves meet is the parting plane.

#### Boss {#bossButton model.boss icon=boss}

Adds posts for screws inside one or two shells, at the points of a sketch.

1. Draw a sketch in the parting plane, with a point for every screw.
2. Click **Boss**. Select the body that the screw goes through, and the body that holds the thread.
3. Select a **Screw**. It fills in the holes and the diameters, which you can change.
4. Set how the screw head sits, and how much **Material under the head** stays.

- The posts grow from the sketch until they meet the wall. The **Draft angle** makes them wider there.
- **Centering ring** puts a ring on one post that fits into the other one.
- **Ribs on each boss** adds small plates that hold the post upright.
- With one body only, choose whether its posts are for the screw head or for the thread.

The thread hole suits screws that form their own thread in plastic. Check the hole size against the data of the screw you buy.

#### Snap Fit {#snapFitButton model.snap_fit icon=snap-fit}

Adds springy arms to one shell that snap into the other one, at the points of a sketch.

1. Draw a sketch in the parting plane, with a point where the hook side of each arm is. Put it on the wall that the hook goes into.
2. Click **Snap Fit**. Select the body with the arms, and the body that they snap into.
3. Choose **Hook and groove**, or **Loop and hook**, where a window in the arm slips over a hook on the wall.
4. Set the sizes of the arm and the hook.

**Angle that holds** decides if the parts come apart again. At 90 degrees they stay shut. With 45 degrees they open when you pull. A thinner or longer arm bends more easily. Spark Designer does not check if the plastic survives the bending.

#### Lip {#lipButton model.lip icon=lip}

Adds a raised strip along the rim of a shell, and the groove for it in the other shell.

1. Click **Lip** and select the flat rim. The lip goes all the way around its opening. For only a part of it, select edges of the rim instead.
2. Select the body that lies on the rim. It gets the groove, wider and deeper by the **Clearance of the groove**.
3. Set the width and the height.

The rim must be flat. Choose **Groove** to sink the strip into the selected body instead.

#### Molded Part {#moldedPartButton model.molded_part icon=molded-part}

Turns a solid into a part with thin walls that takes further elements in any order.

1. Draw the outside of the part as one solid.
2. Click **Molded Part** and select the flat sides that stay open.
3. Set the **Wall thickness**.

Then add to it with [Element](#moldedElementButton).

#### Element {#moldedElementButton model.molded_element icon=molded-element}

Adds an element to a [Molded Part](#moldedPartButton), from a sketch or from a body. Say what it is for, and it finds its place by itself:

- An **outer shape** is hollowed together with the part.
- A **pocket** gets a wall around it.
- A **rib or post inside** ends at the walls.
- A **space that ribs leave free** makes room for a component.
- A **cutout** goes through walls and ribs.

It has no effect which one you add first. An element also goes in front of fillets and other features that finish the part.

#### Layup {#compositeButton model.composite icon=composite-layup}

Makes a composite part from layers of fiber cloth or tape on the faces of a mold or another body.

1. Click **Layup** and select the faces that the layers lie on. They must touch each other.
2. Choose the direction of **0 degrees**.
3. Set the material, thickness and angle of the first layer, and click **Add** for each further one. The list goes from the mold outwards.
4. For a layer that covers only a part, draw its closed outline in a sketch first and choose it as the **Outline**.

**Mirror** adds the same layers in the opposite order. The panel says if the layers are symmetric and balanced. If not, the part can warp or twist.

#### Ply Patterns {#plyPatternsButton model.ply_patterns icon=ply-patterns}

Lists the layers of a [Layup](#compositeButton) with their area and mass, and shows each one flat.

The fibers run from left to right. You can save the patterns as DXF for a cutter, and the list as a table.

A layer on a surface that curves both ways has to stretch. The list says how much, so that you can divide it into smaller pieces.

#### Rest {#restButton model.rest icon=rest}

Adds a flat landing on a wall that is curved or slanted, such as a seat for a button or a circuit board.

1. Draw the outline of the landing in a sketch at the height where it should be.
2. Click **Rest** and select the body.
3. Set the **Thickness**. If nothing is found, turn on **The wall is on the other side**.

**Hollow behind** opens the landing from the back, so that the wall has the same thickness everywhere. **Cut away what stands on the landing** clears the part of the wall above it.

#### Plastic Rule {#plasticRuleButton model.plastic_rule icon=plastic-rule}

Sets the wall thickness, the draft angle and the corner radius for a whole plastic part.

Choose a plastic to fill in the usual range of walls and the hole for a screw. Then set your own wall, draft and radius.

New bosses, snap fits, lips, rests, shells and drafts take their sizes from the rule and follow it when you change it. Features that you made before keep their own values. The rule is stored as [parameters](#parametersButton) whose names start with *Plastic*, and formulas can use them.

[Wall Thickness](#wallThicknessButton) and [Draft Analysis](#draftAnalysisButton) start with the limits of the rule, so they show where the part breaks it. The ranges are common guidelines. Ask your molder for the limits of your material.

### Parts for 3D printing {#printing-features}

These commands are in the group **3D Printing** of the 3D Model tab. They add shapes that a printer makes well without supports, and joints for parts that are put together after printing. Every size can be changed later, like that of any other feature.

Printers differ. Print a [Fit Coupon](#fitCouponButton) first, and use the **Clearance** that works on yours.

#### Teardrop Holes {#teardropButton model.teardrop icon=teardrop}

Gives holes that lie flat in the printer a roof of 45 degrees, so that they print without supports. The round part of the hole stays as it is.

1. Click **Teardrop**. Leave **All that lie flat in the printer**, or choose the walls of single holes.
2. Set which axis is **Up in the printer**.
3. Choose a **Pointed** roof, or one that is **Cut off level with the hole**. The second one takes less material away, and its short flat top still prints well.

Upright holes and holes below the **Smallest diameter** don't change.

#### Lightening {#lighteningButton model.lightening icon=lightening}

Cuts windows into a flat face, with webs between them, to save material and weight.

1. Click **Lightening** and select a flat face.
2. Choose squares, triangles or hexagons, and set their size and the material between them.
3. Set how much **Material along the border and holes** stays.

Windows at the border are cut off there, and very small ones are left out. With a **Depth** of 0 they go through the body. Lightening does not check the strength. Use a [study](#newStudyButton) for that.

#### Knurl {#knurlButton model.knurl icon=knurl}

Cuts a grip into the outside of a knob, a cap or a handle.

1. Click **Knurl** and select the round face.
2. Choose **Diamonds** or **Straight grooves**.
3. Set the distance **From groove to groove** and the **Depth**.

The diameter stays the same at the tips. A fine grip on a large part has thousands of small faces and takes some seconds. Spark Designer refuses a grip with more than 4,000 tips. Add the knurl last, because later changes to the part cut it again.

#### Edge Joint {#edgeJointButton model.edge_joint icon=edge-joint}

Joins two bodies along the straight lines of a sketch. The first body gets the tabs, and the other one the room for them, larger by the **Clearance**.

1. Draw a sketch on the face where the bodies meet, with a line along the middle of the joint.
2. Click **Edge Joint**. Select the body with the tabs, and the body that they go into.
3. Choose the type:
   - **Tab and slot**: single tabs, spread evenly along each line.
   - **Dovetail**: a rail that is wider at its end. The parts slide together along the line, and can't be pulled apart.
   - **Finger joint**: fingers and gaps in turn along the whole line.

With one body only, choose whether it gets the tabs or the slots.

#### Body Joint {#bodyJointButton model.body_joint icon=body-joint}

Joins two bodies where they meet, without a sketch. It suits boxes made of plates, and legs that stand on a plate.

1. Place the bodies so that they overlap at a corner, or so that one stands on a flat face of the other.
2. Click **Body Joint** and select the two bodies. The second one goes into the first one.
3. Choose **Fingers**, **Tabs**, **Dovetails** or a **Twist lock**, and how many there are.

The joint goes through the first body unless you set a **Depth**.

#### Twist Lock {#twistLockButton model.twist_lock icon=twist-lock}

Adds a post with lugs to one body and its socket to the other one. The post goes in straight and holds after a turn, like a camera lens.

1. Draw a sketch in the plane where the bodies meet, with a point for each lock.
2. Click **Twist Lock**. Select the body with the post, and the body with the socket.
3. Set the diameter, the number of lugs and the angle of the turn.

The socket is a pocket inside the body, so the body must be deeper than the post. With two or more locks between the same bodies, the parts can't turn. Use one.

#### Bolt Pocket {#boltPocketButton model.bolt_pocket icon=bolt-pocket}

Cuts a bolt hole and a pocket under it, for a T-bolt or a nut. The head slides in from the side.

The walls of the pocket keep the head from turning.

1. Draw a sketch on the face, with a point for each bolt.
2. Click **Bolt Pocket** and select the body.
3. Set the size of the bolt and of its head, and the **Material over the head**.
4. Set how far the **Pocket goes on to the side**, so that it reaches the outside of the part. **Turn the opening** changes the side.

#### Print Hinge {#printHingeButton model.print_hinge icon=print-hinge}

Adds a hinge that a 3D printer makes in one go, with the pin already inside.

Its halves are two bodies. Join each one to your part with [Combine](#combineButton).

1. Click **Print Hinge**. Place it freely or on a face.
2. Set the length, the number of knuckles and the sizes of the leaves and the pin.
3. Set the **Gap between the moving parts**. If the gap is too small, the printer fuses the halves.

Print it lying flat, as it is drawn, and bend it a few times to free it.

#### Split for Bed {#splitForBedButton model.split_for_bed icon=split-for-bed}

Cuts a body that is too large for the printer into even pieces, with holes for pins that line them up.

The pins are bodies of their own, to be printed too.

1. Click **Split for Bed** and select the body.
2. Set the room of your printer, and which axis of the body is **Up in the printer**. The panel shows the size of the body.
3. Set the diameter of the pins, or 0 for none.

Where the body is too thin for pins, the cut stays without them. Export the pieces one by one, or lay them out in your slicer. To cut at a place of your choice, use [Split Body](#splitBodyButton).

#### Fit Coupon {#fitCouponButton model.fit_coupon icon=fit-coupon}

Makes a small test plate with a row of holes or pegs, each a little larger than the one before.

The number beside each one is its difference from the **Diameter**.

1. Click **Fit Coupon** and choose **Holes** or **Pegs**.
2. Set the diameter that you want to test, the first difference and the step.
3. Print the plate and try it with the real bolt, pin or bearing.

If the hole marked +0.2 fits best, make such holes 0.2 mm larger on this printer, or use a clearance of 0.1 mm on every side.

### Work planes, axes and points {#work-features}

Work features are references for other commands. They appear in the model browser and in the 3D view, and [Visibility](#origin) hides them.

#### Work Plane {#workPlaneButton model.work_plane icon=work-plane}

Adds a helper plane that can carry a sketch, a mirror or a split.

**Kind** sets how the plane is placed. The 3D view shows it while the panel is open.

| Kind | What you give |
| --- | --- |
| Offset from a plane | A plane of the origin or a flat face, and a distance |
| At an angle | A straight edge, a plane that it runs along, and an angle |
| Midway between two planes | A flat face, and a second plane or face. If they are not parallel, the new plane halves the angle between them |
| Through three points | Three work points, or the center point |
| Through two edges | Two straight edges of the same body that lie in one plane |
| Tangent to a round face | A round face, a plane that sets the direction, and an angle to turn it around the face |
| Across a path | Connected edges, and the distance from their start |

Select an edge or a round face first, and the panel starts with the kind that fits. A plane that was made from edges, points, or two faces stays in place when later features change those. It moves when you change an earlier feature.

#### Work Axis {#workAxisButton model.work_axis icon=work-axis}

Adds a helper axis that can carry a circular pattern.

**Kind** offers an axis of the origin or a round face, a straight edge or the center of a round edge, two work points, and the line where a flat face meets another plane.

#### Work Point {#workPointButton model.work_point icon=work-point}

Adds a helper point for work planes and work axes.

**Kind** offers coordinates, the start, middle or end of an edge, the corner where two edges meet, the center of a round edge, and the place where a straight edge meets a plane. To get a corner, select its two edges and then start the command.

### Repeat and mirror {#pattern}

Set **Repeat** to **The whole body**, or to **Chosen features** to repeat only some holes or other features. The copies become part of the same body. Rectangular, circular and mirror also take several whole bodies: click them all in **Bodies**.

#### Rectangular Pattern {#rectangularPatternButton model.pattern_rect icon=pattern-rect}

Repeats a body or features in rows and columns, along X, Y, Z or an edge.

The distance is that from one copy to the next, or that over the whole row. **To both sides of the original** puts half of the copies on the other side.

To leave out single copies, check **Leave out single copies** and clear the ones that you don't need. All patterns have this. The places stay left out when you change the number of copies.

See it done step by step: [Hole and Rectangular Pattern - bolt holes in a beam](#example-029).

#### Circular Pattern {#circularPatternButton model.pattern_circ icon=pattern-circ}

Repeats a body or features around X, Y, Z, a work axis or a round face.

The angle is that over all copies, or that from one copy to the next. **To both sides of the original** puts half of the copies on the other side.

#### Mirror {#mirrorButton model.mirror icon=mirror}

Mirrors a body or features across a main plane, a work plane or a flat face.

See it done step by step: [Mirror - four legs from one](#example-022).

#### Along Path {#pathPatternButton model.pattern_path icon=pattern-path}

Repeats a body or features along a sketch or edges. The start of the path stands for the original.

#### At Points {#sketchPatternButton model.pattern_sketch icon=pattern-sketch}

Repeats a body or features at the points of a sketch. The first point stands for the original.

#### Geometric {#facePatternButton model.face_pattern icon=face-pattern}

Spreads small objects over a flat or curved face, such as a grip, vents or a speaker grille. Their size changes from the start to the end.

- **Result** raises the objects, cuts them into the body, or makes a new body of them, such as for printing in a second color.
- **Size changes** sets the way: along the rows, from row to row, or from the middle outwards.
- Objects that would cross the border are left out, unless **Also objects that the border cuts** is on.

A pattern can have up to 3,000 objects.

#### Lattice {#latticeButton model.lattice icon=lattice}

Fills a body with small cells instead of solid material. It gets lighter and keeps its outside shape. The result is a mesh, so do this last.

- **Share of material** is 1 for solid. The panel shows how thick the walls or rods get. Compare it with what your printer can make.
- **Changes** puts more material at one end of the body, or near faces that you select.
- **Closed skin** covers the outside. Open at least one face, or powder and resin stay inside.

### Surfaces {#surfaces}

Surfaces have no thickness. The **Surface** group builds them and turns them into solids.

[Extrude](#extrudeButton), [Revolve](#revolveButton), [Sweep](#sweepButton) and [Loft](#loftButton) make a surface when **Result** is **New surface**. An open sketch always gives a surface, because it has no area to fill.

#### Patch {#patchButton surface.patch icon=boundary-patch}

Fills a closed loop of edges, a closed sketch line, or the outline of a face with a surface.

To fill a sketch or a [curve in space](#space-sketches), choose it under **Fill**. The curve may leave the plane.

Turn on **Go on smoothly** when the patch should leave the faces around it without a crease. This does not work where they stand at a right angle to the opening.

#### Stitch {#stitchButton surface.stitch icon=stitch}

Joins surfaces that meet along their edges. A closed set becomes a solid.

The panel starts with the surfaces you have selected, or with all of them.

#### Thicken {#thickenButton surface.thicken icon=thicken}

Makes a solid from one or more faces that touch. Select a surface to use all of its faces.

The thickness goes to one side, to the other side, or half to each.

#### Sculpt {#sculptButton model.sculpt icon=sculpt}

Fills the space that surfaces and work planes enclose, or cuts a body with them.

- **New Solid** makes a body of the space. The surfaces may cross and stick out, but must leave no gap.
- **Join** fills the space between the surfaces and a body.
- **Cut** takes away the part of a body on one side of the surfaces, or the space they enclose.

#### Unwrap {#unwrapButton model.unwrap icon=unwrap}

Flattens curved faces that touch into one flat surface, such as for a label or a piece of cloth.

The flat surface lies in front of the first face that you select, at a distance from the body. Cylinders and cones keep their exact size. Faces that curve in two directions, such as a ball, have to stretch a little, so check such a pattern before you cut it. The status bar says how much the area differs. Faces that would stretch by more than half are refused, and so are closed shapes, such as a whole ball. Choose fewer faces then.

#### Offset Surface {#offsetSurfaceButton surface.offset icon=offset-surface}

Makes a surface at a distance from one or more faces that touch.

A negative distance goes to the other side. A distance of 0 copies the faces.

#### Extend Surface {#extendButton surface.extend icon=extend-surface}

Makes a surface larger at the open edges you select. It goes on straight from there.

#### Trim Surface {#trimButton surface.trim icon=trim-surface}

Cuts a part of a surface away.

- **Cut with:** an origin plane, a work plane, a flat face, a sketch, or another body that crosses the surface. A closed sketch cuts a hole.
- **Keep the other part:** swaps what stays and what goes.

#### Untrim {#untrimButton surface.untrim icon=untrim}

Fills openings in a surface, or gives it back the outline that it had before it was cut.

- Select a face to fill all openings in it. Select an edge of an opening to fill only that one.
- **Restore the outline of the faces, too:** a curved surface goes back to the size in which it was made. A flat or round one fills the rectangle around what is left of it. An edge at the outline does the same.

An edge that joins two faces can't be restored. Take the face off with [Unstitch](#unstitchButton) first.

#### Unstitch {#unstitchButton surface.unstitch icon=unstitch}

Takes faces off a body as surfaces of their own. A solid becomes a surface.

Select the faces, or a whole surface. With **Separate the faces from each other** off, faces that touch stay together. [Stitch](#stitchButton) joins them again.

#### Reverse Normal {#reverseNormalButton surface.reverse icon=reverse-normal}

Turns a surface over, so that its front points the other way. The arrows show the new front.

The front decides to which side [Thicken](#thickenButton) and [Offset](#offsetSurfaceButton) go. The shape stays the same.

#### Ruled Surface {#ruledSurfaceButton surface.ruled icon=ruled-surface}

Makes a straight strip that starts at the edges you select.

It leaves the edge at a right angle to the face beside it, straight on from that face, or along an axis. **Tilt** turns it away from the first two directions.

#### Replace Face {#replaceFaceButton surface.replace_face icon=replace-face}

Moves a flat face of a solid to a surface and gives it that shape. The surface has to reach past the solid on every side.

#### Blend Surface {#blendSurfaceButton surface.blend icon=blend-surface}

Joins two edges, or two rows of edges, with a surface that goes over into the faces beside them.

1. Click the edges on one side. They have to follow on each other.
2. Click **Second edges** in the panel, and then the edges on the other side. They can be on the same body or on another one.
3. Choose for each side how the blend goes on from the face there.

| Side | The blend |
| --- | --- |
| Touching (G0) | Starts at the edge, in any direction |
| Tangent (G1) | Leaves without a sharp edge |
| Same curvature (G2) | Also bends as much as the face, so reflections have no kink |
| Flowing (G3) | Also changes its bend as the face does |

- **Tension:** how far the blend keeps to the direction of the face. 1 is normal, less turns sooner.
- **From the other face:** an edge of a solid has two faces. This takes the second one.

Both sides must be open, or both closed. Edges with a corner between them can only be touched. The blend is a body of its own. [Stitch](#stitchButton) joins it with its neighbors.

#### Match Surface {#matchSurfaceButton surface.match icon=match-surface}

Bends a surface so that one of its edges meets an edge of another surface smoothly.

1. Click the open edge that may move.
2. Click the edge that it should meet.
3. Choose how smoothly it goes on. The choices are those of [Blend Surface](#blendSurfaceButton).

- **Part that changes:** 100 lets the whole face bend. Less keeps the part away from the edge as it is. The far edge always stays.
- **Keep the length of the edge:** goes to the nearest points of the other edge. Without it, the edge becomes as long as the other one.

The face must have four sides and may not be trimmed, or it must be a tube. Other faces that are joined to its sides would come apart, so take it off with [Offset Surface](#offsetSurfaceButton) and a distance of 0 first.

#### Control Points {#controlPointsButton surface.points icon=control-points}

Bends a face softly by moving points of a net that lies over it. It works on surfaces and on the faces of solids.

1. Click the face. The net appears on it.
2. Click a point, and drag its arrow or type a number. **Ctrl** and a click adds more points. **Select Whole Rows** and **Select Whole Columns** take the others in line with them.
3. Move further points the same way, and press **OK**.

- **Points across** and **Points along:** more points change smaller areas, fewer keep the face calm. Set this before you move points.
- **Borders:** what stays along the edges of the face. Choose **Stay in place** or more when other faces are joined there. **Move too** is for single surfaces.
- **Move:** out of the face, each point in its own direction, or along X, Y and Z.
- **Put Points Back:** the selected points return to the face.

The face follows a point only part of the way, as with a stretched cloth, and everything out of reach of the moved points stays exactly as it was. Holes in the face go along. Double-click the feature in the model browser to move the points again. [Zebra Stripes](#zebraButton) and [Curvature](#curvatureButton) show how even the result is.

#### Heal Surfaces {#healButton surface.heal icon=heal-surfaces}

Repairs surfaces and joins them, to a solid if they close. Use it for imported files that arrive as loose faces.

1. Select the bodies. Without a selection, all surfaces are taken. The panel counts their faults.
2. Set the widest gap that may be closed. Spark Designer closes small gaps first and only goes on to wider ones where edges stay open.
3. Press **OK**. The status bar says whether the result is a solid, or how many edges are still open.

- **Remove details smaller than:** shorter edges and narrower faces go away, and their neighbors meet instead. 0 keeps them.
- **Patch holes up to:** the size across a hole, for example where a face is missing. The outer border of an open surface is a hole too, so keep the value below its size.
- **Join faces that go on into each other:** makes one face of a plane or cylinder that was cut in pieces.

[Check Model](#validateButton) shows where faults are.

#### Loft Surface {#loftSurfaceButton icon=loft-surface}

Makes a surface between two circles, without a solid.

## Changing the history {#history}

The model browser lists every feature in the order it was made. Spark Designer rebuilds the model from this list, so you can change an early step and the later steps follow.

| To do this | Do this |
| --- | --- |
| Change a feature | Double-click it. The panel opens with its values |
| Rename it | Select it and press **F2** |
| Turn it off for now | Right-click it and choose **Suppress Feature**. Choose it again to bring the feature back |
| Delete it | Select it and press **Delete**. Spark Designer asks before it deletes other features that need it |
| Change the order | Drag it to another place in the list |
| Go back to an earlier state | Drag **End of Part** up. New features go in at that place |
| Return to the full model | Right-click **End of Part** and choose **Move to the End** |

To remove a body, delete the feature that made it.

![The model browser with End of Part placed after Extrusion1. Fillet1 and Hole1 are grey below it, and the 3D view shows the plate without them.](images/history-rolled-back.png)

If later features no longer fit after a change, Spark Designer asks whether to keep the change anyway. Features that fail get a warning sign. Point at one to see the reason.

#### Edit Feature {#mini.model.edit_feature model.edit_feature icon=edit-feature}

Opens the panel of the feature that made the selected face or edge, so that you can change its values.

You can also double-click the feature in the model browser.

## The model browser {#browser}

The list at the left shows what the model is made of: its bodies, the origin, and every feature in the [history](#history).

![The model browser with two bodies, an extrusion with its sketch, and a folder that holds two holes. One body is red, and the sketch shows its size on the model.](images/model-browser.png)

Right-click a row to see what you can do with it. The most important entries are:

| Row | What its menu has |
| --- | --- |
| The document, at the top | **Open File Location**, which shows its file in its folder, **Properties**, **Measure**, **Export**, and opening or closing all rows |
| A body, such as **Solid1** | **Visibility**, **Isolate**, **Color**, **Material**, **Export** for this body alone, **Rename** and **Properties** |
| A sketch | **Edit Sketch**, **Share Sketch**, **Redefine**, **Visibility** and **Dimension Visibility** |
| A placed part | **Open Part**, **Edit in Place**, **Open File Location**, **Replace Part**, **Grounded**, **Relationships**, **Visibility** and **Isolate** |
| A feature | **Edit Feature**, **Rename**, **Suppress Feature** and **Delete** |

### Sketches in the browser {#browser-sketches}

A sketch moves below the feature that uses it, and hides in the 3D view.

- **Share Sketch** keeps it visible and at the top level, so that more features can use it.
- **Redefine** moves it to another plane or flat face. The solids made from it follow.
- **Dimension Visibility** shows its sizes on the model.

### Folders {#browser-folders}

Folders keep a long list tidy. They do not change the order of the features.

Select some features, right-click one and choose **Add to New Folder**. Then drag more rows onto the folder, or out of it. **Remove Folder** keeps what is in it.

### Parts of an assembly {#browser-assembly}

The **Assembly** tab of the browser lists the parts. Below each part are the relationships that hold it, with the name of the other part. A warning sign marks one that no longer works. **Modeling** lists every step in the order you made it.

### Properties {#properties}

Right-click the name of the document at the top and choose **Properties**. The window shows the file, the mass and the size, and keeps texts such as the part number, revision, title, description, vendor, cost, designer and status.

Under **Custom** you add properties of your own. A text that begins with `=` takes the values of parameters and other properties, such as `=Plate <width> mm`. Assemblies show the properties in their [bill of materials](#bomButton), and drawings in title blocks and parts lists.

#### Filter {#browserFilter icon=browser-filter}

Leaves rows out of the model browser: the origin, sketches, work features or suppressed features.

**Show Only Problems** lists what no longer works. The field beside the button searches for a name.

## Environments tab {#environments}

This tab opens the parts of Spark Designer that you need only now and then. Each one has a tab of its own, which stays until you click **Finish** in it.

#### Simulate {#openSimulateButton icon=simulate}

Opens the [Simulate tab](#simulate), which calculates strength, heat, vibration and airflow.

#### Render {#openRenderButton icon=render-picture}

Opens the [Render tab](#render), which makes pictures that look like photos.

#### Drawing {#openDrawingButton icon=drawing}

Opens the [drawing](#drawings) inside this document, or starts one.

It shows only this model and is saved with it. For a drawing of several parts, use [New Drawing](#newDrawingAction).

#### Electronics {#openElectronicsButton icon=circuit-board}

Opens the [Electronics tab](#electronics) for circuit boards, controllers and wires.

#### Aircraft {#openAircraftTabButton icon=aircraft-fly}

Opens the [Aircraft tab](#aircraft) for wings, drones and their flight.

#### Rocket {#openRocketButton icon=rocket-flight}

Opens the [Rocket tab](#rockets) for model rockets.

#### Vehicle {#vehicleButton icon=vehicle}

Calculates the torque, speed, slopes and running time of a vehicle on wheels or tracks.

It opens **Ground Vehicle** in the [Calculators](#calculatorsButton). The mass comes from the model, so give every body its [material](#materialsButton), and add what is not drawn, such as batteries.

1. Choose the **Drive**: steered wheels, wheels that turn like a tank, or tracks.
2. Type the diameter of the driven wheels, or click a round face. For a track, take the **Drive diameter** that [Track](#trackButton) shows.
3. Choose the ground and the steepest slope.
4. Copy the values of the motor from its data sheet: the voltage, the torque and current at standstill, and the speed and current without a load. 1 kg cm is 98 N mm.
5. Type the voltage and capacity of the battery.

The results say whether the motors are strong enough, whether the wheels slip, how fast the vehicle drives on level ground and uphill, and how long the battery lasts.

Rolling resistance and grip are careful usual values. To measure your own, choose **Own values**: pull the vehicle over level ground with a spring scale, and divide the force by its weight. Real driving with starts, turns and pauses differs from the running time at a steady speed. Whether the vehicle tips over, and how warm the motors get, is not calculated.

#### CAM {#openCamButton icon=mill-setup}

Opens the [CAM tab](#cam), which makes programs for mills, routers, laser and plasma cutters.

#### Motion {#openMotionButton icon=motion}

Opens the [Motion tab](#motion), which shows how the parts of an assembly move and what forces that takes.

#### Building {#openBuildingTabButton icon=building}

Opens the [Building tab](#building) for walls, floors, stairs and ducts.

#### Finish {#finishEnvironmentButton icon=finish-sketch}

Closes the tab and goes back to the model. Everything in it stays in the document.

Tabs that hold something of the document, such as a drawing, open again with it.

## Manage tab {#manage}

This tab holds what steers the whole document: its parameters and versions, its [materials](#materialsButton), rules and scripts, and import and export.

#### Document Units {#unitsButton unitsAction unitStatus icon=units}

Shows and takes lengths in millimeters or inches. The model keeps its size.

1. Click **Document Units**, or the unit at the bottom right of the window.
2. Choose **Millimeters** or **Inches**. Check **Also for new documents** to have this unit offered first from now on.

The unit is saved with the document. Panels, sketch dimensions, drawings, sizes on the model and **Measure** all follow it.

- A number without a unit is in the unit of the document. You can always type another one: `10 mm`, `1/2 in`, `1 1/2 in`, `2 ft` or `3 cm`.
- This is also true in formulas. With inches, `width + 1/4` adds a quarter of an inch. Formulas are shown again in the new unit after a change, and the model keeps its size.
- [Parameters](#parametersButton) follow the unit as well. When a parameter is an angle or a plain number, such as a count, choose that in its **Unit** column.
- Some sizes keep their own units: metric screws, wire sizes, line widths, motor catalogs, model rules, scripts, and results such as stresses.
- In a spreadsheet, each row has its own unit. A row without one is in millimeters.

#### Parameters {#parametersButton propertiesAction doc.parameters icon=parameters}

Opens the table of named values. Number fields and sketch dimensions can use them.

1. Click **Add**, then type a name such as `width` and a formula such as `2 * (20 + 10)`. The value appears next to it.
2. Type the name in any number field, on its own or in a formula such as `width / 2`.

When you change a parameter, everything that uses it follows. Parameters are saved with the document.

The bottom of the window is for a spreadsheet: **Save as Spreadsheet** writes the parameters into an Excel or CSV file, **Update** reads the linked file again, and **Unlink** ends the link and keeps the values.

The window also helps with larger parts:

- **Model Parameters** lists every size of the features and sketches. You can change them there, and type a name to use one in other formulas.
- **Comment** is for a note, and **Key** marks the values that matter. The search field and the filter beside it find them.
- **List of Values** lets a parameter have only the values that you name.
- **Export** makes a parameter a [property](#properties) too, for title blocks and lists.
- **Parts**, in an assembly, lists the parameters of all placed parts. See [Sizes of parts in an assembly](#partParameters).
- **Find Sizes** looks for the sizes that meet a goal, such as a weight, a volume or an overall length. Name the goal, check the sizes that may change and how far, and click **Find**. The model only changes when you choose **Use These Sizes**.

#### Sizes of parts in an assembly {#partParameters icon=parameters}

Shows and changes the sizes of all placed parts from the assembly.

The page **Parts** of the Parameters window lists every parameter and every size of every placed part. The name of the part comes first, such as `Box_width`. Press **Ctrl+P** to open the window.

- Type a number, and the part changes at once, with all its copies.
- Type a formula with names of other parts or of the assembly, such as `Plate_width / 2`. The assembly keeps the formula, shown in bold, and the part follows the other part from now on. The part itself only gets the number, so it still opens on its own. Type a number to end this.
- A formula that goes in a circle is refused, and the message names the parameters.

The files of the parts change when you save the assembly. When such a part is also open in a tab, it changes there too, and Spark Designer asks before it saves it. **Undo** in the assembly takes back the formula, but not the number that a part has already got. Type the old number to go back.

Changes in the tab of a part don't have to be saved first: the bolt of [Local Update](#localUpdateButton) lights up in the assembly and takes them over.

#### Link Spreadsheet {#linkSheetButton icon=parameter-sheet}

Takes the [parameters](#parametersButton) from an Excel or CSV file. When you save the file, the part follows.

1. Make a sheet with a name in the first column, a value in the second and, if you like, a unit in the third. Or start with **Save as Spreadsheet** in the Parameters window.
2. Click **Link Spreadsheet** and choose the file.
3. Change a value in the spreadsheet program and save. The model follows at once, or as soon as you finish the open command.

| Name | Value | Unit |
| --- | --- | --- |
| width | 40 | mm |
| depth | 3 | in |
| angle | 30 | deg |
| hole | width / 4 | |

- The units are mm, cm, m, in, ft, deg and rad. Without a unit, lengths are in millimeters and angles in degrees.
- In an Excel file, Spark Designer takes the sheet named "Parameters", or the first sheet. Excel formulas work too: Spark Designer uses their results.
- Each update is one undo step. If a value is wrong, nothing changes, and the message says which row or parameter to look at.
- The values of the sheet can only be changed in the sheet. Your other parameters stay as they are.
- Keep the spreadsheet in the folder of the document, or in a folder inside it. Then the document finds it again when you open it, also on another computer.
- Excel itself is not needed. The Android app can only read CSV files.

#### Table of Sizes {#configurationsButton icon=configurations}

Keeps several versions of a part in one document, such as its sizes. Each row of the table is one version.

1. Give the values that differ a name in [Parameters](#parametersButton), and use the names in the features.
2. Click **Table of Sizes**, then **Add**. The parameters become columns. Under **Columns** you choose which parameters and features differ between the versions.
3. Type the name and the values of each version. The check mark of a feature says whether this version has it.
4. Click **Show in the Model** to change the model to the selected row, or double-click the version in the model browser.

- When you change a parameter or suppress a feature that has a column, the change goes into the row that the model shows. Everything without a column is the same in all versions.
- **Material** and **Appearance** can be columns too, so that one version is made of brass and another one of steel. When you choose another material for the document, it goes into the row that the model shows.
- Under **Properties** you give each version its own texts, such as a part number.
- In an assembly you choose which version to [place](#placeButton). An assembly can have a table too: **Versions of Parts** says which version of each part it takes.
- **Check All** builds every version and shows its size and volume, or why it does not work. **Export All** writes each one to its own STEP, STL, 3MF or Spark Designer file.
- **Save as Spreadsheet** writes the table to an Excel or CSV file, and **Read Spreadsheet** replaces the table by the one in a file.

| Configuration | width | hole | Include Fillet1 |
| --- | --- | --- | --- |
| Small | 40 | 6 | yes |
| Large | 80 | width / 8 | no |

In the file, a heading such as `width [in]` gives the unit. The headings **Material** and **Appearance** stand for these columns. An empty cell takes the value that the model has now.

#### Make Components {#makeComponentsButton model.make_components icon=make-components}

Turns the bodies of this part into parts with files of their own. They keep following this part.

1. Save the part, then click **Make Components**.
2. Tick the bodies. Double-click one to give its part another name. Sketches and parameters that you tick go into every part.
3. With **Make an assembly**, all parts are placed in a new assembly as they are here.

Go on with each part on its own, for example with holes and fillets. When you change this part and save it, the new parts and the assembly follow.

#### Insert Feature {#insertFeatureButton model.insert_feature icon=insert-feature}

Puts a boss, pocket or other feature from a file onto this part, with the sizes that you type.

1. Click **Insert Feature** and choose a file that **Save Feature** made.
2. Click the flat face, right where the feature goes. You can also choose a plane.
3. Change the offsets, the angle and the sizes. The model shows the result. Click **OK**.

The features and their sketches are now part of this model, in a folder of the browser, and can be changed like any others.

#### Save Feature {#saveFeatureButton model.save_feature icon=save-feature}

Keeps features of this part in a file, so that you can use them again in other parts.

1. Select the features in the browser, then click **Save Feature**. The sketches they need come along by themselves.
2. Tick the sizes that should be asked each time. Double-click one to give it a clear name.
3. Give the feature a name and choose where to save it.

The first of the features must begin with a sketch. Its middle is what goes to the clicked point later. To change a saved feature, open its file.

#### Forms {#formsButton icon=forms}

Makes windows with the values that matter, for people who only use the part.

1. Click **Forms**, then **New Form**. It starts with the parameters that are marked as **Key** in the Parameters window.
2. **Add Field** adds a parameter, a property, a switch for a feature, a text or a button. A parameter can be a field, a slider or a check box.
3. A button sets several parameters at once, such as `width = 40; height = width / 2`.
4. Click **Save and Open**. The form stays open beside the model, and the model follows it.

#### Rules {#rulesButton icon=rules}

Keeps the parameters and features of a part in line with each other, with short rules that you write.

1. Click **Rules**, then **Add**. Double-click the rule in the list to give it a name.
2. Type the rule. **Insert** puts in the names of parameters and features.
3. Click **Apply**. If something is wrong, the message says in which line.

```
// More holes in a wide plate, and a rib only when it is needed
if (width > 100) { holes := 4; } else { holes := 2; }
include('Rib1', width > 100);
if (depth < 5) refuse('The depth must be at least 5 mm, not ', depth);
note('The plate has ', holes, ' holes');
```

| Write | To |
| --- | --- |
| `depth := width / 2;` | Set a parameter. The rule wins over a value that you type for it |
| `include('Rib1', width > 100);` | Keep a feature only when the condition is true. `suppress` does the opposite |
| `refuse('...', depth);` | Refuse the change and show the text |
| `note('...', holes);` | Show a text in the status bar |
| `if (a > b) { ... } else { ... }` | Choose. `and`, `or`, `not`, `==` and `!=` work too |
| `var half := width / 2;` | Keep a value for this rule only |

- The rules run after every change, from top to bottom, and are part of the same undo step. Clear the check mark of a rule to switch it off.
- Functions such as `min`, `max`, `round`, `sqrt` and `sin` work as in formulas. Lengths are in millimeters.
- Rules also run for each row of the [Table of Sizes](#configurationsButton).

#### Scripts {#scriptsButton icon=script}

Builds and changes the part with a script in JavaScript, for work that repeats or follows a calculation.

1. Click **Scripts**. **New** has an empty script and examples, such as a gear.
2. Write or change the script and click **Run**. **Stop** ends it early.
3. If something is wrong, the message names the line, and the part stays as it was. Otherwise **Undo** takes the whole script back.

**New > From This Part** writes the present part as a script. It is a good start for a part of your own, and it shows how each feature is written.

```
model.setParameters({ width: 60, thick: 5 });
const outline = model.sketch("XY", {
    kind: "rectangle", center: [0, 0], width: "width", height: 40
});
const plate = model.extrude(outline, "thick").body;
model.hole(plate.face("top"), 6, { at: [10, 0, 5] });
model.fillet(plate.edges(e => e.kind === "circle"), 0.5);
print(plate.volume);
```

| Write | To |
| --- | --- |
| `model.box(dx, dy, dz)`, `model.cylinder(radius, height)`, `model.sphere(radius)` | Make a simple body |
| `model.sketch(place, shapes)` | Draw on `"XY"`, `"XZ"`, `"YZ"`, a flat face or a work plane. Shapes are `rectangle`, `circle`, `line`, `polyline`, `arc`, `slot`, `polygon`, `ellipse`, `spline` and `point` |
| `model.extrude(sketch, distance)`, `model.revolve(sketch)`, `model.sweep(sketch, path)`, `model.loft(sketches)` | Make a body from sketches. With `{ body: plate, operation: "Cut" }` at the end, it changes that body instead |
| `model.hole(face, diameter)`, `model.fillet(edges, radius)`, `model.chamfer(edges, distance)`, `model.shell(openFaces, thickness)` | Change a body |
| `model.add({ type: "Rib", ... })` | Add any other kind of feature. `print(model.featureTypes())` names all of them, and `print(model.featureTypes("Rib"))` says what this one takes |
| `model.feature("Hole1").set({ diameter: 8 })` | Change a feature. `suppress()` and `remove()` work too |
| `body.faces()`, `body.edges()`, `body.face("top")`, `body.volume`, `body.size` | Look at a body. Faces and edges have `kind`, `center`, `normal`, `radius`, `area` or `length` |
| `face.inSketch(face.center)` | Get the place `[x, y]` of a point in a sketch on that flat face |
| `model.compare(original, rebuilt)` | See where two bodies differ: `match` from 0 to 1, `missing` and `extra` |
| `model.crossSection(body, { plane: "XY", offset: 5 })` | Get the `area` and the outlines, `edges`, of a cut |
| `model.parameter("width")`, `model.setParameter("width", 80)` | Read and set parameters. A text is a formula |
| `model.configurations()`, `model.activate("Large")` | Use the [Table of Sizes](#configurationsButton) |

- Lengths are in millimeters and angles in degrees. A point is `[x, y]` in a sketch and `[x, y, z]` in space.
- A script can only change the part. It cannot reach files, the network or other programs, so scripts from other people are safe to try.
- The window keeps the last script. Use **Save As** to keep more than one.

#### AI Chat {#chatButton icon=ai-chat}

Builds and changes the open document from what you write, in a panel beside the model.

1. Click **AI Chat**. The first time, click the button at the top of the panel and choose an AI service:
   - **Claude**, **OpenAI** or **Gemini**: Enter your own key. The window says where you get one. The service charges you for what you use.
   - **Ollama** or **llama.cpp**: These run a model on your own computer. It costs nothing and nothing leaves the computer. The model must be able to use tools, and small models make more mistakes.
2. Click **Read List** and choose a model. This also shows whether the key is right.
3. Write what you want, such as "Make a phone stand 80 mm wide that leans back 65 degrees", and press Enter. Shift+Enter starts a new line.

The panel shows each step while the AI works, and the features appear in the browser as if you had made them. Change them like any others.

- **Undo All of This** below an answer, or one **Undo**, takes back everything that the answer has changed. If you change the document yourself while the AI works, its changes stay separate steps.
- **Stop** ends the answer. What was built before stays.
- Select a face, an edge or a body first and say "this face". The line above the text box shows that the selection goes along.
- **New Chat** starts again. The AI forgets what was said, and the document stays as it is.
- The AI has the same tools and limits as programs that connect through the [AI Assistant](#assistantButton). It writes files only into the folders that are allowed there, and it waits while a sketch, a command or a window is open.
- What you write, and what the AI looks at in the document, goes to the service that you have chosen. Check its terms before you use it for confidential parts.
- Your key is kept in the password store of the system and never in a file. If the computer has none, Spark Designer forgets the key when it closes.
- For another service that works like OpenAI, choose **OpenAI, or a service like it** and enter its **Address**. A key is only sent to addresses with https, or to your own computer.
- An AI makes mistakes. Check sizes and strength before you make a part.

#### AI Assistant {#assistantButton icon=assistant}

Lets an AI program on your computer build parts, rebuild imported ones, plan [buildings](#building), make drawings, and save and export files.

For an AI inside Spark Designer itself, use [AI Chat](#chatButton). The AI Assistant is for programs of their own. It takes any program that supports the Model Context Protocol (MCP), such as Claude or Google Antigravity. What that program does with your part, and what it costs, is up to its maker.

1. Click **AI Assistant** and then **Turn On**.
2. Connect your AI program. This is needed only once:
   - **Claude desktop app**: Click **Add to Claude...** and then **Install** in the window that Claude opens. If nothing opens, start Claude, go to its settings for extensions, and drag the file `Spark-Designer.mcpb` from the Spark Designer folder into them.
   - **Claude Code**: Run `claude mcp add --transport http spark3d http://localhost:8765/mcp`.
   - **Google Antigravity**: Open the file `.gemini/config/mcp_config.json` in your user folder, add `"spark3d": { "serverUrl": "http://127.0.0.1:8765/mcp" }` inside `mcpServers`, and start Antigravity again. After a new version of Spark Designer, start it again too, so that it sees new tools.
   - **Other programs**: Add the address as an MCP server of the type HTTP.
3. Ask for what you need in your AI program, such as "Build a 60 mm wide L bracket with two 6 mm holes in each leg" or "Add a 6 mm hole in each corner of the plate". The part grows in Spark Designer while the assistant works. It can also start new parts and assemblies, place saved parts in an assembly, and import STEP, IGES and BREP files.

To turn an imported STEP part into features that you can edit, open it and ask the assistant to rebuild it. AI programs that show the prompts of a server have one called `remodel_part` for this. The assistant first tries [Find Features](#findFeaturesButton), which replaces the import when it explains the whole shape. Otherwise it measures the part, makes a second body beside it, and compares both until they match. In that case the original stays, so check the result against it before you delete it.

The assistant can also finish the job, for example "Save the plate, make an A3 drawing of it with the title Base Plate, and export it as PDF and DWG":

| It can | Files |
| --- | --- |
| Save the part, assembly or drawing that is shown | Spark Designer's own files |
| Export all bodies or some of them | STEP, IGES, BREP, STL, 3MF, OBJ, PLY and GLB |
| Make a drawing with views, dimensions, hole notes, parts list, title block and general notes, and look at it | A drawing in a tab of its own |
| Export the sheets of a drawing | PDF, DXF and DWG |

- A drawing shows the file of a model, so the model has to be saved first. The assistant makes it as [Automatic](#autoDrawingButton) does. Check the sizes before you use it, and change the drawing like any other.
- One drawing can have several sheets, for example one for an assembly and one for each of its parts. A sheet can also show some of the bodies of one part, such as "one sheet for the left leg only". They are tabs below the drawing, and a PDF file has all of them.
- Files go beside the open document, or into your Documents folder when it has no file yet. To let the assistant use another folder, click **Add...** in the AI Assistant window. The folders inside count too.
- The assistant can save the open document into its own file, and replace files that it made since you turned the connection on. Other files stay as they are, unless you check **May replace files that they did not make**. It never writes to other computers on its own.
- A file from a [vault](#pdm) is only saved when it is checked out.
- When the assistant has finished a job, one **Undo** takes back all of it. The same is true after **Stop**. Its changes stay separate steps when you changed the document yourself in between, or when the AI program does not say where a job begins. The list in the window shows everything that the assistant did.
- With **Only look, change nothing**, the assistant can measure and see the part but not change it, and it cannot write files.
- While the connection is on, the status bar at the bottom shows the name of the AI program and whether it is working. **Stop** ends what it is doing, such as a script that runs too long. After that it can look at the part but change nothing, until you click **Continue**. What was finished before stays, and **Undo** takes it back.
- Select a face, an edge or a body and say "this face" or "the edges that I selected". The assistant can ask Spark Designer what you mean.
- While you are connected to a [vault](#pdm), you can ask about it: "Which brackets are in review?", "What does the pump cost, and which parts have no supplier?" or "Open the shaft from the vault". The assistant sees what you may see. It can also write a comment there, but it never checks in, approves or releases anything.
- The assistant has to wait while you have a sketch, a command or a window open.
- Only programs on this computer can connect, and not web pages. Any of them can work on the open part while the connection is on, so turn it off when you are done. It is off when Spark Designer starts, unless **Turn on when Spark Designer starts** is set.
- If another program uses the port, choose another number.

#### Voice Control {#voiceButton icon=voice}

Builds the part from what you say, one command after another.

The words are recognized on your computer, so no sound leaves it, and it works without internet. It understands English.

1. Click **Voice Control** and then **Listen**.
2. Say a command and pause. The window shows what was heard and what was done, usually after two or three seconds.
3. Go on with the next command. Click **Stop Listening** or say "stop listening" to end.

A small part from start to finish:

- "Start a sketch on the X-Z plane"
- "Rectangle 60 by 40"
- "Circle, diameter 12, at 15, 0"
- "Extrude 10 millimeters"
- "Chamfer the front edges 1 millimeter"
- "Hole 6 at minus 10, 5"

You can also say several commands at once, such as "Sketch on the top face, circle diameter 20, then extrude 5". When one of them does not work, the rest is left out.

| To | Say |
| --- | --- |
| Draw | "Square 30", "Slot 40 by 8", "Hexagon, 20 across flats", "Line from 0, 0 to 40, 0", "Line 20 up", "Close the shape" |
| Build | "Cut 5 deep", "Cut through all", "Revolve 360 degrees", "Box 40 by 30 by 10", "Cylinder, diameter 20, height 40" |
| Change edges and walls | "Fillet all edges 2", "Fillet the vertical edges 3", "Shell 2, open at the top", "Pull the top face 5" |
| Repeat the last feature | "Circular pattern, 6 copies around Z", "Rectangular pattern 3 by 2, spacing 20 by 15", "Mirror on the YZ plane" |
| Correct | "Undo", "Delete that", "Delete fillet 1", "Change the diameter of hole 1 to 8", "Set width to 60" |
| Start over | "New part" |
| Look around | "Front view", "Home view", "Zoom all", "Select the top face" |

- The list in the window has more examples. Double-click one to put it into the field at the bottom, where you can also type commands.
- Any other button of the ribbon opens when you say its name, such as "Materials". Say "OK" or "Cancel" to close its panel.
- Sizes are in millimeters unless you say another unit, such as "2 inches".
- In a sketch, places count from its middle, first to the right and then up. A hole counts from the middle of the face. It goes into the selected face, the one you name ("in the top face"), or else the largest flat side.
- "Fillet 2" without saying which edges takes the edges that are selected.
- The microphone is only on while the button says **Stop Listening**. Closing the window turns it off.
- For work that is easier to describe as a whole, use the [AI Assistant](#assistantButton).

#### Ask the Manual {#askManual icon=voice}

Answers a spoken question about a command with the part of this manual that fits.

1. Rest the mouse on an icon, and click the microphone or **Ask** in its description. In Tablet mode, press and hold an icon and tap **Ask a question**.
2. Ask your question, such as "How do I use this?" or "How do I round an edge?", and pause.
3. The window shows what the manual says. **See also** has other sections that fit.

- Say "Open the manual" to go to the manual itself, at the command you asked from. "Show me chamfer in the manual" goes to another one.
- Click **Ask** in the window for the next question, or type it and press **Enter**.
- The microphone is on for one question at a time, and goes off after 15 seconds without speech.
- The words are recognized on your computer, so no sound leaves it, and it works without internet. It understands English.
- Answers are sections of this manual, found by the words you use. When none fits, name the command. For help that works on your part, use the [AI Assistant](#assistantButton).
- The Android app has no speech recognition, so its descriptions have no microphone.

#### Import {#importButton importAction file.import icon=import-model}

Opens a file from another program in a new tab. See [Files from other programs](#formats) for the formats.

Documents that are open stay as they are. To put the parts into the document on show, use [Import into This Document](#importHereAction). On a tablet, Import adds the parts to the document. A mesh file opens a panel:

- **Import as**: **Solid** makes a body that you can cut, drill and change. **Mesh** keeps the triangles as they are.
- **Units in the file**: STL, OBJ and PLY files do not say what they are measured in. Choose the unit that gives the size you expect. The size below it follows.
- **Simplify**: replaces the triangles with fewer and larger ones that follow the same surface. **Triangles to keep** sets how many. This is on when a solid would need more than 20,000 faces, as detailed scans do. Fine detail gets lost, and the file on your disk stays as it is.

A mesh that cannot become a solid is imported as a mesh, with the reason.

#### Import into This Document {#importHereAction file.import_here icon=import-model}

Adds the parts of a file from another program to the document on show. It is in the **File** menu.

Every part becomes a body, and one undo takes them all out again. They keep the place that they have in their file, so they can lie on top of what is there. [Import](#importButton) opens the file in a new tab instead.

#### Convert to Solid {#meshToSolidButton icon=mesh-to-solid}

Turns an imported mesh into a solid that you can model with.

1. Select the mesh and click the button.
2. For a mesh with more than 5,000 triangles, choose whether to **Simplify** it and how many triangles to keep.

Triangles that lie in one plane become one flat face. Facets of holes, shafts, cones, balls, rings and rounded edges become round faces with their exact size. Scans and other free shapes keep their facets.

Spark Designer closes small gaps in the mesh and says how many there were and how wide the largest was. A gap wider than about a quarter of the mesh stays open, and then the mesh stays a mesh. A solid can have up to 20,000 faces, and commands get slow above about 5,000. To make a detailed scan fit, use **Simplify**.

#### Find Regions {#findRegionsButton icon=scan-regions}

Divides the mesh of a 3D scan into flat, round and freeform regions, and measures the round ones.

It is the first step from a scan to a model with exact faces. It works on Windows and Linux.

1. Import the scan as a **Mesh**, not as a solid.
2. Click the button, and **Find Regions** in the panel. A scan with 300,000 triangles takes up to half a minute.
3. Click a region on the scan or in the list. The panel shows its size, such as the diameter of a hole, and how closely the scan follows it.
4. Correct what is wrong, and click **OK**. The document keeps the regions, and they move along with the scan.

Flat regions are blue, cylinders green, cones orange, balls purple, rings turquoise and freeform ones gray. The chosen ones are yellow.

- **Scan error**: how far the points may be from an exact shape. 0 finds it from the scan. When flat sides come out as freeform, the scan has slow waves: type the accuracy of your scanner here, such as 0.1 mm, and find the regions again. When a sculpted surface breaks into many round pieces, type a smaller value.
- **Smallest region**: about how wide a region has to be. Smaller ones join their neighbors.
- **Join** makes one region of those chosen in the list. Hold **Ctrl** to choose several.
- **Split** looks for smaller regions inside of the chosen one.
- **A click on the scan: Paints** gives the surface around the click to the chosen region, or starts a new one when none is chosen. **Brush radius** sets how far it reaches.
- **Shape** treats the chosen region as another shape, such as a cylinder that was taken for freeform.
- **Undo Last Change** takes back one step in the panel.

It also works on a mesh that a CAD program or another program exported, and says so in the panel. The faces of such a mesh are exact. If you want a solid from it, try [Convert to Solid](#meshToSolidButton) first.

The sizes are what fits the scan best, so a hole of 10 mm may read 9.98 mm. Check important sizes with a caliper.

#### Place Scan {#placeScanButton icon=scan-place}

Moves and turns a scan so that its sides lie along the axes. A scanner does not know which way is up. If the scan has no regions yet, it finds them first.

1. Click a flat region of the scan, and choose which side it is, such as **Bottom**.
2. If you like, click a second region for the direction: a flat side, or a round one with an axis. It turns to the nearest axis. **Turn it by** goes on in steps of 90°.
3. If you like, click a round region, such as a hole, for the center. Its axis goes through the origin. Without one, the middle of the scan does.
4. Click **OK**.

The flat side lies in an origin plane afterwards. The move is a step in the model browser, which you can delete to go back.

#### Fit Surfaces {#fitSurfacesButton icon=scan-surfaces}

Puts exact flat and round surfaces on the regions of a scan, with sizes that you can change.

They are planes, cylinders, cones, balls and rings. The rounding of a round edge is a piece of a ring. If the scan has no regions yet, Spark Designer finds them first.

1. Look through the list. Each line shows the size that Spark Designer suggests, and in brackets what the scan measures. A check mark means that the region gets a surface. When there are more than 100, only the largest ones, at the top of the list, are checked at first.
2. Click a region on the scan or in the list to see its size and how far the scan is from the surface. Type another **Diameter** or angle if you know it better. **Back to the Suggested Size** takes that back. Another click on the same region leaves it out or adds it again.
3. Click **OK**.

A part is rarely as crooked as its scan, so Spark Designer corrects the surfaces:

- **Make parallel and square** straightens surfaces that are nearly parallel, square or along an axis.
- **Share axes** gives round surfaces that nearly have the same axis exactly the same one.
- **Round the sizes** makes 8 mm of a hole that measures 7.98 mm. In a document in inches it uses common fractions.
- **Round the distances from the origin** does the same for places. Use it after [Place Scan](#placeScanButton).
- **Move by at most** limits all of this. 0 follows from how rough the scan is. A side that really leans stays as it is when it is farther off than that.

**Extend every side by** makes the surfaces larger, so that neighbors overlap and can be trimmed.

Every surface is a step in the model browser. Double-click it to change its size. [Make Solid](#scanSolidButton) joins them. Sculpted regions get their surfaces from [Fit Freeform Surface](#fitFreeformButton).

#### Fit Freeform Surface {#fitFreeformButton icon=scan-freeform}

Lays smooth surfaces over the sculpted regions of a scan, and lets them run into the surfaces around them.

Use it after [Fit Surfaces](#fitSurfacesButton), because a freeform surface can only run into surfaces that are there already. A region with edges, or one that turns over like the outside of a bottle, is divided into pieces. Each piece gets a surface of its own.

1. Look through the list, with the largest pieces at the top. Only pieces with a check mark get a surface. Very small ones are left out at first.
2. Click a piece on the scan or in the list to try it. Green places are within the limit. Yellow and red ones lie outside of the surface, and blue ones inside. Another click on the same piece leaves it out or adds it again.
3. Click **OK**. **Cancel** in the window that follows stops the work and changes nothing.

**Stay within** is how far the scan may be from the surface. 0 follows from how rough the scan is. A larger distance gives a smoother surface that is easier to work with, and a smaller one follows more detail. Not every piece can keep the limit. Spark Designer says so when it doesn't.

**Meet other surfaces** says what happens where the scan has no edge between a piece and its neighbor:

- **Smoothly (tangent)** goes from one to the other without a bend.
- **Very smoothly (same curvature)** also keeps reflections even. Use it for faces that shine.
- **Not smoothly** follows only the scan.

At edges, and where the scan ends, the surface goes on a little. **Extend past edges by** sets how far, so that [Make Solid](#scanSolidButton) can cut it off where surfaces cross.

Every surface is a step in the model browser. Double-click it to change the limit or how it meets its neighbors. It follows when a neighbor changes. If you change the mesh itself, fit the surfaces again.

#### Make Solid {#scanSolidButton icon=scan-solid}

Joins the surfaces of a scan to one solid with sharp and rounded edges, ready for STEP files, drawings and studies.

1. Choose the **Scan** and the **Surfaces**. Spark Designer offers all surfaces of the document. What has a surface is blue on the scan, and what has none is red.
2. Click **OK**. Spark Designer extends the surfaces until they cross, cuts off what sticks out, and keeps what lies inside the scan. Large parts take a while. **Cancel** stops it.
3. Read in the status bar how close the volume is to that of the scan. [Scan Deviation](#scanDeviationButton) shows the differences in color.

**Rounded edges as Fillet steps** leaves out the surfaces of rounded edges and rounds the sharp edges of the solid instead. Edges with nearly the same radius share one step. Double-click it to change the radius.

**Follow the scan where surfaces are missing** closes parts whose surfaces leave something open. Spark Designer then keeps your surfaces, lays smooth ones over the rest of the scan by itself, and uses small flat faces where nothing smooth fits. The status bar says how many. Such a solid has no Fillet steps: rounded edges have the shape of the scan. It needs a mesh without holes, so use [Repair Mesh](#meshRepairButton) first if necessary.

**Join surfaces closer than** makes one surface of pieces that differ by less, such as a floor that a rib divides. 0 follows from how rough the scan is.

The surfaces go into the solid, but stay as steps in the model browser. Double-click one to change its size, and the solid follows. The scan stays, because the solid needs it to know where its inside is. If you delete it, the solid goes with it.

To get a normal part with sketches, holes and patterns instead of surfaces, use [Find Features](#findFeaturesButton) on the solid.

A solid that follows the scan can take a minute to change when the part is large. Where a changed surface no longer reaches a rounded edge beside it, small flat faces fill the way. A surface that changes too much gives an error, and the size can be set back.

Without **Follow the scan where surfaces are missing**, a side without a surface keeps the part open. Go back to [Fit Surfaces](#fitSurfacesButton) and check more regions, or correct them in [Find Regions](#findRegionsButton). Sculpted places need [Fit Freeform Surface](#fitFreeformButton). A freeform surface that does not fit to the others can also keep the part from closing. Spark Designer then tries them one after the other and leaves out those that don't help, which can take some minutes.

#### Scan Deviation {#scanDeviationButton icon=scan-deviation}

Shows in color how far a model is from the scan it was made from, or how far a finished part is from its model.

1. Choose the **Scan**, which has to be a mesh, and the **Model**. Both have to lie at the same place.
2. Set the **Tolerance**. What keeps it is green. Where the scan is outside of the model it turns yellow and then red, and where it is inside, light blue and then dark blue. **Full color at** sets the distance for the strongest color.

The panel says how much of the scan keeps the tolerance, the largest distances to both sides and the usual one. **Leave out what is farther than** ignores points that belong to something else, such as a table. They are gray. The model is hidden meanwhile, unless you check **Show the model too**.

The comparison does not move the scan to fit. A scan that lies a little beside the model shows deviations that the part does not have.

#### Combine Meshes {#meshCombineButton mesh.combine icon=mesh-combine}

Joins meshes, cuts one out of another, or keeps only the overlap. Solids can take part too.

#### Cut Mesh {#meshCutButton mesh.cut icon=mesh-cut}

Cuts off one side of a mesh at a plane or a flat face, and can close the cut.

#### Shell Mesh {#meshShellButton mesh.shell icon=mesh-shell}

Hollows a mesh, with a wall on the inside or the outside of its surface.

#### Smooth Mesh {#meshSmoothButton mesh.smooth icon=mesh-smooth}

Evens out bumps of a mesh. A higher strength takes out larger ones.

#### Remesh {#meshRemeshButton mesh.remesh icon=mesh-even}

Gives a mesh even triangles of the size you set, on the same surface.

#### Reduce Mesh {#meshReduceButton mesh.reduce icon=mesh-reduce}

Follows the same surface with fewer triangles.

#### Repair Mesh {#meshRepairButton mesh.repair icon=mesh-repair}

Closes the openings of a mesh and turns all triangles outwards. For badly damaged meshes, rebuild the surface.

#### Erase and Fill {#meshFillButton mesh.fill icon=mesh-fill}

Click a bump or a flaw. The triangles around it go, and a smooth patch closes the place.

#### Bridge Openings {#meshBridgeButton mesh.bridge icon=mesh-bridge}

Click a mesh near two openings to join them with a band.

#### Mesh Texture {#meshTextureButton mesh.texture icon=mesh-texture}

Raises bumps, hexagons, a knurl, ribs, waves or a picture on a mesh, or sinks them into it.

Click where the middle goes. The texture follows curved surfaces and ends at sharp edges. In a picture, white is high. Bumps, hexagons and ribs can grow from one end to the other.

#### Convert to Mesh {#solidToMeshButton mesh.from_solid icon=solid-to-mesh}

Turns a solid into triangles, to work on it with the mesh commands.

#### Point Cloud {#pointCloudButton icon=point-cloud}

Shows the points of a 3D scanner beside the model, with their colors. It reads XYZ, TXT, CSV, ASC, PTS, PTX, PLY and LAS files.

Choose the unit of the file and the place. The points stay in their own file, so keep it with the document. When a file has more than 10 million points, some are left out evenly. Right-click the cloud in the browser to change, hide or remove it.

#### Export {#exportButton exportAction file.export icon=export}

Saves all bodies in a format that you choose in the file window. See [Which file to export](#export).

1. Choose the format in the list of file types, or type the ending of the file name.

STEP and IGES files cannot hold a mesh. Spark Designer leaves it out and names it. Round faces become triangles in STL, 3MF, OBJ, PLY and glTF files.

#### Export STL {#exportStlButton exportStlAction file.export_stl icon=export-stl}

Saves all bodies as an STL file for 3D printing.

#### Export STEP {#exportStepButton exportStepAction file.export_step icon=export-step}

Saves all bodies as a STEP file, which other CAD programs can open.

The sizes, tolerances and other [annotations on the model](#annotations-step) are in the file, too.

## Material and checks {#checks}

The material of the document decides its mass. The commands in the **Inspect** tab measure and check the model without changing it.

#### Material {#materialChoice icon=material}

Sets the material of the whole document. It decides the mass and which finishes you can choose.

The list shows your favorite materials. Choose **All Materials** at its end to open the [Materials](#materialsButton) window.

The material is also printed on drawings and parts lists.

#### Materials {#materialsButton icon=material}

Shows more than 600 materials with their physical properties, and gives the document one of them.

On the desktop it is in the **Manage** tab. In Tablet mode it is in the **More** menu.

![The Materials window, with the categories on the left and the properties of the selected aluminum on the right.](images/materials.png)

1. Type a part of the name, a number such as **6061** or **1.4301**, or a standard. You can also choose a category on the left.
2. Select a material. Its properties are on the right, with the mass that your model has in it.
3. Click **Use for This Document**, or double-click the material.

Click the top of a column to sort the list, for example to find the stiffest or the lightest material.

**Add to Favorites** puts a material in the short list above the 3D view.

The materials are metals, plastics, materials for 3D printing, rubber, composites, foam, wood, glass, ceramic, stone, concrete, building materials and liquids. The properties are density, stiffness, strength, elongation, melting point, and how the material conducts and stores heat, expands and conducts electricity. A property that has no source is left out.

**Your own materials**

- **New** makes a material from values that you type. Only the name and the density are needed.
- **Copy** starts with the values of the selected material.
- **Edit** and **Delete** work for your own materials. The ones that come with Spark Designer stay as they are.

**The document keeps the values**

A document keeps all values of its material, not only the name. It opens the same way on another computer, and it keeps the numbers it was designed with when a later version of Spark Designer corrects a value. The list then shows the material twice, and the one of the document says **values of this document**. Use the other one to take the new values.

The values are typical ones for choosing a material and for first calculations. Real strengths depend on the supplier, the heat treatment and the thickness, so check the data sheet of your supplier before you build something that must hold. The source of the values is below the properties.

#### Body Material {#bodyMaterialButton icon=body-material}

Gives single bodies a material of their own. All other bodies have the material of the document.

1. Click **Body Material** in the **Manage** tab and select one or more bodies.
2. Type a part of the name in **Material** and choose one from the list. The first entry gives the bodies the material of the document again.

The model browser shows the material behind the name of the body, and the 3D view shows the body in its usual finish. Mass properties, the parts list, the cut list and new simulation studies use it.

A placed part has the material of its own file. Open that file to change it.

#### Measure {#measureButton tools.measure icon=measure}

Shows the size of the selected faces, edges and bodies. With two items, it also shows the distance and the angle between them.

1. Start the command. On the desktop it is in the **Inspect** tab. In Tablet mode it is at the bottom of the screen.
2. Select one or more items. A line in the 3D view shows the shortest distance between two items.
3. Click **Add to Total** to add the first value to a running total, and go on with the next item. **Clear Total** starts again, and **Copy** puts the values on the clipboard.
4. Close the panel to stop.

The distance is the shortest one between the two items. Corner points can be measured too. Measuring does not change the model.

**Use a measured value in a command:** right-click a length or an angle in a command panel and choose **Measure**. Click an edge to use its length, or two items to use the distance between them. For round edges and holes, the value is the diameter, or the radius if the panel asks for one. **Esc** goes back to the panel.

#### Mass Properties {#massPropertiesButton icon=mass-properties}

Shows the mass, the volume, the surface, the center of mass and the moments of inertia.

1. Click **Mass Properties** in the **Inspect** tab. The panel shows the values of all bodies together.
2. Select bodies to see only their values.
3. Check **Keep the center of mass in the view** and click **OK** to keep its sign, a circle with two dark quarters. It follows every change of the model. Open the command again to turn it off.

The mass comes from the [material](#materialsButton) of each body. Moments of inertia are around axes through the center of mass, in the directions of X, Y and Z. The smallest and the largest one do not depend on how the part is turned. Surfaces and meshes that are not closed have no mass.

#### Check Model {#validateButton icon=validate}

Finds faults in the geometry of one or more bodies, and colors them on the model.

| Color | Fault |
| --- | --- |
| Red | An open edge, where a surface ends. A solid has none |
| Orange | A tiny edge |
| Yellow | A face that is narrower than the limit |
| Purple | A damaged face, for example one that crosses itself |
| Blue | An edge where parts of a solid touch only along a line. Nobody can make that. Let them overlap, or move them apart |
| Teal | A hole or another round face that just reaches the next face, so that the wall between them has no thickness |

**Tiny is less than** sets the limit for edges and narrow faces. [Heal Surfaces](#healButton) repairs what it finds. The command is in the **Inspect** tab. On the tablet, it checks the solids, and the result appears in the status bar.

#### Draft Analysis {#draftAnalysisButton icon=draft-analysis}

Colors a body by how a mold releases it, and shows undercuts and walls that need more draft.

1. Choose the direction in which the mold opens, and the draft angle that the walls should have.
2. Read the colors in the panel. Blue comes off the cavity half and purple off the core half. Yellow comes off too, but has less draft than you want. Red is an undercut: something is in the way on both sides.
3. Close the panel to see the model as before.

It is in the **Inspect** tab, on the desktop only. The body is checked in small triangles, so the edge of a color can be a little off.

#### Find Similar {#findSimilarButton icon=find-similar}

Finds parts of the same form as the open part or the selected bodies, in a folder or in the vault.

Larger, smaller and mirrored ones count too, and the list says how the size differs. Assemblies are left out.

#### Wall Thickness {#wallThicknessButton icon=wall-thickness}

Colors a body by the thickness of its walls, and shows where they are too thin or too thick.

Set both limits. The thickness is measured from each spot of the surface straight through the wall. The panel also gives the thinnest and the thickest place. Beside a corner it looks along the next wall, so an edge shows up as thick. It is in the **Inspect** tab, on the desktop only.

#### Overhang Analysis {#overhangButton icon=overhang}

Colors a body by how it comes out of a 3D printer, and shows which places need support below them.

**Up in the printer** also lists the flat sides that the part can stand on, best first. Red needs support, and yellow is just within the angle. It is in the **Inspect** tab, on the desktop only.

#### Send to 3D Printing {#sendToPrinterButton icon=send-to-printer}

Opens a body in the program of your 3D printer, such as PrusaSlicer, OrcaSlicer, Bambu Studio or Cura.

Spark Designer lists the programs that it finds, on Linux also those from Flatpak. Choose **Another program** for any other. It is in the **Inspect** tab, on the desktop only.

#### Model Rules {#modelRulesButton icon=model-rules}

Checks the model against your own rules, such as the hole sizes that your shop can drill.

**Edit Rules** changes the list, and exports it for others. The rules stay for all documents on this computer. Click a line to see where the model breaks a rule. It is in the **Inspect** tab, on the desktop only.

#### Compare Versions {#compareVersionsButton icon=compare-versions}

Shows what is different between this model and another version of it from a file.

Green was added and red was taken away. The panel also lists the sizes and features that changed, when both files have a history, and the annotations that are new, gone, different, or on another face. It is in the **Inspect** tab, on the desktop only.

#### Cost Estimate {#costButton icon=cost-estimate}

Works out roughly what a part costs to make, from its sizes and the prices and speeds of your shop.

The prices have no currency, so use yours everywhere. Spark Designer remembers them. The result is a rough figure, not a quotation. It is in the **Inspect** tab, on the desktop only.

#### Zebra Stripes {#zebraButton icon=zebra-stripes}

Draws black and white stripes on a body, like the reflection of a wall of lamps.

Turn the view and watch the stripes where two faces meet:

| The stripes | The faces |
| --- | --- |
| Break off and go on elsewhere | Meet at an edge |
| Meet, but have a kink | Are smooth, but bend differently on each side |
| Run on without a kink | Go over into each other evenly |

More stripes show smaller faults. The body changes back when you close the panel. It is in the **Inspect** tab, on the desktop only.

#### Edge Smoothness {#smoothnessButton icon=edge-smoothness}

Finds gaps and sharp edges between faces, on one body or between several, and colors every edge by how smooth it is.

| Color | The faces |
| --- | --- |
| Red | Have a gap between them |
| Orange | Only touch (G0) |
| Yellow | Are tangent (G1), but bend differently |
| Green | Have the same curvature (G2) |
| Blue | Flow into each other (G3) |

- **Gap from:** open edges that are further apart than this have a gap. Those more than 0.5 mm apart don't belong together and are left out.
- **Tangent up to:** a smaller angle between the faces counts as smooth.
- **Leave out edges sharper than:** edges such as those of a box are meant to be sharp. They are only counted.

[Match Surface](#matchSurfaceButton) repairs edges that are not smooth. This check is only in Desktop mode.

#### Curvature {#curvatureButton icon=curvature}

Colors a body by how strongly its surface bends at each spot. Red bends outwards, blue bends inwards and grey is flat.

- **Show:** the strongest bend, the average of the strongest and the weakest, or both multiplied (Gaussian). In the last one, domes and bowls are red, saddles are blue, and everything that can be unrolled into a flat sheet is grey.
- **Full color at a radius of:** spots with this radius or a smaller one get the full color. A larger radius makes faint bends visible.

The panel also gives the smallest radius outwards and inwards. An end mill has to be smaller than the inward one. It is in the **Inspect** tab, on the desktop only.

#### Curvature Comb {#combButton icon=curvature-comb}

Draws lines along edges or a sketch. The more the curve bends at a spot, the longer the line is.

Select edges, or choose a sketch. Then look at the line that joins the ends:

| The joining line | The curve |
| --- | --- |
| Goes on evenly | Bends evenly |
| Has a step | Goes on in the same direction, but suddenly bends more or less, like a line into an arc |
| Changes the side | Swings from one side to the other |

**Longest line** sets the size of the drawing, and the panel gives the smallest radius. It is in the **Inspect** tab, on the desktop only.

#### Reflection {#reflectionButton icon=reflection-check}

Lets a body mirror its surroundings like chrome. Dents and uneven transitions bend the picture.

Choose the lamps of a studio, or sky and land. Turn the view, or turn the surroundings with **Turn**. It is in the **Inspect** tab, on the desktop only.

## Annotate tab {#annotate}

Puts sizes, tolerances, weld symbols and notes on the model itself, so that the model says everything needed to make and check the part. They belong to the faces and edges that they are on, and follow the model when it changes.

![A bracket with its sizes, datums, a position tolerance and a weld symbol written on the model.](images/annotations.png)

To add one:

1. Turn the model so that you see the face well. The annotation is written in a plane that faces you.
2. Click the button, then the face or edge.
3. Fill in the panel and click **OK**.

On the model:

- Drag an annotation to move it.
- Double-click it to change it. To turn it to the way you look now, check **Place it again for this view**.
- Click it to see which faces it is about. **Delete** removes it.
- The model browser lists all of them under **Annotations**. Right-click one there to hide it. A warning sign means that its face or edge is gone.

To show the annotations on a drawing, check **Annotations of the model** in [Base View](#baseViewsButton), or double-click a view that is there already. The view shows those that face the viewer.

### Annotations in STEP files {#annotations-step}

[Export STEP](#exportStepButton) writes the annotations into the file (AP242), so that programs for measuring and machining can read them. [Open](#openButton) and [Import](#importButton) read them from the STEP files of other programs, too.

| Annotation | In the STEP file |
| --- | --- |
| Size, datum, geometric tolerance | As data that other programs can work with, and as a picture |
| Two-row tolerances, all around, all over, datum targets | As data, and as a picture |
| Note, surface texture, weld symbol | As a picture, with its words as text that programs can search |
| [Annotation views](#newAnnotationViewButton) | With their camera, their annotations, and a flat section |
| Part number, revision, title, general tolerance, standard and general notes | As data about the part. Names of people and costs are not in the file |

- Hidden annotations are in the file as well.
- A tolerance that needs more than a number, such as `0.1/100`, or a datum that is not on the model, is written as a picture only.
- Beads that come from a weld symbol alone are not in the file. [Solid welds](#weldButton) are parts of their own and can be in it.
- A size without a number gets the one of the model. A note without a face stands where the file puts it.
- A size that does not fit the model comes in as a note with its number. Spark Designer leaves out what it cannot find the face or the words of, and says how many annotations that were.
- In an assembly, every copy of a part has the annotations from the part's own file, also its opposite hand. Each part can have a datum A. When such a file is read as one document, the letters of the other parts change to free ones.
- When a part of a file from another program stands in several places, only the first one gets the annotations.

#### Size {#modelSizeButton icon=model-size}

Writes a diameter, radius, length, distance or angle on the model, with its tolerance.

Pick a round face or edge, a straight edge, or two faces or edges for the distance or angle between them. The value always comes from the model. **Tolerance** says what it may be off:

- **General**: the general tolerance from **Settings**.
- **Symmetric**, **Upper and lower**, **Limits**: the values that you type.
- **Fit**: a class of ISO 286, such as `H7` or `g6`. The panel shows the limits. It knows sizes up to 500 mm.
- **Exact**: in a box. A geometric tolerance says how far the place may be off.
- **Reference**: in brackets, for information only.

**For all equal holes** counts the holes of the same body that are like the picked one, and writes their number before the size, such as `4X`.

A conical face, such as a countersink, has its angle as a size.

#### Hole Callout {#holeCalloutButton icon=model-hole}

Writes all about a hole as one size: its diameter, depth, counterbore, countersink and thread.

Pick the wall of the hole. With a counterbore or countersink, pick the narrow wall. The arrow then points at the outer rim. Everything comes from the model and changes with it. The tolerance that you choose is that of the diameter.

- **With depth, counterbore, countersink and thread** writes more than the diameter. Without it, the callout is a plain size.
- **For all equal holes** is on for a new callout, and puts the number of equal holes before it, such as `4X`. A hole that gets another size later is no longer counted, and [Check Annotations](#checkAnnotationsButton) says so.
- The [Inspection List](#inspectionListButton) has a line for the diameter and for each depth, counterbore, countersink and thread.
- In a STEP file, other programs get the diameters, the depths of the hole and its counterbore, and the angle as sizes of their own, and the whole callout as text. The thread and its depth are only in the text, because the standard has no size for them.

#### Note on the model {#modelNoteButton icon=model-note}

Writes a text with an arrow to a face or an edge.

#### Datum on the model {#modelDatumButton icon=model-datum}

Names a face, or the axis of a hole or shaft, that geometric tolerances refer to.

It gets the next free letter. I, O and Q are left out. Pick two faces for a datum in the middle between them.

#### Geometric Tolerance on the model {#modelToleranceButton icon=model-tolerance}

Limits the form, the direction or the place of a face, a hole or a shaft.

Choose what it limits, and type the tolerance and up to three datums. **Round zone** is for the axis of a hole or shaft.

Letters in brackets become signs: `(M)` and `(L)` for the most and the least material, `(P)`, `(F)`, `(T)`, `(U)`, and `(ST)` for a statistical tolerance. **Goes** puts the circle for all around or all over at the arrow. **Second row** adds a tighter tolerance below the first: *Composite* shares its sign, and any other choice has its own.

**For all equal holes** appears for a hole that has others like it. It writes the number of holes above the frame, such as `4X`, and the tolerance then counts for each of them in [Open Faces](#checkControlButton), the [Inspection List](#inspectionListButton) and the [Tolerance Stack-up](#stackUpButton). It is already on when a size of this hole is about all of them.

#### Surface Texture on the model {#modelSurfaceButton icon=model-surface}

Says how smooth a face has to be, such as `Ra 3.2`.

#### Weld Symbol on the model {#modelWeldButton icon=model-weld}

Says how the parts are welded at an edge or a face.

The inputs are those of [Weld Symbol](#weldSymbolButton) on a drawing.

**Places** is the number of equal welds that the symbol stands for, such as 4 for the feet of a table. The symbol then says TYP 4 PLACES, and the Weld Table counts all four.

Pick **both faces of the joint** to get the weld itself. The faces must form an inside corner for a fillet, or lie edge to edge for a groove. The panel then shows the length and the weight of the weld, with the density of the document's material.

- **Size** of a fillet: `6` for both legs, `6x8` for two different ones in the order of the faces, or `a4` for the thickness from the root to the face.
- **Length:** leave it empty to weld the whole joint. `30` is one piece in the middle, `30-60` a piece of 30 every 60, and `3x30 (60)` three pieces with gaps of 60.
- **Other side** is the back of the same wall. **All around** welds every wall of the part that meets the larger face.

Fillets appear as beads in the 3D view and in the views of a drawing. They are only a picture: they do not change the weight or the export of the model, and they end square at corners. Grooves have a length, and a weight for square, V and bevel grooves with a depth, but no bead. For welds that are really there, with grooves, clean corners, weight and strength, use [Weld](#weldButton). [Weld All Joints](#weldAllButton) turns the weld symbols of a model into such welds.

See it done step by step: [Weld Symbol - fillet welds on a frame](#example-023).

#### Check Annotations {#checkAnnotationsButton icon=annotation-check}

Looks for annotations that are missing, wrong or in conflict with each other.

It finds, for example, a tolerance that names a datum that does not exist, an exact size without a geometric tolerance, a flatness that allows more than the size does, a tolerance on the wrong kind of face, and faces that nothing says anything about. Click a line to see where it is. It does not replace a review by someone who knows the part.

#### Open Faces {#checkControlButton icon=annotation-control}

Colors the faces by whether the annotations say how large they are and where they are.

- **Green:** size and place are given.
- **Yellow:** something is missing, such as the place of a hole that has only a diameter.
- **Red:** nothing is written about the face.

Spark Designer starts at the datums and follows the sizes with a tolerance, positions and profiles from there. A profile of a surface that goes **all over** holds every face, which is a quick way to cover the faces that do not matter much. Exact sizes alone count for nothing, because only a geometric tolerance says how far they may be off. Cones and freeform faces need a profile. Click a line to see its face.

The check does not say whether the tolerances are good ones. [Check Annotations](#checkAnnotationsButton) looks for mistakes in them.

#### New View of annotations {#newAnnotationViewButton icon=annotation-view}

Keeps the camera, an open section, what is hidden, and some of the annotations under a name, such as one view for each side of a part.

Turn the model the way you want it, and choose what the view shows: the annotations that can be read from there, all that are shown now, or none yet. While the view is shown, new annotations belong to it. Right-click an annotation to show it in the view or to leave it out. The views are listed in the browser below **Representations**, where a double-click shows one and **Default** shows everything. STEP files and web pages have them too.

#### Choose for View {#annotationsInViewButton icon=annotation-view-edit}

Lets you check which annotations the view that is shown has.

#### Web Page {#modelWebPageButton icon=model-web-page}

Saves the model with its annotations as one file that every web browser opens, for people who have no CAD program.

The page shows the model, which they can turn, zoom and move, with all annotations, the annotation views, the general notes, and the part number and revision. A click on a face lists what is written on it, and a click on an annotation marks its faces. Nothing has to be installed, and the page works without a connection. Send it by mail or put it on a server.

The page has triangles, and no exact shape, features or sketches. For making the part, send a STEP file with it. Hidden bodies are left out.

#### Inspection List {#inspectionListButton icon=inspection-list}

Lists everything that has to be measured, and saves it as an Excel or CSV table, or as a QIF file for the programs of measuring machines.

Every size, tolerance, surface texture, weld and note gets a number. It keeps that number in later revisions, and the number of one that you delete is not used again, so old reports still fit. Datums, exact sizes and reference sizes are not measured and have none. The table says what may be measured at least and at most, with the general tolerance, and has empty columns for the results, as in a first article inspection.

QIF (version 3.0) has the datums, the faces, and the tolerances as data, and no shape.

#### Suggest {#suggestTolerancesButton icon=tolerance-advice}

Suggests datums and geometric tolerances for a part, each with the reason for it.

Uncheck what you do not want, then choose **OK**. The values come from the size of the part and the clearance of its screw holes. Someone who knows what the part is for has to review them. On the desktop only.

#### Annotate by Rules {#annotateByRulesButton icon=annotation-rules}

Writes the sizes, tolerances and datums of a part by a table of rules, so that all parts of a company are annotated the same way.

Choose the rules. The list shows what they ask for and the part does not have yet, each with the number of its rule, and the 3D view shows it on the part. Uncheck what you do not want, then choose **OK**. Equal holes get one annotation together. When a rule needs datums and the part has none, Spark Designer chooses them as Suggest does.

There are two sets of rules to start from, one for ASME and one for ISO, both for general machining. Their values are those of the standards and of usual practice. Someone who knows your parts has to review them.

**Edit Rules** shows the table. Choose **Copy** to make rules of your own, which this computer keeps for all documents. Each line says for what it is, the range of sizes, what to write, and the value:

| For | The range means | Can write |
| --- | --- | --- |
| Holes: all, for screws, threaded, or with a counterbore or countersink | Diameter | Diameter, hole callout, position, surface texture |
| Round outer faces | Diameter | Diameter, cylindricity, runout around the first datum, surface texture |
| First datum | Longest side | Flatness or cylindricity, surface texture |
| Other datums | Longest side | Perpendicularity to the first datum, surface texture |
| Face across from the first datum | Longest side | Parallelism, surface texture |
| Outer sizes | Distance | Length, width and height of the part |
| All flat faces | Longest side | Flatness, surface texture |

A range starts above its first number and includes its last one. Of the rules for the same annotation, the first one that fits counts, so put special rules above general ones. The value of a size is a fit such as *H7*, *+0.2/0*, *±0.1*, *exact*, or nothing for the general tolerance. The value of a position can be *by screw*: the tolerance is then the play of the screw in its hole, for the usual clearance holes from M2 to M30. Holes of other diameters go on to the next rule.

The rules also have the standard, the general tolerance and the general notes. Uncheck *Also set standard, general tolerance and notes* to leave those of the document. On the desktop only.

**After a change.** When the part or the rules have changed, run the command again. It then lists only the differences:

- What is missing, as before.
- *Change*: an annotation that the rules have written and that needs another value or other holes now, with its old and its new text. It keeps its place, its number for the inspection, and the texts that you added beside its size.
- *Remove*: an annotation that no rule asks for now, or whose face is gone.
- *Written by hand*: an annotation of your own that says something else than the rules. It has no check mark. Check it when it should follow the rules from now on.

An annotation that the rules have written becomes yours when you change what it says or its faces. Moving its text does not count. The command never takes away what you wrote, and datums stay as long as their faces do. All changes together are one step for Undo.

A document keeps the name of its rules and what they said. When they say something else now, the panel and [Check Annotations](#checkAnnotationsButton) tell you so.

**Sharing the rules.** There are three ways, all in the window of **Edit Rules**:

- **Save As** writes the rules to a file, and **Open** reads such a file on another computer. When you have rules with the same name, it asks whether to replace them.
- **In Excel**: choose *Excel* as the type of file under **Save As**. Change the lines of the table, add others, and read the file with **Open**. Keep the names in the first column and under *Write* as they are in the window of the rules. If something cannot be read, Spark Designer names the row. A CSV file with the same rows works too.
- **In Spark Vault**: an administrator of the vault checks **Share with everyone who connects to the vault** and chooses **OK**. Everyone who connects has these rules from then on, and gets every later change. They stay on the computer without a connection, until you connect to another vault. Only administrators can change or delete them. Everyone else can choose **Copy** to make rules of their own. Uncheck the box to take the rules back from the others.

When the vault shares rules that have the name of your own ones, yours get the ending *own*. If someone else changed the rules of the company while your window was open, Spark Designer refuses yours and says so. After someone shares rules in a Google Drive vault, everyone needs this version of Spark Designer or a newer one to open it. A Spark Vault server has to be of this version too.

#### Tolerance Stack-up {#stackUpButton icon=stack-up}

Works out how far a gap, a distance or an angle can be off, through all sizes and touching parts between two faces.

Pick two faces, holes or edges. Spark Designer looks for the shortest chain from one to the other. It follows the sizes on the model, exact sizes with their tolerance of position or profile, faces of two parts that touch, and pins in holes. The parts of an assembly bring the sizes from their own files. Where no size is written, it takes the distance from the model with the general tolerance.

**A distance at an angle to the sizes**, such as from hole to hole across a plate, goes by way of the sizes in both directions. Each of them counts by the part that points along the distance, and the list says by how much, such as *counts by 0.80*.

**Work out the** angle instead of the distance to see how far two faces or holes can tilt. It is chosen by itself when they are not parallel, and the values are degrees then. The chain follows angles that are written, and tolerances of squareness, parallelism, angularity and position over the length of their face. A distance between parallel faces counts too, because it has to be right all over the face. Parts that lie on each other pass the angle on, and a pin tilts in its hole by its play. Of the two angles between two faces, the smaller one counts.

The result has three answers. **Worst case** is when every size is off to the same side. **Statistical** is what 99.73 % of all assemblies keep to, by the root of the sum of squares. **Simulated** puts 100,000 assemblies together by chance and counts, and the chart shows them. Type what the distance must keep to, and the panel says whether it does, how many of a million do not, and what would help. Cp and Cpk above 1.33 usually count as good.

The list shows each step with its share of the spread, so the size that matters most is easy to see. Click a step to see it on the model. Type another tolerance under *Try ±* to see what it changes. This does not change the annotation. *Spread of the sizes* says whether most parts are near the middle of the tolerance, and *Cp of the sizes* how well the maker holds it.

![The panel of a tolerance stack-up](images/stack-up.png)

Distances and angles are worked out on their own: what a tilted part adds to a distance does not count, and neither do bending and flatness. A pin can move by half of its largest play to each side.

#### Annotation Settings {#annotationSettingsButton icon=annotation-settings}

Sets the standard, the general tolerance of the part and the height of the letters.

**Standard** is ASME Y14.5-2018 for new parts, or ISO. It decides how numbers and signs are written and what **Check Annotations** looks for.

The general tolerance applies to every size without one of its own. The classes f, m, c and v are from ISO 2768-1, and A to D from ISO 13920 for welded parts. **By the number of decimals** is usual with ASME: a size written as 5.25 gets the tolerance for X.XX. The title block of the drawing shows these tolerances.

**General notes** are about the whole part, such as how to treat edges without a size. STEP files and web pages have them.

**Show what is written on the parts** is there in an assembly whose parts have annotations in their own files. It shows them in the 3D view, on every copy. Change them in the file of the part.

#### Show or Hide Annotations {#showAnnotationsButton icon=annotations-show}

Shows or hides all annotations in the 3D view. Drawings show them anyway.

## Tools tab {#tools}

Holds your preferences, the settings of the document, and what you change about commands.

#### Measure {#toolsMeasureButton icon=measure}

Shows distances, angles and radii between what you click.

It is the same command as [Measure](#measureButton) in the Inspect tab.

#### Application Options {#optionsButton icon=options}

Opens a window with what you prefer in every document. **Apply** shows a change without closing the window.

- **General:** the note beside the pointer, the list of commands while you type letters, how long Spark Designer waits before it starts a command or offers [Select Other](#select), how close to a line you have to click, how many files the Home page remembers, and whether Spark Designer looks for [new versions](#updates).
- **Save:** whether and how often Spark Designer keeps [copies of unsaved changes](#automaticSavingAction).
- **Colors:** light or dark.
- **Display:** the visual style, the projection, smooth turns, the view cube and the direction of the mouse wheel.
- **Sketch:** whether the view turns to a sketch when it opens, whether the signs of constraints show, and whether the first dimension scales a new sketch.
- **Assembly:** whether the first part is placed at the origin and grounded, whether [Place](#placeButton) copies a part into the file or links it, and whether the file [keeps copies](#one-file) of linked parts.
- **New Documents:** millimeters or inches, and which axis points up.

#### Document Settings {#documentSettingsButton icon=document-settings}

Sets the unit, the material and the drawing standard of this document only.

They are saved with the document. [Application Options](#optionsButton) has the unit of new documents.

#### Customize {#customizeButton icon=customize}

Gives commands your own keys, and makes your own ribbon panel and right-click menus. Every change works at once.

- **Ribbon:** choose commands and the tab where they appear. They come in a panel named **My Commands** at the right end of that tab.
- **Keyboard:** select a command, press the new keys, and select **Assign**. The window says when another command already has them.
- **Marking Menu:** choose a situation, such as a selected face, then one of the eight places, and then the command for it.

**Export** saves your changes in a file, and **Import** reads them on another computer. Each page can go back to how Spark Designer comes.

#### Shortcuts {#shortcutsButton icon=shortcuts}

Lists the keys of all commands, and lets you change them.

The most useful ones are also under [Keyboard shortcuts](#shortcuts).

#### SpaceMouse {#spaceMouseButton icon=spacemouse}

Sets up a 3Dconnexion SpaceMouse: its speed, the direction of each movement, what zooms, and its buttons.

On Windows, a SpaceMouse moves the view while Spark Designer is the active window. The model follows the cap as if you held it in your hand:

- Push the cap right or left, or pull it up and press it down, to move the model the same way.
- Push the cap away from you to zoom out, and pull it towards you to zoom in.
- Tilt or twist the cap to turn the model the same way. It turns around its middle while you can see all of it, and otherwise around what is in the middle of the view.

On a drawing sheet, the cap moves and zooms the sheet.

The windows are laid out like those of 3Dconnexion. The picture of the cap moves with yours. Changes work at once, and Spark Designer remembers them when you select **Close**.

- **Speed** sets how fast everything moves.
- **Advanced Settings** turns moving and rotation on or off, chooses what zooms, and has a speed for each of the six movements. If a movement goes the wrong way, select **Reverse** beside it. **Dominant** follows only the strongest movement at a time. In **Fly Mode** the cap moves the camera instead of the model.
- **Buttons** chooses the command of each button. Select a command, then type a part of the name of another one.

**Test Device** opens a window to check the SpaceMouse:

- A picture of the cap moves the way you move yours, and a part beside it moves with your settings.
- A bar for each movement shows its strength, and the lowest and highest value it has reached. A good device gets near -350 and 350.
- Each button lights up while you press it, and keeps a colored frame afterwards.

While this window is open, the SpaceMouse does not move your model and its buttons run no commands. **Start Again** clears the results.

## Assemble tab {#assemblies}

An assembly is a document that holds parts from other files. A part can be used many times, and every copy follows its file. You can also draw bodies in the assembly itself.

The tab is there in every assembly. To start one, click **Assembly** on the [Home page](#home) or choose **File > New Assembly**.

Save each part as its own document first. Keep the parts in the folder of the assembly, or in folders next to it: then you can move or copy them all together.

#### Place {#placeButton asm.place icon=insert-component}

Adds a part, or another assembly.

1. Choose the part. Spark Designer offers those of [this file](#one-file) first, and **Another File** opens the file window.
2. For a part from another file, choose **Copy into This File**, or **Link** when other assemblies use it too. The part then hangs on the pointer.
3. Click where it goes. Every click adds one more.
4. Press **Esc** or **Enter** when you have enough.

Right-click before you click to turn the part by 90° around X, Y or Z, or to choose **Place Grounded at Origin**. When the file has a [Table of Sizes](#configurationsButton), the same menu has its versions. Each copy keeps its own version, and the bill of materials lists the versions apart.

A **Grounded** part stays where it is, and other parts are moved to fit it. Ground at least one part: right-click it in the browser and choose **Grounded**. To always start with the first part grounded at the origin, turn that on in the [Application Options](#optionsButton), on the page **Assembly**.

To type the place of a part, or to change its version, double-click the part in the browser. On the tablet, Place opens that panel right away.

See it done step by step: [Place - ground the first part and turn the second](#example-031).

#### Create {#createPartButton asm.create icon=create-part}

Makes a new part right in the assembly, where you can see what it has to fit to.

1. Save the assembly once. Its new parts go into the same file.
2. Select the flat face that the part starts on, if there is one, and click **Create**.
3. Type the name of the part, and choose **OK**. The part opens, still empty, with the assembly drawn faintly around it.
4. Model the part. Then choose [Return](#returnToAssemblyButton).

The XY plane of the part lies on the face or the plane that you chose. The part does not stay on that face when the face moves later: hold it with [Constrain](#constrainButton) if it should.

#### Edit in Place {#editInPlaceButton asm.edit_in_place icon=edit-in-place}

Changes the selected part with the assembly drawn faintly around it.

All tools for parts work as usual, and only the part can be changed. **Return to** at the bottom of the window saves the part and goes back to the assembly, where all copies of the part show the change.

- In a sketch, [Project Geometry](#sketch.project) also takes edges of the assembly. They are copied: they do not follow the other part when it changes.
- A part with a [Table of Sizes](#configurationsButton) opens in the version that is placed. Your changes go into that version.
- The faint parts are where they were when you started.

#### Show Assembly {#surroundingsButton asm.surroundings icon=show-assembly}

Shows or hides the assembly around the part that you edit in place.

#### Make Part {#makePartButton asm.make_part icon=make-part}

Turns a body that you modeled in the assembly into a part of its own.

Select the body, click **Make Part** and choose the file. The features of the body move into the part, with the parameters that they use, so the part can still be changed. The assembly keeps one placed part in the same place.

When another body needs the same features, they stay in the assembly, and the part has only the finished solid. Spark Designer says which of the two it did.

#### Update Parts {#updateComponentsButton asm.update icon=update-parts}

Reads the part files again and takes over what has changed since the assembly was opened.

Opening an assembly shows its parts as it was saved with them, and a message names those that have changed since. When you come back to the tab of an assembly and a part was saved in the meantime, a message names it. The assembly shows the old part until you choose **Update Parts** or [Local Update](#localUpdateButton).

When a file is missing, the assembly shows the [copy that it keeps](#one-file). Without a copy, the part is marked in the browser. Put the file back and choose **Update Parts**.

#### Open Part {#openPartButton asm.open_part icon=open-part}

Opens the file of the selected part, so that you can change it.

To see the assembly around the part, use [Edit in Place](#editInPlaceButton) instead.

The part opens in its own [tab](#documentTab). Save the part when it is done, and choose **Return**.

#### Return {#returnToAssemblyButton asm.return icon=return-to-assembly}

Goes back to the assembly that the part was opened from. All its copies there show the saved changes.

After [Edit in Place](#editInPlaceButton) it saves the part first.

#### Replace {#replaceComponentButton asm.replace icon=replace-component}

Puts another part in the place of the selected one.

Choose the file of the new part. When the old one is placed several times, Spark Designer asks if all of them are meant. Constraints stay, but one that was on a face or an edge of the old part may not find it on the new one. Then it has a warning sign: double-click it and pick the face again.

#### Free Move {#freeMoveButton asm.free_move icon=free-move}

Takes a part out of the way by hand, whatever holds it in place. The letter **V** starts it.

1. Click **Free Move**.
2. Drag the part. Drag more parts if you like.
3. Press **Esc** when you are done.

The relationships only wait. The part goes back with the next change of the assembly, when you drag it without this command, or with [Update Parts](#updateComponentsButton). Until then you can pick faces on it that were hidden before. A part that nothing holds stays where you put it. A grounded part stays there too, and takes the parts along that hang on it.

#### Free Rotate {#freeRotateButton asm.free_rotate icon=free-rotate}

Turns a part by hand, whatever holds it in place. The letter **G** starts it.

1. Click **Free Rotate**, then the part. A ring appears around it.
2. Drag inside the ring to turn the part any way, or on the ring to turn it like a wheel. The marks at the left and right turn it only sideways, and those at the top and bottom only up and down.
3. Click another part to turn that one, or press **Esc**.

As with [Free Move](#freeMoveButton), a part that relationships hold goes back with the next change.

#### Free Mode {#freeModeButton asm.free_mode icon=free-mode}

Lets the whole assembly go. Its parts fall and swing on their joints in real time, and you can pull them with the mouse.

1. Click **Free Mode**.
2. Drag a part to pull it. Grounded parts hold still.
3. In the bar at the top, choose which way the parts fall, or **No gravity**. **Collisions** makes parts stop each other, except those that a joint connects.
4. Click **Put Everything Back**, or press **Esc**. Every part is then exactly where it was. **Keep Position** leaves them where they are now, as one step for Undo.

For a motion with motors, numbers and graphs, use the [Motion tab](#motion).

#### Grid Snap {#gridSnapButton asm.grid_snap icon=grid-snap}

Moves and turns the selected part in steps of a length and an angle that you type.

1. Select the part and click **Grid Snap**.
2. Set **Step** and **Turn by**.
3. Drag an arrow on the part, or type a place, and choose **OK**.

#### Rectangular {#assemblyPatternButton icon=pattern-rect}

Repeats a placed part in rows and columns, with the panel of the [pattern for bodies](#rectangularPatternButton).

Each copy is a body of its own and follows the original part. Constraints and joints hold the original, not a copy.

#### Circular {#assemblyCircularButton icon=pattern-circ}

Repeats a placed part around an axis, with the panel of the [pattern for bodies](#circularPatternButton).

#### Mirror {#assemblyMirrorButton icon=mirror}

Adds the opposite hand of a placed part on the other side of a plane.

A left hand made from a right hand is another part to make. The model of the part stays in one file.

#### Content Center {#fastenerButton icon=fastener}

Adds a standard part from the library, metric or in inches, such as a screw, pin, bearing, O-ring, extrusion or board.

[Custom parts](#customPartsButton) that you added are there too. The library has 324 kinds of parts in about 7,100 sizes. Spark Designer builds each part from its dimensions when you place it, so there are no part files to install or to keep with the assembly.

1. Choose **Units**, **Category** and **Type**. Each type shows its standard, such as ISO 4017 or ASME B18.2.1. Or type a few letters of a name, a standard or the model of a hobby part under **Find** and choose from the list.
2. Under **Sits on**, click the edge of a hole, a round face or a flat face. On a hole or shaft, Spark Designer also picks the largest size that fits, and for a screw the length that the parts under its head need. Without a pick, type the place under X, Y and Z.
3. For the same part in several places, click them all, on any part of the assembly. **Select Equal Holes** adds the other holes of the same size on the same level. One **OK** puts a part in each place, and one Undo takes them all away.
4. Change **Size** and **Length** where needed. **Turn over** puts the part in from the other side.
5. Choose the **Material**. The first one is what the part is usually made of. The panel shows its density, stiffness and strength, and the mass of the part.
6. Choose **OK**, or **+** to place another one.

Parts that are placed together are all alike. If the places need screws of different lengths, all get the longest one, and the panel says so. Afterwards each part is changed on its own.

On a hole or shaft, an [Insert constraint](#constrainButton) holds the part there, so it goes along when the hole or the part around it moves. To let go, delete the constraint in the browser. On a flat face, the part only stands in its place.

The categories are:

- **Bolts and screws**: hex, flange, structural, socket, low head, button, countersunk, shoulder, slotted, cross recessed, carriage and lag screws, and eye bolts.
- **Set screws and rods**: flat, cone, dog and cup points, and threaded rod in any length.
- **Nuts**: hex, thin, heavy, lock, flange, castle, cap, wing, square and coupling nuts.
- **Washers**: plain, small, large, hardened and spring lock washers, and taper washers for beams and channels.
- **Pins**: clevis pins, cotter pins, hitch and detent pins, and dowel, taper, slotted, grooved and coiled spring pins.
- **Rivets**: round head, countersunk and blind rivets.
- **Retaining rings**: rings for shafts and bores, and E-clips.
- **Structural steel**: beams, channels, angles, tees, tubes, pipe and bars in any length.
- **Bearings**: ball, self-aligning, roller, tapered, needle and thrust bearings, inserts with pillow blocks and flanges, and plain bushings.
- **Linear motion**: linear ball bearings, shafts and their supports, and profile rails with carriages.
- **Aluminum extrusions**: T-slot and V-slot sections in any length.
- **Extrusion hardware**: T-nuts and T-bolts, brackets, plates, corners, end caps, slot covers, feet, casters, hinges, handles and wheels.
- **Keys**: parallel, taper and Woodruff keys.
- **O-rings**: AS568 and ISO 3601 sizes, and plain metric sizes.
- **Hobby motors**, **Hobby servos**, **Hobby batteries and speed controllers**, **Hobby electronics** and **Hobby propellers and tubes**: parts for drones, model airplanes and model rockets, by maker and model. See below.
- **Construction lumber**: boards, framing lumber, timbers, decking, and plywood, OSB and MDF sheets in their real sizes. A 2 x 4 is 1.5 by 3.5 inches.

Inch screws come with coarse (UNC) and fine (UNF) threads. The 3D view draws the threads of screws, rods and nuts, and the solid stays a plain cylinder as wide as the outside of the thread. That keeps large assemblies fast. Check **Cut the thread into the solid** to model the thread of one part, for example to 3D print it. The thread of a lag screw is only drawn. A bill of materials counts parts with and without a cut thread as the same part. The outer sizes of extrusions and their slots are those that makers publish. The hollows inside differ from maker to maker, so they, the insides of bearings and hardware without a standard, such as brackets, are drawn as a likeness. The mass follows from that shape. The strength of lumber depends on its grade. Check the dimensions against the standard or the maker's data before you order or build something critical.

Hobby parts are real products, and the list shows them with both units. The panel says what a part does, what it weighs, and on which page of the internet its values are, so that you can check them. Spark Designer counts the weight of the maker in the mass, the center of gravity and the bill of materials, which also gets the maker and the order number. Without a published weight, the mass follows from the shape and the material. The parts are drawn in a simple form with the outer size of the maker. The panel names what is only drawn in the usual form, such as the height of a board or the end of a shaft. Measure that on the part itself before you make something that has to fit it. Prices are not in the library, because they change: add a column **Cost** to the bill of materials and type them there.

To put a washer under a bolt, place the washer on the hole first, then place the bolt on the edge of the hole in the washer. A part stays where it was placed when the body under it changes later.

To change the size, length or place, double-click the part in the browser.

See it done step by step: [Content Center - steel beam](#example-001), [Content Center - generate a bolt, washers and nut](#example-007), [Content Center - washers and socket head screws](#example-016).

#### Custom Parts {#customPartsButton icon=custom-parts}

Adds your own parts to the Content Center, for example castings, bent sheet metal, special extrusions or parts from a supplier.

1. Open or model the part. Files of other programs, such as STEP, can be opened too. Model it so that it sits on the XY plane at the origin, because that point goes onto the hole or face that you pick when you place it.
2. Click **Custom Parts**, then **Add Open Part**. **Add Files** takes several Spark Designer files at once.
3. Type a name, and choose the **Process** that makes the part or type your own. Part number, supplier, material and notes are optional. A bill of materials shows the part number, the material and the notes.
4. Choose **OK**.

The part is now in the [Content Center](#fastenerButton) under the category **Custom parts**, sorted by process. **Place** in this window goes there right away.

The Content Center keeps a copy, so later changes to your own file don't reach it. To change the part, choose **Open**, change it and save it. Or add it again with the same name: Spark Designer asks before it replaces the part. Assemblies that use the part can take over the change with **Update Parts**.

**Edit** changes the texts and the material. **Remove** takes the part off the list. Its file stays in the folder, because assemblies can use it.

**Folder** keeps the parts in another folder, for example on a shared drive, so that several people use the same ones. The parts that are there already stay in the old folder.

#### Assemble {#assembleButton asm.assemble assembleFlip assembleApply assembleOk assembleCancel icon=assemble}

Holds two parts together with two clicks. Spark Designer picks the constraint that fits, and a small box beside the pointer changes it.

1. Click **Assemble**, then a face, an edge or a corner of a part.
2. Click the place on the other part. The parts move together at once.
3. If you need something else, choose another constraint or joint in the box, type a distance or an angle, or turn it round with **Flip**.
4. Click the next two places, or press Enter to end.

| You click | Spark Designer chooses |
| --- | --- |
| Two round edges | Insert |
| Two flat faces that look the same way | Flush |
| Two other flat faces | Mate |
| A flat and a round face | Tangent |
| Two round faces, straight edges or corners | Mate |

Esc takes back the pair that is still open, and ends. [Undo](#undoButton) takes back the pairs before it, one by one.

#### Constrain {#constrainButton asm.align icon=constrain}

Holds two parts together at their faces, axes or edges, and keeps them so when the parts change.

1. Choose the type.
2. Click a face or an edge of one part, then of the other. A round face or a round edge stands for its axis. Near a corner, the middle of an edge or the center of a round edge, a green dot appears: click there to hold that point.
3. Type a distance or an angle if you need one, and choose **OK**.

| Type | What it does |
| --- | --- |
| Mate | Puts two flat faces against each other, or lines up two axes |
| Flush | Makes two flat faces level, facing the same way |
| Angle | Keeps an angle between two faces or axes |
| Tangent | Makes a round face touch another face |
| Insert | Puts a round edge onto another one, such as a bolt in its hole |
| Symmetry | Keeps two parts at the same distance from a plane in the middle, one on each side |
| Transitional | Keeps a round or flat face on the side faces of another part, as a pin that runs along an outline |

You can also use the planes, axes and center of a part, its work features, and those of the assembly. Click them in the browser while the panel asks for a place. Those of a part are in the **Origin** folder below it.

The part that is not grounded moves. Each constraint is a step in the browser: double-click it to change it, or delete it to let go. Point at a part in the browser to see in how many ways it can still move. When a new constraint contradicts the others, Spark Designer says so and leaves it out.

With **+**, the next constraint starts with the same type.

In a document without placed parts, Constrain moves one body once. Choose the face that stays and the face that moves from the lists.

See it done step by step: [Place and constrain - join two flanges](#example-006), [Ground, Mate and Flush - fit a shaft in a hub](#example-008), [Place, Mate and Flush - assemble a bearing housing](#example-015), [Constrain - fit a beam to a column with Insert and Angle](#example-032).

#### Joint {#jointButton asm.joint icon=joint}

Connects two parts so that they can still move, such as a hinge or a slide.

Pick a face or an edge of each part, as for [Constrain](#constrainButton). While you point at one, a green dot shows the corner, middle or center where the parts will meet. Move the pointer to choose another one.

| Type | How the parts can move |
| --- | --- |
| Rigid | Not at all |
| Rotational | Turn about an axis |
| Slider | Slide along an axis |
| Cylindrical | Turn about an axis and slide along it |
| Planar | Slide and turn on a face |
| Ball | Turn in every direction about a point |

**Limit the turn** and **Limit the slide** stop the motion at both ends. **Hold it at a position** moves the joint to the values you type and keeps it there.

In a document without placed parts, Joint connects two bodies at faces from the lists, and offers the first four types.

#### Show {#showRelationsButton asm.show_relationships icon=relations-show}

Shows a small sign in the 3D view for each constraint and joint, so that you see what holds a part.

Select one or more parts first to see only theirs. Without a selection, all are shown.

- Point at a sign to read its name and its parts. Click it to select the parts.
- Double-click it to change the constraint. The right-click menu also drives, suppresses or deletes it.
- A sign with a red frame belongs to a broken constraint. Point at it to read why.

#### Show Sick {#showSickButton asm.show_sick icon=relations-sick}

Shows signs only for the constraints and joints that are broken, such as after a face is gone.

#### Hide All {#hideRelationsButton asm.hide_relationships icon=relations-hide}

Takes the signs of constraints and joints away again.

#### Drive {#driveConstraint icon=play}

Moves a constraint or a joint through its values and takes the parts along, so that you see how a mechanism runs.

1. Right-click a constraint or a joint in the browser and choose **Drive**.
2. Type where it starts and ends. An angle can go on past 360 degrees.
3. Press **Play**. The other buttons play backwards, go one step, or jump to an end.
4. **OK** leaves the parts where they are now. **Cancel** puts them back.

| Setting | What it does |
| --- | --- |
| Step | How far one step goes. Smaller steps are slower |
| Pause | How long each step stays, in seconds |
| Runs | How many times it plays |
| There and back | Returns to the start before the next run |
| Stop where parts touch | Stops at the first contact, and says which parts have met |

You can drive Mate, Flush, Insert and Angle constraints, and Rotational, Slider, Cylindrical and Planar joints. Parts of a [contact set](#contactSetButton) always stop each other. To keep a run as a video, use [Animation](#animationButton).

#### Motion {#motionButton icon=motion}

Links the motion of parts that are connected by joints, so that a mechanism runs as a whole.

First connect the parts with [Joint](#jointButton). Then click **Motion**, choose the type, and fill in what it needs:

| Type | Needs |
| --- | --- |
| Gears or belt | Two joints that turn, and the numbers of teeth. For a belt, use the diameters of the wheels as whole numbers and tick **Both turn the same way**, as for a gear inside a ring gear |
| Rack and pinion | A joint that turns, one that slides, and the slide for one full turn |
| Screw | A cylindrical joint and the slide for one full turn, which is the pitch of the thread |
| Cam and follower | A side face of the cam, and the round or flat face of the part that follows it. That part also needs a slider joint |
| Pin in a slot | A wall of a slot with two round ends, straight or curved, and the round face of the pin |

Drag one of the parts with the mouse, or hold its joint at a position, and the others follow. [Animation](#animationButton) makes a video of it.

- The parts keep their present position when you add the motion. Turn the gears until their teeth fit before you link them.
- Gears, racks and screws follow the numbers that you enter, not the shape of the teeth or the thread.
- A cam must be flat, with the same outline all the way through. The follower stays on the cam even where a real one would lift off.

#### As-built Joint {#asBuiltJointButton asm.as_built_joint icon=as-built-joint}

Joins two parts where they are, without moving them. Use it when the parts already lie in the right place, such as in an imported assembly.

1. Choose how the parts can move, as for [Joint](#jointButton).
2. Click the face or the edge that the joint turns about or slides along.
3. Click the other part, and choose **OK**.

The present position counts as 0, for **Hold it at a position** and for the limits. When you pick another face later, the joint starts again from where the parts are then.

#### Rigid Group {#rigidGroupButton asm.rigid_group icon=rigid-group}

Keeps two or more parts in their places to each other, so that they move as one.

Select the parts and click **Rigid Group**. With a grounded part or a body that was modeled in the assembly, the whole group stands still.

#### Joint Origin {#jointOriginButton asm.joint_origin icon=joint-origin}

Adds a place for joints where a part has no fitting face or edge, such as the middle between two walls.

1. Click a face or an edge. The origin lies at its middle.
2. For a place halfway to a second face of the same part, click that one too.
3. Move or turn it from there, and choose **OK**.

The blue axis is the one that a joint turns about. [Constrain](#constrainButton), [Joint](#jointButton) and [As-built Joint](#asBuiltJointButton) now have a list with the joint origins above the field for the face. An origin that you add in the file of a part comes along wherever the part is placed.

#### iMate {#imateButton asm.imate icon=imate}

Gives a face or an edge of a part a name. In an assembly, parts connect by themselves where these names fit.

1. In the part, open the **Manage** tab, click **iMate** and the face or edge that belongs against another part.
2. Type a name, such as "Seat", and choose the type. It is the same choice as for [Constrain](#constrainButton) and [Joint](#jointButton).
3. Do the same in the other part, with the same name and type. Save both.

When you place the second part, it moves to its place at once. Distances and angles of both iMates add up. To change or delete an iMate, choose it in the list at the top.

#### Connect iMates {#connectIMatesButton asm.connect_imates icon=imate-connect}

Holds the placed parts together wherever two free iMates have the same name and type.

Use it for parts that were placed before they had iMates. An iMate that already holds something is left alone, and two copies of the same part do not connect to each other.

#### Cut Parts {#cutPartsButton asm.cut_parts icon=cut-parts}

Drills or mills through several parts at once, such as a hole through a frame after welding or for a rod that passes through.

1. Draw a sketch in the assembly, on a face of one of the parts, and click **Cut Parts**.
2. Click the parts to cut. Others stay whole, even when they are in the way.
3. Choose the direction and the depth, then **OK**.

Without a sketch, parts can cut their own shape, such as rods, tubes and wires that pass through a frame:

1. Click **Cut Parts** and set **Cut with** to **Parts that pass through**.
2. Click the parts to cut. Then click **Cutting parts** and the rods or tubes.
3. Enter a **Clearance** if they need play. It is the space on every side, so 0.1 mm makes a hole 0.2 mm wider. Then click **OK**.

The cutting parts stay as they are. A tube leaves an open hole, without a plug inside it. When you move or change a cutting part, its hole follows.

The cut belongs to the assembly. The files of the parts and other places where they are used do not change.

#### Adapt Size {#adaptSizeButton asm.adapt_size icon=adapt-size}

Lets a size of a part follow the parts around it, such as a bar that always fits between two walls.

1. In the part, give the size a name under [Parameters](#parametersButton) and save it.
2. In the assembly, click **Adapt Size** and choose the part and its parameter.
3. Click two faces of other parts to use their distance, or a round face to use its diameter. **Add to it** leaves a play.

The file of the part changes, so all places where it is used follow. After you move the other parts, [Update Parts](#updateComponentsButton) makes it fit again. It names the files and asks before it changes them. A part with a [Table of Sizes](#configurationsButton) cannot adapt.

#### Contact Set {#contactSetButton asm.contact_set icon=contact-set}

Lets parts stop when they touch, while you drag them with the mouse.

Select the parts that can hit each other and click **Contact Set**. Parts outside of a set pass through each other. To switch a set off for a while, right-click it in the browser and suppress it.

- The parts stop within about a tenth of a millimeter, or closer for small parts.
- Parts that are in each other when you start to drag do not stop each other. The status bar says which ones.
- Contact works for dragging. Joints that are held at a position or run in an [Animation](#animationButton) do not look for it.

#### Copy with Joints {#copyWithJointsButton asm.copy_with_joints icon=copy-with-joints}

Copies the selected parts together with the joints, constraints and groups among them.

1. Select the parts. Hold **Ctrl** to select more than one.
2. Click **Copy with Joints**. The panel lists what holds the parts to others. For each of these, click a new face or edge, such as the next hole for a bolt, or leave it out.
3. Set how far the copy moves, and choose **OK**.

#### Exploded View {#explodeButton presentationExplodeButton asm.explode icon=explode}

Draws the parts apart, to show how they go together. The model itself does not change.

A part that is held by a constraint moves along the axis or the direction of that constraint. The others move away from the grounded part. Screws from the [Content Center](#fastenerButton) come out toward their heads, after the parts that they hold, and nuts the other way. **Spacing** makes the gaps wider or narrower. A thin line leads back to the place of each part. [Welds](#weldButton) and their symbols are hidden while the parts are apart.

After **OK**, drag a part to move it along the X, Y or Z axis. In Tablet mode, double-tap the part first. Choose **Exploded View** again to put the parts together. The document keeps the spacing and what you moved.

While the parts are apart, you can select their faces, but not their edges.

#### Interference {#interferenceButton icon=interference}

Checks all visible parts against each other. Lists the ones that overlap, and those that are closer than the smallest gap.

Parts whose files have changed are updated first. With only some parts selected, the panel says how many it checked, and **Check All Parts** checks the rest too. Click a row to see the two parts, with the overlap in red. **Accept This Pair** leaves a pair out from now on. The thread of a screw from the [Content Center](#fastenerButton) in its nut or tapped hole is not an overlap, and the panel only counts such screws. The document keeps the gap and the accepted pairs. [Welds](#weldButton) that run into each other in a corner are no overlap either.

See it done step by step: [Interference - find overlaps and tight gaps](#example-009).

#### Load Parts {#loadPartsButton openPartlyAction asm.load_parts icon=load-parts}

Takes parts out of a large assembly to make it faster, or loads them again. The bill of materials still counts them.

Uncheck the parts that you don't need now. What holds on to them rests until they are back. To open a large file without waiting for all of its parts, choose **File > Open Partly**. A plain **Open** always loads everything.

#### Weld {#weldButton bodyWeldButton asm.weld icon=weld}

Joins two parts with a solid weld that has a weight, goes into files and can carry loads in a study.

The command is on the Assemble tab and on the Design tab. In a part, it welds the bodies of the part, such as the tubes of a frame.

Select a face of the first part beside the weld, then the face of the second part beside it. The panel shows the length and the volume of the weld. The weld is a row and a body of its own in the browser, and it follows the parts when they change.

**Weld** says which kind it is:

| Kind | Where it goes |
| --- | --- |
| Fillet | Into the inside corner between two parts |
| Square, V, bevel, U and J groove | Between the edges of two plates or pipes, or where a plate stands on another part. A bevel and a J slope only the first part |
| Flare V, flare bevel | Between two round parts, or a round part and a flat one |
| Plug or slot | Into a hole of the first part, down to the second one |
| Spot, seam | Through two sheets, at the points or along the straight lines of a sketch. They melt the parts and need no filler |
| Back or backing | On the back of a joint |
| Surfacing | As a layer on a face |
| Edge | On the edges of two sheets that lie on each other |

- **Leg** is the size of a fillet along the parts. Check **The size is the throat (a)** when your drawing gives the thickness from the root to the face instead.
- **Outward curve** makes the weld round to the outside, and a negative value makes it hollow.
- **Angle of the groove**, **Root gap**, **Root face** and **Depth** are those of the groove. Spark Designer cuts the groove into both parts. Uncheck **Cut the groove into the parts** when they must stay as they are. A groove that is there already is filled.
- **All around** goes around the whole part. **On both sides** also welds the back of the wall.
- **Length of a piece** makes a weld in pieces. **From middle to middle** is their distance, and **Staggered** shifts those on the other side by half of it.
- **At corners**, a fillet is mitered or rounded.
- Fillets and grooves end at the edges of flat faces, also when an edge runs at a slant or is round. Where a face is narrower than a leg, the fillet is only as large as the face, and the panel says so.
- **Largest gap** is how far apart the parts may be. The weld fills the gap. Further apart, there is no weld.
- **Filler** is the wire or electrode, such as `ER70S-6`. The bill of materials adds up the weld metal of each filler in one line, and does not list the welds as parts to buy.
- **Show the weld symbol** writes the [weld symbol](#modelWeldButton) on the model. It always says what the weld is. Drag it to another place, or double-click it to change the weld.

A cut groove also changes the drawings and the weight of the parts, so draw the parts after the welds. Placed parts keep their own files as they are. When you export the whole model, Spark Designer asks whether the welds go into the file.

The ripples on fillets and grooves are only a picture on the bead. The solid is smooth, and so are files and photorealistic pictures. Heat, warping and cracks from welding are not calculated. [Studies](#studyWelds) say whether the welds hold and how long they last.

#### Weld All Joints {#weldAllButton bodyWeldAllButton asm.weld_all icon=weld-all}

Finds all places where parts meet, and welds them in one go.

1. Select the parts, or nothing for all of them, and click **Weld All Joints**.
2. The list shows a weld for each joint: a fillet in an inside corner, and a groove where edges meet. Uncheck the ones that you don't want.
3. Enter the filler if you like, and click **OK**. One Undo takes all of them back.

**Fillet leg by thickness** sets the size of the fillets from the thinner part of each joint, from 3 to 12 mm. **Largest gap between the parts** says how far apart parts may be to count as a joint. Joints that have a weld already are left out.

Weld symbols that were made with [Weld Symbol](#modelWeldButton) on both faces of a joint come first, with their own size. A symbol for several places, such as TYP 4 PLACES, also welds the other joints of the same length. The solid welds then take the place of the symbol.

The sizes are a start for the design, not a proof that the welds hold.

#### Glue Joint {#glueJointButton asm.glue_joint icon=glue-joint}

Says which faces of two parts are glued together.

Select the faces with glue, then the other part, and enter the glue and the thickness of its layer. The panel shows the glued area and how much glue it takes. With the shear strength from the data sheet of the glue, it also shows the load at which the joint would break if it is loaded evenly.

The joint is a row in the browser. The parts keep their shape and can still move, so add a constraint to hold them.

#### Removal Path {#removalPathButton asm.removal_path icon=removal-path}

Finds a way to take parts out without hitting the others.

Select the parts that come out and choose **Find a Way**. Then play the motion, or drag the slider. Hidden parts do not count, so hide what you take off first. When no way is found, there may still be a very narrow one.

#### Suggest {#suggestButton asm.suggest icon=suggest-constraints}

Finds constraints that hold parts where they lie now, such as in an imported assembly. Uncheck what you don't want.

Select one part to see also the places where its holes or pins line up with those of the other parts.

#### Fastener Stacks {#fastenerStackButton asm.fastener_stack icon=fastener-stack}

Checks each screw that was placed from the Content Center: its length, its washers and nut, and the holes around it.

Each row is one screw:

- **Grip** is the thickness that it holds together, with the washers.
- **Thread** is how much of its thread is in the nut or in the threaded hole.
- **Sticks Out** is how much comes out of the nut.
- **Result** says what is wrong. **OK** means that nothing was found.

Click a row to see that screw in the model. **Better Length** shows the shortest usual length that fits, where it differs. Select one or more rows and choose **Use Better Length** to change those screws. Copies that a pattern or mirror made change with them.

A screw with a nut should stick out by at least one thread. A new length leaves two. In a threaded hole, the thread should hold over at least the diameter of the screw. That is right for steel. Aluminum and plastic need more.

Model the holes at their real size: a threaded hole as it is drilled, or as wide as the screw, and a hole that the screw passes through a little wider.

Not checked are screws inside subassemblies, Bolted Joints, shoulder screws, lag screws and eye bolts.

#### Bill of Materials {#bomButton icon=bill-of-materials}

Lists the parts of the document, how many of each there are, and their mass.

- **Structured** shows each assembly with its parts below it. The quantity is the number in one assembly.
- **Parts only** leaves the assemblies out and counts every single part.
- **Model data** lists everything that is placed, also what the other two leave out.

Double-click a cell to change it. Item, Part Number, BOM Structure, Mass, Description, Revision and your own columns can be changed. One click and typing does the same. What you type is saved in this assembly and does not change the files of the parts. Clear a cell to get the value from the file back.

**BOM Structure** says how a part counts:

- **Normal** is the usual one.
- **Phantom** takes an assembly out of the list and puts its parts in its place.
- **Reference** leaves the part out of the list and out of the total mass. Use it for a part that is only there to look at. **Model data** still shows it.
- **Purchased** and **Inseparable** count an assembly as one part in **Parts only**.

Click a heading to sort by it. Rows stay where they are while you type. Click **Renumber** to give the rows the numbers 1, 2, 3 in that order. **Add Column** adds a column, such as Vendor or Cost. When it has the name of a [property](#properties), it shows what each part says there. What you type into a cell counts for this list only.

With a column whose name holds **Cost** or **Price**, such as Cost or Unit Price, the list adds a column **Total Cost** and shows the cost of everything below it. Type the cost of one piece, with or without a currency, such as `$4.50` or `4,50 EUR`. An assembly without a cost of its own costs what its parts cost. Lines without a cost are counted beside the total, and amounts in different currencies stay apart.

The mass follows from the volume and the material. Type the real **Mass** of a part that is not solid, such as a battery or a motor: `0.85`, `850 g`, `1.9 lb` or `30 oz`. It counts in this list, its total and the drawings, and not in Mass Properties.

Placed parts from the same file share a line. So does a mirrored part whose mirror image is the same part, such as a plate. A real opposite hand has a line of its own, and its part number ends with **-MIR**. A placed part has the [material](#materialChoice) that was chosen in its own file. **Export CSV** saves the list for a spreadsheet.

The [parts list](#partsListButton) of a drawing shows the first level of this list, and its balloons have the same numbers.

#### New Design View {#newDesignViewButton asm.new_view icon=save-view}

Keeps what is visible, the colors and the camera under a name, so that you can come back to it.

Views are listed in the browser below **Representations**. Double-click one to show it. **Default** shows every part. While a view is active, parts that you hide and colors that you choose belong to it. Right-click a view for more:

- **Save Camera and Section** lets the view look from where you look now, with the section that is open.
- **Lock** keeps the view as it is, whatever you hide.
- **Rename** and **Delete** do what they say.

A view changes nothing about the shape or the parts list.

#### New Position {#newPositionButton asm.new_position icon=position}

Keeps another position of the same parts, such as a door that is open or a cylinder that is out.

1. Choose **New Position** and type a name.
2. Change the values of constraints and joints, suppress some of them, or drag parts.
3. Double-click **Main** below **Representations > Position** in the browser to go back.

What you change belongs to the active position alone. A constraint that you add belongs to every position. What you change in **Main** also changes in the positions that have no value of their own for it.

The model really is in the active position: Measure, Interference, drawings and exported files show the parts there.

#### Simplify {#simplifyButton asm.simplify icon=simplify}

Saves one light part made from the whole assembly, without the details that nobody needs.

Use it when a machine is only a small piece of a larger model, or to give someone the outside without the inside.

1. Hide the parts that should not be in it, if there are any.
2. Choose what goes. The 3D view hides the parts that will be left out, and the panel counts them.
3. Choose **OK** and a name for the file. The new part opens in its own tab.

- **Leave out parts that cannot be seen** looks at the assembly from 26 sides and keeps what shows from any of them.
- **Leave out parts smaller than** goes by the longest side of a part. 0 keeps all.
- **Fill holes up to** fills round holes and slots of at most this size. 0 keeps all.
- **Fill closed spaces inside** makes hollow solids full.
- **Result** joins everything into one body, or keeps a body for each part.

The new part does not follow later changes of the assembly: run **Simplify** again and choose the same file. Its mass is that of one material, so take the mass from the assembly.

#### Follow Pattern {#patternFollowButton asm.pattern_follow icon=pattern-follow}

Repeats a part at every place of a pattern that another part has inside, such as a screw at every hole of a flange.

1. Place the screw and hold it in the first hole.
2. Choose **Follow Pattern** and select the screw. To repeat more parts at once, such as a screw and its washer, click them all, in the view or in the model browser. A second click takes a part out again.
3. Click the field **Pattern in**, then the flange. When it has several patterns, choose one under **Follows**.

When the screw sits in another hole than the first one, change **The part is at place**. The preview shows where the copies go. When the flange gets more holes later, **Update Parts** also adds the screws.

Holes that were made with **Mirror** are in the list too, each with the name of its hole. The copy is moved to the other hole, not mirrored, so a screw keeps its thread. This works for round holes, not for slots.

A pattern or a mirror that is missing in the list comes from a file that was saved by an older version. Open that part, change the pattern once and save it.

### Drag parts {#drag-parts}

With no command open, drag a placed part with the left mouse button. It moves as far as its constraints, joints and limits allow, and takes connected parts along. A grounded part stays where it is. The whole drag is one step for **Undo**.

If you would rather select with a window that starts on a part, clear **Move parts by dragging them, without a command** in the [Application Options](#optionsButton), on the page **Assembly**. [Free Move](#freeMoveButton) still moves parts then.

## Design tab {#design}

Commands in the **Design** tab make standard machine parts from a few numbers. Each part is one step in the history: double-click it there to change it. The panel also shows what follows from your numbers, such as a center distance or a spring rate.

A part can stand anywhere, or on a face. Select a face before you start: a part on a flat face stands upright on it, and a part on a round face uses its axis. A gear or bearing on a shaft takes its bore from the shaft.

![The Gears panel, with fields for the module and the number of teeth, and a preview of two gears that run together.](images/gears.png)

#### Bolted Joint {#boltedJointButton design.bolts icon=bolted-joint}

Adds bolts with nuts and washers, and drills the holes for them through every body in one step.

1. Click the place for the bolt on the flat face under its head. To measure from edges, click one or two of them and type the distances. Click a round edge to put the bolt in its center.
2. Check the **Other bodies** that the bolts go through. The bodies below the bolt are filled in for you.
3. Choose the bolt, and whether a nut or a threaded hole in the last body holds it.
4. For several bolts, draw a sketch with points first and choose it under **Place**. The heads lie on the face that the sketch was drawn on. For a sketch on a plane, click the flat face under the heads.

For holes that are there already, choose **In holes that are there** under **Place** and click all of them, by their edges under the heads or by their walls. They can be on several faces and bodies. **Select Equal Holes** adds the other holes of the same size on the same level. The size of the bolts follows the narrowest hole, each bolt holds the bodies that lie on each other at its hole, and holes that have a screw already are left out. Each face with heads on it becomes one Bolted Joint in the browser, and one Undo takes them all away. If you select the walls or edges of holes first, the command starts this way.

The bolt length follows the thickness of the bodies and takes the next standard length. On a beam or a channel, the bolt ends at the first flange. Through a tube it goes through both walls, because a nut inside could not be reached. Sizes are metric, from M3 to M30, or inch with a coarse thread, from 1/4 to 1 inch. Inch bolts use the grades of SAE and ASTM. The 3D view draws the threads. The solids stay smooth, and a threaded hole has the diameter of its drill. Check **Cut the threads into the solids** to model the threads of the bolts, the nuts and the threaded holes.

#### Fill Holes {#fillHolesButton design.fill_holes icon=fill-holes}

Puts fitting screws into all holes that go through two or more parts, with washers and nuts.

The size follows the hole, and a seat decides about the head. A smaller hole for a thread in the last part takes the place of a nut. Select parts first to fill only their holes.

See it done step by step: [Fill Holes - bolts, washers and nuts in one step](#example-033).

#### Frame {#frameButton design.frame icon=frame}

Puts beams, tubes or bars along the lines of sketches or the edges of a body, and joins them at the corners.

1. Draw the frame as lines and arcs in one or more sketches, one line for each member. A [3D Sketch](#sketch3dButton) works too, which suits legs and braces. Or use the edges of a body.
2. Choose the **Section** and its **Size**.
3. Choose how the **Corners** are made. A mitered corner cuts both members at half the angle. Otherwise one of them runs through and the other ends at its side.

Every member is a body of its own. A line that ends on another line stops at the side of that member, so posts and braces fit. Where three or more members meet, the first two form the corner and the others end at their sides. An arc makes a bent member.

Use **Line runs through** to put an edge of the section on the line instead of its middle, and **Turn section by** to turn an angle or a channel.

See it done step by step: [Frame - square tube with mitered corners](#example-018), [Work plane and Frame - put a leg flush under a frame](#example-019), [Frame - steel column from a 3D sketch](#example-028).

#### Trim Member {#trimMemberButton design.trim_member icon=trim-member}

Ends a member of a frame at a flat face, or cuts it so that it fits around another body.

A member that is too short for the face gets longer. The larger part of the member always stays.

#### End Cap {#endCapButton design.end_cap icon=end-cap}

Closes the ends of a member with plates in the shape of its section, or with rectangular foot plates.

For a rectangular plate, **Width** runs along the longest edge of the end and **Height** across it. On a beam with flanges, Width usually goes up along the web. The preview shows which way each one runs.

Turn on **Shorten the member by the thickness** to keep the total length the same.

See it done step by step: [End Cap - foot plate on a leg](#example-020), [End Cap and Weld Symbol - welded end plate on a beam](#example-030).

#### Gusset {#gussetButton design.gusset icon=gusset}

Puts one or more stiffening plates into the corner between two flat faces.

The plates stand in the middle of the length that both faces share. **Cut off the inner corner** leaves room for a weld.

See it done step by step: [Gusset - stiffen a corner of a frame](#example-021).

#### Calculators {#calculatorsButton icon=calculator}

Checks gears, bearings, shafts, belts, chains, beams, plates, bolts, welds, keys, fits, vehicles and more by hand formulas.

Choose what to calculate at the left and set the values in the middle. The results follow at once, with **OK** or **Not OK** where there is a limit. The strength comes from the material of the part, or from one that you choose. A round face that you click in the model gives its diameter. Every value also takes a formula with the parameters of the part.

**Save the selected result as the parameter** makes a result drive the model. **Copy Report** puts the values, results and formulas on the clipboard.

These are the formulas of textbooks for a first design. They don't replace the proof that a standard or an authority asks for.

#### Cut List {#cutListButton icon=cut-list}

Lists the members of frames, pipes, bent tubes and wires with their length, the angles of their ends and their mass.

Straight bars and tubes that were made in another way, such as an extruded circle or a placed part, follow below them. They count when they have the same section almost all along and are at least three times as long as wide. The cut list on a drawing has only what Frame, Pipe and Harness made.

Members that are the same share a line, and copies made with Mirror or a pattern count one by one. The length is measured from tip to tip, on the body as it is now, so it includes trimmed ends. Plates, elbows and flanges are counted. Save the list as a CSV file to open it in a spreadsheet.

A bent tube also shows its **Bends**, in the order in which a bending machine takes them. Each has the straight length before it, how far to turn the tube, and the angle. The last number is the straight length that is left.

**Stock Bars** plans how to saw the members from the bars that you can buy:

1. Click **Stock Bars** in the cut list.
2. Type the length of the bars, the width of the saw blade, and what has to be cut off when the end of a new bar is not clean. A section that comes in another length gets its own in the first table.
3. The first table says how many bars of each section to buy. The second one shows which pieces come from each bar, and what is left over. The numbers in the drawings are the items of the cut list.
4. **Save as CSV** writes the plan for the workshop.

A piece with slanted ends takes its full length on the bar. Pieces that are longer than a bar are named below the tables, because they need a longer bar or a joint. Spark Designer remembers the lengths for the next time. The plan is a good one, but with many different lengths there can be one that saves a bar more.

See it done step by step: [Cut List - lengths, angles and mass](#example-024).

#### Pipe {#pipeButton design.pipe icon=pipe}

Runs a bent tube, welded pipes with their fittings, or a hose along the lines of sketches or the edges of a body.

1. Draw the middle of the pipe as lines and arcs in one or more sketches. Lines that meet at their ends form one run.
2. Choose the **Kind**. A bent tube is one body with the **Bend radius** you give. A welded pipe has a body for each straight pipe and fitting, in the sizes of EN 10220 or ASME schedule 40. For a hose, see below.
3. For a welded pipe, choose what goes on its **Open ends**: flanges for 16 bar, caps, or reducers to a smaller size. Pipes of ASME schedule 40 have no flanges yet.

Corners are rounded by themselves, so draw them sharp. A line that ends on the side of another one makes a branch.

A welded pipe has more settings:

- **Size of branches** gives the branches a smaller size than the pipe that they leave.
- **Tees** puts a tee, or a cross, where a branch leaves at a right angle. Without it, for slanted branches, and for sizes that have no tee, the branch is welded to the side of the pipe.
- **Short elbows** bend tighter. There are none below DN 25 or 1 inch.

**Slope of level pipes** makes a line drain by itself. Draw the line level and set how much it falls, such as 1 %. All level pipes then fall toward the end of the main line, or toward its start with **Drains to the start**. Between two parts, both ends keep their height, so the way needs an upright part that can take up the difference. Elbows into upright pipes then bend a little more or less than 90 degrees, and the Cut List shows the angle. The pipe also meets a part at that small slant.

A **Hose** runs smoothly from one place to another, or through the corners of a sketch.

- **Bend radius** is the tightest that the hose may bend, from its data sheet. Spark Designer takes the shortest way that respects it, and refuses a way that is tighter.
- **Length** sets how long the hose is, with its ends. What it has to spare hangs down. Spark Designer does not calculate how the weight or the pressure moves the hose.
- **Straight ends** is the length for the fittings. With 0 it is 1.5 times the diameter. **Crimped sleeves** puts a sleeve around each end.

To connect two parts, set **Along** to **From one part to another** and select where the pipe starts and ends under **Places**: the round edge of an opening, or a flat face. The pipe leaves each place straight and finds a way with few bends.

- **Way** runs it along the axes of the model, or straight across.
- **Straight ends** sets how far it goes before the first bend. With 0 it takes what the bends need.
- **Reach into the parts** pushes both ends into the openings.
- For a certain way, or for branches to more places, also draw it as a sketch between the parts and check that sketch. Each place joins the nearest open end.

When a part moves in the assembly, the pipe follows as soon as you let go of the part. The pipe doesn't keep clear of parts that stand in its way.

#### Harness {#harnessButton design.harness icon=harness}

Runs a bundle of wires along the lines of sketches or the edges of a body, and gives the length of each wire.

1. Draw the route as lines and arcs, with a line for each branch.
2. Set the number of **Wires**. Choose a wire in **Show wire**, then the ends it connects and its copper area. The ends are listed with their position.
3. Set the **Thickness of the sleeve** and the **Extra length** that each wire needs for its connectors.
4. Choose an end in **Show end** and its **Connector**: one row, two rows or round. **Distance of the contacts** is for all of them.

**Wires and Pins** says more exactly what goes where:

1. In the upper table, give each connector a name and its pins, such as `1-6, GND`. You can also set the end where it sits, its type and the part number of the real connector.
2. In the lower table, choose the connector and the pin at both ends of each wire, its copper (`0.75` in mm² or `18 AWG`), color and signal. **Add Wire** takes the next free pins.
3. Or choose **Load Wire List** and pick a spreadsheet (.xlsx or .csv). Its first row names the columns: Wire, From, From pin, To, To pin, Size, Color and Signal. Without columns for the pins, write the ends as `J1.3`. Connectors that are new in the list take the free ends of the route, so check where they are.

**Save Wire List** writes the same table, with the length of each wire. The line below the tables names what is wrong, and pins with more than one wire. The table then takes the place of the settings for the wires in the panel. For a drawing of the cable, use [Harness](#harnessSheetButton) on the Drawing tab.

A cable can also run from one part to another and follow them, in the same way as a [pipe](#pipeButton). The places you select are then the first ends in the list.

The bundle is as thick as the wires that run through each branch. The Cut List shows the length of every wire, and the connectors.

A connector gets a place for each wire that ends there, or for each of its pins. It is a plain body with about the size of a real plug, not the model of a certain product. Its front is at the end of the route, so the cable needs a straight part of about 14 mm there for contacts at 2.54 mm.

#### Mold {#moldButton design.mold icon=mold}

Makes the two halves of a mold around a part: the cavity and the core.

1. Check the part with **Draft Analysis** first. A part with an undercut cannot be molded in two halves.
2. Select the part and the direction in which the mold opens.
3. Give the size of the block as distances from the part, and the **Shrinkage** of the plastic. The mold is made larger by that much.
4. Openings in the side of the part need slides, which leave sideways before the mold opens. Select the flat side faces with such openings under **Slides**. Each face gives one slide, which is wider than its openings by the amount you set.
5. For the runner, draw straight lines where the two halves meet, before you use Mold, and choose that sketch in **Runner along**. A line that ends on the part gets a gate there. One end has to be away from the part: the sprue goes there, out through the cavity.
6. For several parts in one mold, set **Parts beside each other** and **Rows of parts**, up to 64 in all, and the distances between them. The first one is where your part is, and the runner has to reach them all. **Turn every second one around** lets slides or gates lie on the outer sides. This needs a flat parting line.
7. Use **Show opened by** to see into the halves. The slides move out as well.

The parting line follows the outline of the part, and through holes are shut off. A round bar on its side parts straight through its axis, also across its flat ends. Other walls without draft go to the cavity, or to the core when you turn that on. An opening that gets wider behind the face, or lies in a round wall, gets no slide. Then add [Cooling](#moldCoolingButton), [Ejector Pins](#ejectorPinsButton) and a [Mold Base](#moldBaseButton).

#### Cooling {#moldCoolingButton design.mold_cooling icon=mold-cooling}

Drills channels for cooling water into the cavity or the core of a mold.

1. Select the piece. For a piece that [Mold](#moldButton) made, Spark Designer knows on which side the part lies. Otherwise set the direction in which the mold opens, and turn on **The part is on the lower side** for the piece above the part.
2. Set the number of bores, their direction, their diameter and the **Steel to the part**. They run straight through the piece behind the part, spread over its width. Where the sprue or an ejector pin is in the way, a bore moves aside.
3. For another way, draw the bores as straight lines in a sketch inside the piece, and choose **Lines of a sketch**. Each line has to reach the outside at one end. Lines that meet inside form one channel.
4. **Thread for fittings** widens the open ends to the hole that is tapped for a pipe thread.

Use the command once for each piece, or again for a second set of bores. It is geometry only: Spark Designer doesn't compute how fast the part cools. Plugs, baffles and hoses are not made.

#### Ejector Pins {#ejectorPinsButton design.ejector_pins icon=ejector-pins}

Adds the pins that push the part off the core, and their holes.

1. Add the cooling first, so that the pins keep clear of it.
2. Select the core. The cavity half is filled in for a mold that [Mold](#moldButton) made.
3. Set the number and the diameter of the pins. The number is for the whole mold, and parts of the same size share it evenly. The pins go to level places under the part, as far apart as they can be. To choose the places yourself, draw them as points in a sketch across the way the mold opens, and choose **Points of a sketch**.
4. **Length behind the core** is how far the pins stand out to the plate that moves them, with the head.

The pins have the diameters and heads of ISO 6751. Their ends follow the surface of the core. The hole fits closely at the part and is wider below that. Each body has the length of its pin in the name, so that you can order the next longer one and shorten it.

#### Mold Base {#moldBaseButton design.mold_base icon=mold-base}

Adds the plates, guides and screws that hold a mold in the machine.

The base has clamping plates, plates around both halves, a support plate, spacer blocks, ejector plates, guide pillars with bushes, return pins, screws and a locating ring. The name of each plate has its size, for ordering.

1. Finish the two halves first, with their cooling and ejector pins. The base needs a flat parting line and halves with the same outline, which [Mold](#moldButton) makes. It can't hold slides.
2. Select the core. The cavity half and the ejector pins are filled in.
3. Choose the **Size**. **Smallest that fits** also keeps the guides and screws clear of the cooling. The guides stand on the two sides across the width. **Guides on the other two sides** turns the base.
4. Set the thickness of the plates. With ejector pins, their length sets the stroke. If they are too short, Spark Designer says how long they have to be: set that as **Length behind the core** in Ejector Pins.

Holes for the cooling fittings, the sprue and the pins are added. One guide pillar stands 3 mm farther in, so that the mold only closes one way.

The plate sizes are common ones that makers of mold bases list. The thickness of the plates, the guides, and the places of the screws differ from maker to maker. Spark Designer works them out itself, so compare them with the catalog before you order. The screws that hold the cavity and the core in their plates are not added, because only you know where the steel has room for them. Use [Bolted Joint](#boltedJointButton) for those.

#### Gears {#gearsButton design.gears icon=gear-pair}

Makes two gears that run together, or one of them: spur, helical, ring gear, rack, bevel, or worm and wheel.

Both gears need the same **Module**, which is the pitch diameter divided by the number of teeth. The teeth have the true involute shape with rounded roots. The second gear stands where it meshes with the first one.

- **Helix angle:** 0 makes straight teeth.
- **Profile shift:** a positive value strengthens a gear with few teeth.
- **Backlash:** the play between the teeth.
- **Bore**, **Hub** and **Keyway:** for the shaft. Keyways follow DIN 6885.

The wheel of a worm has straight flanks across its width, so it touches the worm in a smaller area than a wheel that is cut to fit.

#### Shaft {#shaftButton design.shaft icon=shaft}

Makes a shaft from up to 10 sections, each a cylinder or a cone, with chamfers, fillets and keyways.

Set the number of **Sections**, then choose one under **Show section** to type its diameter and length. A keyway follows DIN 6885 for the diameter of its section. **Make the keys too** adds the keys as bodies.

#### Bearing {#bearingButton design.bearing icon=bearing}

Adds a standard ball, roller or thrust bearing with a bore from 10 to 100 mm.

The outside follows the standard. The inside is only a likeness, because every maker designs it differently. Take load ratings from the maker's catalog.

#### Belt or Chain {#beltButton design.belt icon=belt-drive}

Makes a V-belt, a toothed belt or a roller chain with the two wheels that it runs on.

Choose the type and size, the diameters or teeth, and the distance between the axes. **Fit a standard length** changes that distance a little, so that a belt you can buy, or a chain with an even number of links, fits. The note shows the distance, the length and how far the small wheel is wrapped. Turn off **Show every link or tooth** when a long chain makes the model slow.

#### Track {#trackButton design.track icon=track}

Makes the track of a tracked vehicle: links with pads that are joined by pins, around two toothed wheels.

Set the length of a link, the teeth of both wheels and the distance between the axes. The distance changes a little, so that whole links fit. The note shows the number of links, the height, and the **Drive diameter** for the [Vehicle](#vehicleButton) calculator.

- **Pads:** flat ones for smooth floors, a bar or a chevron for soft ground, or none.
- **Play:** the gap around the pins, between the links and beside the teeth. 0.3 mm suits many 3D printers. Print two links first and try them.
- **Window for the teeth:** the width of the opening in the middle of each link, where the teeth reach in.
- **Make:** **One link and its pin** lays one link flat, with its pad up. Print as many as the note says.

The track is one body with all its links and pins. It runs straight between the wheels, without sagging, and its links don't move. Rollers between the wheels are not added. The pins sit loosely in all eyes of a link, so secure their ends, for example with a drop of glue or by melting them a little.

#### Cam {#camButton design.cam icon=cam}

Makes a disc, a sliding plate or a drum with a groove from the motion of its follower.

Set the lift, and over how many degrees the follower rises, stays up and falls. The rest of the turn it stays down. The note shows the largest pressure angle. More than 30° can jam a sliding follower.

#### Spline {#splineButton design.spline icon=spline-shaft}

Cuts the teeth of a splined shaft into a round face, or those of its hub into a hole.

Spark Designer offers the size of ISO 14 that fits the face best. Involute splines take a module and a number of teeth. **Play between the sides** makes the gaps of the hub wider.

#### O-Ring {#oRingButton design.o_ring icon=o-ring}

Cuts the groove for an O-ring into a shaft, a bore or a flat face, and adds the ring.

The size of the groove follows from the thickness of the ring and from whether it slides. Check pressure, temperature and speed in the catalog of the maker.

#### Spring {#springButton design.spring icon=spring}

Makes a compression, extension, torsion or disc spring, and shows its stiffness.

The stiffness is computed from the usual formulas for spring steel or stainless steel. For a compression spring the panel also shows the force and the stress when it is pressed together. Compare the stress with what the maker of the wire allows.

To press a compression or disc spring together between two parts, click **Pressed by** and then the flat face at its other end. The spring gets as long as the gap and follows when a part moves. The panel shows the force in it.

## Rocket tab {#rockets}

Designs model rockets and high-power hobby rockets that fly on commercial motors. A rocket starts with a **Nose Cone**. Each part after that joins the last one by itself, or the part that you select first. The parts are normal features: double-click one in the model browser to change it, and the parts behind it follow.

Click **Rocket** in the [Environments tab](#environments) to open it.

Every part has a material, which gives its weight. If you have weighed the real part, enter that in **Measured weight**, and it counts instead.

![A rocket with three fins. The Rocket Flight panel at the right shows its motor, weight, stability, height and landing speed.](images/rocket.png)

**Choose Ready Part** fills in the sizes and the weight of a part that is sold, from the OpenRocket parts database. It is in the panels of nose cones, tubes, transitions, launch lugs and parachutes. Search for a maker, a number or a tube size such as `BT-50`.

**File > Open** also reads designs made in OpenRocket (`.ork`), with their parts, stages, weights, launch site and motors. A message lists what Spark Designer can't take over:

- A stage without a motor stays with the stage next to it. Each stage has one motor, or one group of up to seven equal motors.
- Pods and side boosters need a nose cone and at least two of them. Others count with their weight only.
- Fins made of tubes, streamers and rail buttons count with their weight only.
- Tilted fins become straight.
- A motor that is not in the list of Spark Designer has to be chosen again.

Simulation results are not read. Saving makes a Spark Designer document and leaves the design as it is.

### Body

#### Nose Cone {#noseConeButton rocket.nose icon=nose-cone}

Starts a rocket with its nose cone, tip up.

The **Shape** can be a cone, an ogive, an ellipsoid, or a power, parabolic or Haack series. The **Shape number** fine-tunes it: rest the mouse on the field to see what it does.

The **Shoulder** is the part that slides into the tube behind. It needs the wall of that tube.

#### Body Tube {#bodyTubeButton rocket.tube icon=body-tube}

Adds a tube behind the last part. A diameter of 0 follows the part in front.

For a rocket with several stages, turn on **Starts a stage that drops off** for the first tube or transition of the lower stage. That part and everything behind it drops off in flight. Give each stage its own fins and motor mount.

#### Transition {#rocketTransitionButton rocket.transition icon=rocket-transition}

Changes the diameter between two tubes, or narrows the tail as a boattail.

#### Side Boosters {#sideBoostersButton rocket.sides icon=side-boosters}

Starts two to eight equal small rockets around a tube, which burn together with it and can drop off in flight.

The panel makes their nose cones. Then add tubes, fins, a motor mount and a parachute as for any rocket: select a part of one side booster first, and the part appears on all of them. **Tips behind the tube's front** sets how far down they sit. A fin with **Turn by** 0 points away from the rocket.

They drop off after their motors have burnt out. Turn on **Stay on the rocket** for pods that never drop off. Give them their motor in **Rocket Flight**. Without one they stay on.

### Attach

#### Fins {#rocketFinsButton rocket.fins icon=rocket-fins}

Adds equal flat fins around a tube, with the outline of a trapezoid, an ellipse or a free shape.

For your own shape, set **Outline** to **Free**. The table lists the corners from the front of the root around to its back: **Back** is the distance toward the tail, **Out** the distance from the tube. It starts with the trapezoid. **Add Corner** puts a new corner in the middle of the edge behind the selected one. The edges between the corners are straight, and they must not cross.

The distance counts from the back of the tube. **Edges** counts for the drag and the weight, while the solid keeps square edges.

#### Launch Lug {#launchLugButton rocket.lug icon=launch-lug}

Adds the small tube that slides along the launch rod. **Turn by** moves it between two fins.

#### Rail Buttons {#railButtonsButton rocket.buttons icon=rail-buttons}

Adds round buttons that slide in the slot of a launch rail. Larger rockets use a rail, because a rod would bend.

Choose the small button for 1010 rails, which are 1 inch wide, or the large one for 1515 rails, which are 1.5 inches wide. You can also type the sizes of your own button. Two buttons are usual: one near the back of the rocket, and one near its center of gravity. When they sit on two tubes, add one button to each tube.

The buttons count for the weight, the balance and the drag. **Measured weight** is that of all buttons with their screws.

### Inside

#### Motor Mount {#motorMountButton rocket.mount icon=motor-mount}

Adds the tube that holds the motor, with its centering rings.

Choose a common motor diameter, from 13 to 98 mm, or enter another size. Without a motor mount, the motor sits in the last body tube.

**Motors side by side** makes a group of up to seven equal tubes. All motors of the group are the same and light together.

#### Parachute or Load {#rocketLoadButton rocket.load icon=parachute}

Adds the weight of a parachute, electronics, ballast or something else.

It isn't drawn in the model. A parachute also needs its diameter when open, which gives the landing speed.

**Opens** says when a parachute opens:

- **As set in Rocket Flight:** with the charge of the motor, after the seconds that you enter in Rocket Flight, or at the top.
- **At the top:** at the highest point, as an altimeter does it.
- **At a height:** enter the height above the launch site. If the rocket doesn't get that high, the parachute opens at the top.

**Later by** adds some seconds, for example for a second charge as a backup.

High flights often use two parachutes: a small one (drogue) at the top, and a large one (main) at 150 to 300 m. The rocket then falls quickly for most of the way, so the wind carries it less far, and still lands softly. Add each of them with this command. The small one stays open when the large one opens.

### Flight

#### Rocket Flight {#rocketFlightButton rocket.flight icon=rocket-flight}

Opens a panel with the weight, the stability and the expected flight. It follows every change of the rocket.

**Choose** lists the motors that come with Spark Designer and fit the rocket. Their data is from ThrustCurve.org. **Look Up Online** searches ThrustCurve.org, which knows most motors. Type a motor such as `C6` or a class such as `H`, and the maker if you like, then pick a motor. Only what you type is sent. **Read File** takes the thrust of another motor from a RASP (`.eng`) or RockSim (`.rse`) file. The motor and the launch site are saved with the document.

In a document in inches, heights, distances and the rail are in feet, and the wind and speeds are in miles per hour. The speed off the rail and the landing speed are also in feet per second. Weights stay in grams, and motors in newton seconds, as their makers name them.

A rocket with several stages has a list above the motor. Choose a stage there to give it its motor. For a stage that drops off, also enter when it drops off after its burnout, and when the next stage lights after that. The bottom stage lights first. Side boosters are in the same list. All motors of a group are equal. They light with the stage that carries them, or later if you enter a delay.

- **Stability:** how far the pressure point lies behind the balance point, in body diameters. Aim for 1 to 2. Below 0 the rocket tumbles.
- **Fins flutter at:** the speed at which the weakest fins start to swing by themselves and break. The panel warns above 80 % of it. Thicker, shorter or stiffer fins stand more. It is an estimate from a NASA report for fins that are glued on firmly.
- **Body tubes hold:** the force along the tube at which the most loaded one buckles or is crushed, and how much of its strength the flight uses. The panel counts the thrust, the drag, the weight in front and the bending when the air comes 5° from the side, and warns above 67 %. It is an estimate from a NASA report for dry tubes without holes. It leaves out the jerk of the parachute and the landing.
- **Speed off the rail:** the panel warns below 15 m/s, because wind can then tip the rocket.
- **Best ejection delay:** the seconds from burnout to the highest point.
- **Height:** an estimate for a straight flight without wind.
- **Speed on the way down:** with a parachute that opens at a height, the speed until the last one opens. Aim for 15 to 30 m/s. The large parachute may tear off when the rocket is faster.
- **Landing speed:** with every parachute of the top stage open. The panel warns above 8 m/s.
- **Stages:** when and how high each stage drops off, and the stability of what is left. The same goes for side boosters. What drops off is not followed to the ground.

**Check Fin Strength** prepares a stress study of one fin in the Simulate tab. The fin is held at its root and pushed from the side by the air at the highest speed, which comes at an angle of 5°, as in a strong gust. Press **Simulate** to see how far it bends and how close the stress comes to the strength. Wood is taken as equally stiff in all directions, with the grain along the height of the fin. If the material has no known stiffness, choose one first.

**Detailed Airflow** prepares a study of the air around the whole rocket in the Simulate tab, to check the quick estimate of its drag. It needs OpenFOAM and takes some minutes. The study uses the highest speed of the flight, but no more than 80 m/s, because it leaves out that faster air is squeezed together. The tubes count as closed, and launch lugs and rail buttons are left out. The result opens as a cut through the axis of the rocket, and the list in the ribbon also shows the pressure on its walls. The browser shows the drag beside **Results**, and the wind has the quick estimate in its name. The study follows the rocket when you change it. Press **Simulate** again then.

**Fly in the Wind** calculates the whole flight, from the rail to the ground. Enter the wind, the tilt of the rail and when the parachute opens, in seconds after burnout. 0 opens it at the top. Parachutes with a setting of their own follow that one instead. It shows how high the rocket gets, when, how high and how fast each parachute opens, and where the rocket lands. Directions count from north: 90° is east.

**Show in 3D** then plays the flight in the 3D view, with graphs of its height, speed and angles. The view follows the rocket or shows the whole path. The flight ends when you change the rocket or open another tab.

**Landing Map** flies the rocket many times, each time with a little more or less wind, tilt, motor power, weight and drag. Enter how much each of them may differ. The map shows every landing around the pad with north up, and how far away 9 of 10 launches land. Use it to choose a field that is large enough. It takes the same wind at every height, and leaves out gusts and parachutes that fail.

The methods follow OpenRocket. The results are estimates and haven't been compared with real launches. Check a rocket by the safety rules of your club before you fly it.

## Sheet Metal tab {#sheet-metal}

Start with a face, a contour flange or a solid that you convert. Fold its edges with flanges and hems, then unfold it. Holes and cutouts can come before or after a fold, and they stay in the flat pattern.

Face, Contour Flange, Contour Roll, Lofted Flange, Fold, Rip and Punch need a sketch. Without one, they ask for a face or a plane, open a sketch there, and go on when you click **Finish Sketch**. [Start 2D Sketch](#startSketchButton) on this tab opens one yourself.

![A sheet with one flange bent up at its end, and the Sheet Metal tab above it.](images/sheet-metal.png)

#### Sheet Metal Face {#sheetFaceButton sheet.face icon=sheet-face}

Makes a flat sheet, the start of a sheet metal part.

1. Draw a closed outline, or let the command start the sketch. Closed shapes inside it become openings.
2. Type the thickness and click **OK**.

A sketch on a sheet can also add a tab to it, which is as thick as the sheet. **Outline** has a plain rectangle as well.

Every fold of the part uses this bend radius, unless you type another one for it. The K-factor says where the length of the sheet stays the same in a bend: 0 is the inside, 1 the outside.

When you change the thickness, the bend radius follows the rule of the sheet, and the folds take their radius, reliefs and corner sizes along. The K-factor and the gap stay. Values that you typed yourself stay too.

#### Contour Flange {#sheetContourButton sheet.contour icon=sheet-contour}

Makes a bent sheet from an open sketch that shows it from the side.

Draw one row of lines and arcs. Sharp corners become bends with the bend radius you type. Arcs must touch their lines smoothly. **Sheet lies** says on which side of the sketch the material goes, seen along the first line you drew. Drag the arrow to change the width.

#### Flange {#sheetFlangeButton sheet.flange icon=sheet-flange}

Bends a wall up along one or more straight edges of a sheet.

Select edges of the sheet, or of another flange. The wall goes to the side of the edge you pick: pick the upper edge to fold up and the lower one to fold down.

- **Height** is typed, or dragged with the arrow at the top of the wall. **To** ends the wall at a flat face instead.
- **Measured from** says where the height starts: where the outer faces of the wall and the sheet would meet, where the inner faces would meet, or at the end of the bend.
- **Bend angle** can be dragged too. For a wall that leans, the height goes along the wall, or square to the sheet.
- **Bend** says where the bend lies. *Starts at the edge* adds the bend to the sheet. *Keeps the outer size* puts the outside of the wall where the edge was. *Keeps the inner size* puts its inside there.
- **Width** can be the whole edge, a part in the middle, or all but an offset at each end.
- **Relief** is the slot beside a bend that ends before its edge does. It keeps the sheet from tearing.
- **Corner gap** is left between two walls that meet at a corner. Spark Designer cuts both at an angle there.
- **Corner relief** cuts a round or square hole where two bends meet at a corner, so that the sheet does not bulge there.

#### Hem {#sheetHemButton sheet.hem icon=sheet-hem}

Folds edges of a sheet back on themselves, for a safe and stiff border.

Choose the kind:

- **Single** folds the edge over once and leaves the gap inside it.
- **Teardrop** folds it over until its end comes down on the sheet.
- **Rolled** rolls the edge up by the angle you type.
- **Double** folds it over twice.
- **Rope** rolls it around a space for a rope or a wire, and then lets it run along the sheet. The radius is that of the roll.

The length is measured from the outside of the fold.

#### Convert to Sheet Metal {#sheetConvertButton sheet.convert icon=sheet-convert}

Turns a solid with flat faces into a folded sheet that covers it.

Select the face that stays in place, then the edges to bend. Without edges, Spark Designer chooses bends that reach every face. Edges between two covered faces that are not bent are cut open, with the gap you type. Faces that no bend leads to stay open.

The sheet lies inside the solid, or around it with **Put the sheet around the solid**. Round faces are not covered.

#### Lofted Flange {#sheetLoftButton sheet.loft icon=sheet-loft}

Makes a folded duct between two closed sketches, such as a rectangle and a circle, or an open chute between two open ones.

Draw the two ends on parallel planes, for example with a work plane. Both must bulge outwards everywhere. Spark Designer joins them with flat pieces and a bend between each two, so the duct can be unfolded and made on a press brake. More **Flat pieces** follow a round end more closely. Sharp corners get a small radius for the bends.

Open sketches, such as a U and an arc, must turn one way only, and their ends must point the same way.

The seam of a closed duct lies in the middle of the widest piece. The sheet lies inside the sketches, or around them with **Put the sheet around the sketches**.

#### Contour Roll {#sheetRollButton sheet.roll icon=sheet-roll}

Turns an open sketch of lines and arcs around an axis into a rolled sheet.

Draw the section beside the axis, which can be an axis of the sketch or a line in it. The sheet stays open, so the angle goes up to 359 degrees. Only a straight section that is parallel to the axis can be unfolded.

#### Fold {#sheetFoldButton sheet.fold icon=sheet-bend}

Folds a flat piece of a sheet along the line of a sketch. The size of the flat pattern stays the same.

Draw one line across the face. **Line is** says where the line lies in the bend. The part on the left of the line moves, or the other one with **Move the other side**. The line must divide the sheet into two parts, so cut a rip or a slot first where it does not.

#### Bend {#sheetJoinButton sheet.join icon=sheet-join}

Joins two sheets that lie apart, or two edges of one sheet, with a bend.

Select an edge of each. The edges must be parallel, and the sheets equally thick. Two bodies become one, which keeps the name of the first.

- **Sheets at an angle** get one bend where they meet. A sheet that reaches too far is cut back, with a relief where it goes on beside the bend.
- **Parallel sheets at different heights** get a wall with two bends: at right angles, slanted at 45 degrees, or straight from edge to edge.
- **Sheets above each other** that end on the same side get two bends, or one round bend with **Full radius**.

#### Cut {#sheetCutButton sheet.cut icon=sheet-cut}

Cuts the areas of a sketch out of a sheet, also across its bends.

Draw a closed outline on a flat face. The cut goes through the thickness of the sheet, a distance you type, or through everything behind the face.

With **Cut across bends**, Spark Designer unfolds the sheet around the selected face, cuts it and folds it again. Draw the outline as it is to look in the flat pattern: a slot that leaves the face goes over the bend and up the wall.

#### Rip {#sheetRipButton sheet.rip icon=sheet-rip}

Cuts a sheet open along the lines and arcs of a sketch, so that it can be unfolded.

Only the wall behind the selected face is cut. A round wall can be cut with straight lines.

#### Corner {#sheetCornerButton sheet.corner icon=sheet-corner}

Closes the open corner between two walls by lengthening them until they meet.

Select the narrow end face of each wall. The walls can meet at an angle, or one can go over the end of the other. **Overlap** says how much of the thickness of the other wall is covered: 1 is all of it, and 0 leaves the walls edge to edge. Only the flat part of a wall grows, not its bend.

#### Punch {#sheetPunchButton sheet.punch icon=sheet-punch}

Punches holes or dimples into a flat face, one at each point of a sketch.

Place points with the Point tool in a sketch on the face. The shapes are round, a rectangle, a slot, and a dimple, which raises the sheet and leaves it whole. The length of a rectangle or slot runs along the horizontal axis of the sketch, and **Turned by** turns it.

For a punch of your own, draw its outline as a closed sketch on any plane and choose **Own shape**. The first point that you place in that sketch is the center of the punch. Without one, the middle of the outline is. **Keep Punch** offers the shape in every part. The part has its own copy, so later changes of the sketch or of the list do not change it.

#### Unfold {#sheetUnfoldButton sheet.unfold icon=sheet-unfold}

Lays bends of a sheet flat, so that you can cut holes and slots across them.

Select the flat face that stays in place, then the round faces of the bends to unfold. Without bends, all of them are unfolded. Change the flat sheet, then click **Refold**.

#### Refold {#sheetRefoldButton sheet.refold icon=sheet-refold}

Folds the bends again that Unfold laid flat, with everything you changed in between.

Do not add another flange across an unfolded bend, and do not move the body before you refold it.

#### Front Side {#sheetSideButton sheet.side icon=sheet-side}

Chooses the side of the sheet that the flat pattern shows. Autodesk Inventor calls it the A-side.

Select a flat face. It stays in place when the part unfolds, and lies on top in the flat pattern and in the DXF file. Bends that go up are then those that fold towards this side. The last one in the history counts.

#### Forming Line {#sheetMarkButton sheet.mark icon=sheet-mark}

Shows the lines of a sketch as center lines in the flat pattern, without a bend in the model.

Use it for bends that a machine makes later, or for lines that guide a bend. Draw straight lines on a flat face, and type the angle and radius that the workshop needs. The lines are in the bend table, in the DXF file and on drawings. Neither the part nor the size of the flat sheet changes.

Draw the lines after the bends of that face. When the face moves or the line leaves the sheet, the Flat Pattern panel says that a line is left out.

#### Flat Pattern {#flatPatternButton icon=flat-pattern}

Unfolds a sheet metal part in the 3D view, and shows its size and a table of its bends.

The part opens step by step, then the view turns to look at the flat sheet from above.

- The sheet stays flat while the panel is open. You can turn it, move it and zoom in as usual.
- Drag the slider to fold and unfold the part as far as you like. The small drawing in the panel stays flat, so you can see the folded part beside it.
- The lines in the middle of the bends have one color for bends that go up and another for bends that go down. Select a row of the table, or click a line in the drawing, to see that bend stronger, with its K-factor, bend allowance and bend deduction.
- **Export DXF…** saves the flat sheet for a cutting machine.
- **Fold Back** folds the part again and closes the panel. **Esc** does the same at once.
- While the sheet lies flat, the ribbon shows the **Flat Pattern** tab with the commands below.

The part itself does not change. Other bodies are hidden until you fold it back.

It works on every body that is a sheet of one thickness with plain bends, also an imported one. For a part that was not made as sheet metal, Spark Designer uses a K-factor of 0.44.

#### Export DXF {#flatPatternDxfButton icon=export-dxf}

Saves the flat pattern at full size as a DXF file for a cutting machine.

The file has the layers OUTLINE, BEND_UP, BEND_DOWN and FORM. FORM holds the wide ends of countersinks and the borders of raised shapes.

#### Save Bend Table {#flatBendTableButton icon=bend-table}

Saves the bends of the flat sheet as a table that a spreadsheet can open.

The button is on the **Flat Pattern** tab, which is there while a sheet lies flat. Every bend has a row with its direction, angle, radius, K-factor, bend allowance and bend deduction, in the unit of the document.

#### Check Sheet {#flatCheckButton icon=annotation-check}

Looks for bends that are too tight, and for holes that a bend would pull out of shape.

- A bend is tight when its inner radius is smaller than the thickness of the sheet. The sheet can then crack. Hems are left out, because they are tight on purpose.
- A hole should end at least twice the thickness away from where the bend begins.

These are general rules. Your material and your machine can allow more or less. The panel shows what was found, and nothing changes.

#### Save DXF {#flatDxfButton icon=export-dxf}

Saves the sheet that lies flat at full size as a DXF file for a cutting machine.

It writes the same file as **Export DXF**.

#### Go to Folded Part {#flatFoldBackButton icon=sheet-refold}

Folds the part again, and closes the flat pattern and its tab.

#### Sheet Metal Defaults {#sheetDefaultsButton icon=sheet-defaults}

Sets the rule of a part: the thickness, bend radius, material and other values that its sheets follow.

1. Choose a rule, such as **Aluminum**, or type your own values. A value can use another one: `SheetThickness * 2` stays twice the thickness.
2. Click **OK**.

New sheets, flanges and other commands then start with the values of the rule. Change the rule later, and everything that follows it changes too. To let one flange differ, type another number in its panel.

- **Also change the sheets that have own values** lets sheets that you made before follow the rule.
- **Keep as Own Rule** offers the rule in every part, under the name you typed. **Remove Own Rule** takes it off the list.
- **Also for new parts** gives the rule to each new part when you start its first sheet.
- **Material** lists the material of the part and those of the rules. The part gets the chosen one. To use another, give it to the part first.

The values are also in the table of [parameters](#parametersButton), with names that start with `Sheet`. The K-factors of the metals are those of Machinery's Handbook for bends of 90 degrees. Your own tools can need others, so bend a test piece when the size matters. The rule **Default** fits no special metal.

## Simulate tab {#simulate}

This tab calculates how a body behaves: how it bends and where it is stressed, how it vibrates, when it buckles, and how warm it gets. It also calculates how air or a liquid flows around a body or through it. The calculation runs on your own computer. Most studies use the free program [CalculiX](#calculix), which comes with Spark Designer. Flows use OpenFOAM, which you install yourself.

Click **Simulate** in the [Environments tab](#environments) to open it. To check a part:

1. Click **New Study**, choose the bodies and what you want to know.
2. Check the material with **Study Material**.
3. Click **Fixed** and pick the faces that hold the part.
4. Click **Force** or another load and pick the faces it acts on.
5. Click **Simulate**. The colors show the result, with red for the highest stress.

![A bracket held at its foot and pushed at the top. Colors show the stress, with red in the fillet, and a scale at the left gives the values.](images/stress-result.png)

While the tab is open, green marks show the supports, orange marks the loads, red and blue marks the heat, and blue arrows a flow. The studies are also in the model browser: double-click a load to change it, right-click it for more, and press **Delete** to remove it. Undo and Redo work on the studies while the tab is open.

Studies are saved in the document. Results are not, so click **Simulate** again after you open it. When the model or the study changes, the old results are marked as out of date.

A simulation is only as good as its loads and supports. Check important parts with a second method or a test. Unless you choose otherwise in [New Study](#newStudyButton), the calculation assumes that the part bends only a little and does not yield. Stresses above the yield strength are then not exact.

### CalculiX {#calculix}

CalculiX is a free program that solves most studies. Spark Designer starts it by itself, so you never open it.

- **On Windows**, it is part of Spark Designer, in the folder `toolchains`. If it is missing, run the Spark Designer setup again.
- **On Linux**, it is part of Spark Designer too. If it is missing, install Spark Designer again, or install the package of your system that has the program `ccx`.

### Set up and solve a study

#### New Study {#newStudyButton icon=new-study}

Starts a study of one or more bodies. Choose what to find out:

- **Stress**: How the body bends under steady loads, and where the stress is highest.
- **Vibration**: The frequencies at which the body shakes by itself. Loads are not needed.
- **Buckling**: How much larger the loads can get before a slender body gives way. A factor below 1 means that it buckles under the loads you entered.
- **Heat**: The temperatures after they have settled.
- **Heat and stress**: The temperatures, and the stress that they cause together with the loads.
- **Flow**: The speed and pressure of a gas or a liquid that flows steadily around the body or through it. This needs OpenFOAM, see below.
- **Cooling with air**: How hot boards, chips and cases get in still air, wind or the air of a [Fan](#fanButton). See [Fluid](#fluidButton) for the surroundings.
- **Impact**: What happens in the short time in which parts fall on a floor or hit each other. See [Impact](#impactButton).
- **Warping in 3D printing**: How a printed part bends when its layers cool, and the stress that stays in it. Loads and supports are not needed. See [3D Printing](#studyPrintingButton).
- **Fatigue**: How often the loads can come and go before a crack starts. See [below](#fatigue).
- **Permanent bending**: What gives way under the load, and how much bend is left after the load is gone. This is a stress study in which the material can bend for good.
- **Contact and bolts**: Whether parts slip or come apart. This is a stress study in which parts only touch and rub. Tighten its bolts with [Bolt Preload](#preloadButton).

Studies of stress, vibration, buckling, heat, impact and cooling can have several bodies that touch. [Contacts](#contactsButton) says how they hold together. Flows and warping take one body.

A study of stress has two more choices. Both take longer:

- **Large movements** is for thin parts that bend so far that the load acts on them in another way.
- **The material can bend for good** follows what happens above the yield strength, and shows what stays after the load is gone.

**Programs to install.** Cooling with air, impacts and [Lighter Shapes](#lighterShapesButton) need no other program. All other studies use [CalculiX](#calculix), and flows need OpenFOAM instead. Install OpenFOAM once:

- **Windows**: Download the Windows package from [openfoam.com](https://www.openfoam.com/download/install-binary-windows-mingw.php). Start it as administrator and let it install Microsoft MPI too. Keep the folder that it suggests.
- **Linux**: Install the package `openfoam` of your distribution.

The list beside the button switches between the studies of the document.

### Welds in a study {#studyWelds}

Select the parts in [New Study](#newStudyButton) and leave **Take the welds between them** checked. The solid [welds](#weldButton) then belong to the study, and the parts hold together only at their welds, not over the whole area where they touch. Studies of stress, vibration, buckling and fatigue do this. Between welded parts, nothing presses from one part to the other beside the weld. That is on the safe side for most joints. Set another [contact](#contactsButton) for the pair when you want it.

**Enter loads that have their safety factors in them.** Both standards compare the strength of a weld with such loads:

| Check welds by | How |
|---|---|
| EN 1993-1-8 (Europe) | The directional method, with the tensile strength of the weaker part and a safety factor of 1.25 |
| AISC 360 (USA) | Load and resistance factors, with **Strength of the filler**: 482 MPa for E70. Spark Designer reads it from fillers such as `E7018` or `ER70S-6`. **Welds are stronger across their length** allows up to 1.5 times as much for fillets that are pulled across. Not for the ends of rectangular tubes, or when some welds of a joint carry the load along and others across it |

After [Simulate](#solveButton), the browser says how much of its strength each weld uses, and [Welds](#weldStrengthButton), among the results in the ribbon, lists the numbers.

- The force and the moment of a joint spread over all welds between the same two parts, as in a calculation by hand. When one spot carries much more than its share, the list says so.
- Grooves that go through the whole thickness are as strong as the part and are compared with its yield strength.
- For plug, slot, spot, seam, flare, back, edge and surfacing welds, the list has only the force.
- A fillet on one side only opens at its root when the joint bends. Spark Designer does not check this. Weld both sides, or hold the parts so that they can't bend.
- Right beside a weld, the model has a sharper corner than a real part, and the stress in the colors grows with smaller elements. Go by the list for the welds.

Welds need small elements, so such a study takes longer.

### Fatigue {#fatigue}

A part can break under a load that it holds easily once, if the load comes and goes often enough. A fatigue study takes the largest loads, and these settings:

| Setting | What it means |
|---|---|
| The loads change | From nothing to the full load, back and forth, down to a part of the load, or through a **Load history** that you paste as a column of numbers |
| Should last for | How many cycles you need. The results show by how much the loads could grow until then |
| Surface | Cracks start at the surface. A rough or welded one shortens the life a lot |
| Steady part of the load | How a pull that never goes away counts. **Goodman** is usual, **Gerber** fits tests of tough metals best, and **Soderberg** is the most careful one |
| Has to be true for | How many of 100 parts have to last that long |

All loads come and go together. In a load history, Spark Designer finds the single swings with the rainflow method of ASTM E1049 and adds up their damage with Miner's rule.

**Welds.** A fatigue study with solid [welds](#studyWelds) also finds how long each weld lasts, and [Welds](#weldStrengthButton) lists it. It uses the methods of the International Institute of Welding:

- **Beside the weld** it takes the stress on the part at 0.4 and 1.0 times its thickness from the edge of the weld (the hot-spot method), with class 90 for steel and 36 for aluminum. The result errs a little to the safe side.
- **From the root** through a weld that does not go through the whole thickness, it takes the stress in the throat, with class 36 for steel and 12 for aluminum.

The surface and the steady part of the load do not count at welds, because the stress that welding leaves behind is high anyway. Shear along a weld is not checked. More than 95 of 100 good welds last longer than the result.

Some aluminum alloys and stainless steels in the materials library have values from fatigue tests. For all others, Spark Designer estimates the life from the strength, which can be off by ten times and more. Large parts last a little less than small test samples, which is not included. Do not use the result as the only proof for a part on which safety depends.

#### Study Guide {#studyGuideButton icon=study-guide}

Shows or hides the list beside the model that leads through a study: what is there, and in bold what to do next. Click a line to do it or to change it.

After [Simulate](#solveButton), the guide says in words what the results mean, such as “It holds, and could take 1.67× this load.”

#### Edit Study {#editStudyButton icon=study-settings}

Changes the name, the kind, the bodies and the other choices of the study.

After you choose another body, pick the faces of the loads and supports again.

#### Copy Study {#copyStudyButton icon=copy-study}

Makes a second study with the same material, loads and supports, for example to compare two loads.

#### Delete Study {#deleteStudyButton icon=delete-study}

Removes the study from the document. Undo brings it back.

#### Study Material {#studyMaterialButton icon=study-material}

Sets how stiff, strong and heavy the body is, and how it carries heat.

A new study takes the [material of the document](#materialChoice). If none was chosen yet, it takes mild steel.

Choose another one from the list, or click in the field and type a part of its name. The list has your own materials and all of the [Materials](#materialsButton) window. **My own values** takes the numbers from a data sheet.

Some values are not known for every material. Those fields stay open, so that you can type them. Spark Designer says so if a study needs a value that is missing: stiffness for stress, vibration and buckling, heat conduction for temperatures, and growth for thermal stress.

The strength of materials that break before they yield, such as glass and gray cast iron, is their tensile strength.

The values are typical ones. The real strength depends on the exact alloy and its treatment. Wood, timber and composites are calculated as equally stiff in all directions, with the stiffness along the grain, so check them with care.

#### Contacts {#contactsButton icon=study-contacts}

Says what happens where the parts of a study touch: glued, sliding, or able to come apart.

A study of stress, vibration, buckling or heat can be about several bodies. Select them all in **New Study** or **Edit Study**. Then choose for all parts that touch, or for one pair:

- **Glued**: They move together over the whole area, as when they are bonded. For parts that are welded only at their edges, take the [welds](#studyWelds) into the study instead.
- **Sliding**: They slide along each other without friction, but stay together.
- **Touching**: They press on each other, rub, and can come apart. This takes longer.
- **No contact**: They go through each other as if the other one was not there.

After **Simulate**, the browser shows the force that passes between each pair.

#### 3D Printing {#studyPrintingButton icon=study-printing}

Says how the body is 3D printed, so that the study counts with its layers, its infill and its walls.

A printed part is weaker between its layers than along them, and most of its inside is air. Studies of stress, vibration and buckling take this into account:

1. Choose a plastic with **Study Material**. The ones for this have names that begin with 3D Printed. Type the values that Spark Designer does not know from the data sheet of the filament.
2. Click **3D Printing** and choose which way is **Upward** while the part is printed.
3. **Between the layers** says how much of the stiffness and the strength is left there. Spark Designer has measured values for PLA, PLA+, ABS and polycarbonate. For another plastic, print a few bars standing and lying, break them, and type how the two compare.
4. Enter the **Infill** and its pattern, the **Wall thickness** and the thickness of **Top and bottom** as in your slicer. The wall thickness is the number of walls times the width of a line. The infill angle counts from the X axis.

The stress is the one in the plastic itself, in the most loaded wall of the infill. **Load between layers** in the list of results shows how close the layers are to coming apart: at 100 %, they do. The safety factor takes the worse of the two.

The results are estimates. The printer, the temperature, the speed and the brand of the filament change the real strength. The infill counts as an even material, which is within about 20 % of its real stiffness, and within about 35 % of the stress in it. Thin infill walls can also fold before they break, mostly below 15 % infill, and the study does not check that. Studies with heat take the part as solid plastic.

**Warping.** Hot plastic shrinks as it cools. Each new layer pulls on the ones below, so the corners of a part lift. To see by how much, start a study of the kind **Warping in 3D printing**, choose the plastic, and set the temperatures in **3D Printing**:

- **Plastic sets at**: Below this temperature, the plastic is stiff and pulls. For most plastics, it is the glass transition in the data sheet. Spark Designer fills in common values for PLA, PETG, ABS, ASA, HIPS, nylon and polycarbonate.
- **Print bed** and **Air around the part**: In a closed printer, the air gets warm, which is the best help against warping.
- **Bed lets go at**: How hard the part has to pull before it comes off the bed. **Never** holds it to the end. PLA on glass held about 0.4 MPa with a bed of 60 °C and more than 3 MPa at 70 °C in a test where strands were pushed off sideways.

**Simulate** prints the part slice by slice in the calculation and then takes it off the bed. The message says how far the bottom is from flat. The list of shapes beside the results switches between the part **Off the print bed** and **Still on the print bed**, where the load between the layers is highest. If the part comes off the bed while it is printed, a message says so.

These are rough estimates. For 18 plates of ABS that were measured in a study, 12 came out between half and twice the real warping, and thin plates of 1.5 mm came out too high. So compare shapes, directions and temperatures with it, and do not rely on the exact number. The pull at the edge of the bed also rises with smaller elements.

#### Best Direction {#printDirectionButton icon=print-direction}

Compares the ways to lay the body on the print bed, and finds the one in which the layers hold best.

Simulate the study first. The list has every direction in which a flat face of the body lies on the bed, the strongest first, with the load between the layers and the height of the print. The numbers come from the stress of the last results, so click **Simulate** again after you choose one. The list does not count supports, which overhangs need while the part is printed.

#### Reinforce {#reinforceButton icon=print-reinforce}

Adds infill where it helps most, and walls, until the printed part is strong enough.

Enter the safety factor that the part should have and how dense the infill may get. Spark Designer solves the study, tries denser infill and one more line of wall, keeps the one that gains more for its weight, and goes on until the part is strong enough. The study then has the new walls and the denser regions, and the message says how much more the part weighs.

Thicker walls often help more than infill, above all when the part bends. Clear **Make the walls thicker where that helps more** to change the infill only. At the edge of a fixed face, the calculated stress has no limit, so the most loaded 0.5 % of the places does not count. To remove the denser regions, open **3D Printing** and clear **Keep the denser infill where the load is high**.

#### Save for Slicer {#slicerFileButton icon=print-slicer}

Saves the body as a 3MF file for a slicer, with its infill, its denser regions and its walls.

Choose PrusaSlicer, OrcaSlicer or Bambu Studio, or Cura. The part lies on the bed as you set it in **3D Printing**. Open the file in the slicer, choose your printer and filament there, and look at the infill in the preview before you print. Bambu Studio can leave out the settings of files from other programs. If the preview shows the same infill everywhere, use OrcaSlicer.

#### Fixed {#fixedSupportButton icon=support-fixed}

Holds faces so that they cannot move at all, as a weld or a firm clamp does.

#### Frictionless {#frictionlessSupportButton icon=support-frictionless}

Lets faces slide, but not lift off or sink in, as on a smooth table. It also works for the cut face of a symmetric part.

#### Pin {#pinSupportButton icon=support-pin}

Holds a round face as a pin or a bearing does. Choose whether it holds the face across the axis, along the axis, and against turning.

#### Displacement {#displacementSupportButton icon=support-displacement}

Moves faces by a distance along X, Y or Z. Directions that are not ticked stay free. A distance of 0 holds the faces in that direction.

#### Force {#forceLoadButton icon=load-force}

Pushes or pulls on faces. The size is the total of all the faces, in newtons. The weight of 1 kg is about 9.81 N.

Choose the direction: against the face, along an axis, or your own. A negative size turns the force around.

![The Force panel over the 3D view, with fields for the faces, the size and the direction. Arrows show the force on the top of the bracket.](images/force-panel.png)

#### Pressure {#pressureLoadButton icon=load-pressure}

Presses against faces, as a gas or a liquid does. 1 MPa is 10 bar. A negative size pulls.

#### Bearing Load {#bearingLoadButton icon=load-bearing}

Pushes on the wall of a hole or on a shaft, as the other part does: strongest in the middle, and only on the side that is pressed.

#### Moment {#momentLoadButton icon=load-moment}

Twists faces around an axis, in newton meters. For round faces, the axis is the one of the face.

#### Gravity {#gravityLoadButton icon=load-gravity}

Adds the weight of the body itself. The size is the acceleration, so 9.81 m/s² is the earth, and larger numbers stand for shocks.

#### Spin {#spinLoadButton icon=load-spin}

Turns the whole body around the axis of a round face. The speed pulls the material outward.

#### Bolt Preload {#preloadButton icon=load-preload}

Tightens a bolt with a force in newtons. It needs a study of the kind **Contact and bolts**, with the bolt and the parts that it holds as bodies.

1. Pick the round shank of the bolt, between its head and the nut or the thread.
2. Enter the force. A steel bolt M8 of class 8.8 is usually tightened with about 17,000 N.
3. Glue the thread with [Contacts](#contactsButton), because Spark Designer does not calculate the threads.

The bolts are tightened first, and then the other loads come. The results say how much each bolt pulls under the load, and whether friction is enough to keep the parts from slipping.

#### Impact {#impactButton icon=load-impact}

Says how fast bodies hit a hard floor, another part, or their own supports. It needs a study of the kind Impact.

Type the height of a fall or a speed. For a part that hits another one, add both to the study, and hold the second one with a support if it cannot fly away. Spark Designer moves the parts to where they first touch, so the way there takes no time. Very small parts and small elements make the calculation longer. A part that falls on a corner tumbles and hits again, which can take minutes. **Stop Here** ends the calculation and shows what was found until then.

#### Fan {#fanButton icon=cooling-fan}

Blows air through a round opening. It needs a study of the kind Cooling with air.

Click the edge of a round hole or a flat wall to put the fan there, or type its diameter and its middle. Type how much air it moves in an hour and choose where it blows to. Read the amount from the curve in the data sheet of the fan, because a fan moves less air through a narrow case than in the open.

#### Warming {#warmingLoadButton icon=load-warming}

Warms the whole body evenly, so that it grows. A negative number cools it. Where supports stop the growth, stress builds up.

#### Temperature {#temperatureLoadButton icon=heat-temperature}

Keeps faces at a temperature. For heat studies.

#### Heat Flow {#heatFlowLoadButton icon=heat-flow}

Sends heat into faces, in watts for all the faces together. A negative number takes heat out.

#### Convection {#convectionLoadButton icon=heat-convection}

Cools or warms faces with the air or liquid around them.

Type its temperature and how well it carries heat away: about 5 to 25 W/(m²K) for still air, and up to 200 for a fan.

#### Heat Source {#heatSourceLoadButton icon=heat-source}

Makes heat evenly inside the whole body, as electric current does. The size is the total in watts.

#### Heat Spot {#heatSpotLoadButton icon=heat-spot}

Sends heat into a round spot of a face, as a part that is mounted there does. The size is in watts.

Pick the face, and enter the diameter of the spot and where its middle is. After **Simulate**, the model browser shows the highest temperature in each spot, and the report lists them.

For a circuit board, [Simulate Circuit](#simulateCircuitButton) can add a spot for every component.

#### Wind {#windButton icon=flow-wind}

Lets a gas or a liquid flow around the bodies. For studies of flow and of cooling with air.

Type the speed far away from the body, and the direction that the fluid flows to. Spark Designer adds the space around the body by itself. The report gives the force on the body and its drag coefficient.

![Lines show the air that flows around a bracket, colored by speed: green where it is slow behind the bracket, red where it is fast beside it. A scale at the left gives the speeds.](images/flow-lines.png)

To find how air flows through a body instead, leave out the wind and give each hole a speed, a volume or a pressure.

#### Flow Speed {#flowSpeedButton icon=flow-speed}

Sets how fast the fluid comes in through a hole, in m/s. A negative size lets it out.

Pick the flat face around the hole. Spark Designer closes the hole there and fills the space inside with the fluid. If the faces have no holes, the body itself is taken as the fluid.

#### Flow Volume {#flowVolumeButton icon=flow-volume}

Sets how much fluid comes in through a hole, in liters per minute. A negative size lets it out.

Pick the flat face around the hole. When it has several holes, the volume is the total of all.

#### Flow Pressure {#flowPressureButton icon=flow-pressure}

Sets the pressure at a hole, compared with the surroundings, in kPa. 0 is an open end.

A flow through a body needs at least one, so that the fluid can come in or leave there. 100 kPa is 1 bar.

#### Fluid {#fluidButton icon=flow-fluid}

Chooses the gas or liquid of a flow study, such as air, water or oil, or says how warm the air around parts is.

Choose **My own values** to type the density and the viscosity from a data sheet.

In a study of cooling with air, the button is called **Surroundings**. It sets how warm the air is, which way is up, how much heat the surfaces radiate, and above which temperature a part is reported.

#### Mesh Settings {#meshSettingsButton icon=mesh-settings}

Sets the size of the small elements that the body is divided into.

Spark Designer chooses one that fits the body. Smaller elements give more exact results and take longer.

To see whether the elements are small enough, halve their size and simulate again. When the result hardly changes, they are.

**Leave out holes up to** fills round holes and slots up to this size for the calculation, because hundreds of small holes take very long. The model itself stays as it is. Keep the holes where the stress around them matters.

#### Local Size {#localSizeButton icon=mesh-local}

Uses smaller elements on some faces, for example on a fillet where the stress is highest. Flow studies choose small elements at the walls by themselves.

#### Refine {#refineButton icon=mesh-refine}

Solves a study of stress or fatigue again and again, each time with smaller elements where the stress is highest, until it hardly changes.

A table shows the stress of each round. If it settles, the peak is real and you can trust the number. If it grows with every round, it comes from a sharp inner corner, where the calculation has no limit. Add the fillet that the real part has. Refine takes as long as all of its rounds together, and the settings of the study stay as they are.

#### Simulate {#solveButton icon=simulate}

Calculates the study. It takes from seconds to minutes, and **Cancel** stops it.

If something is missing, such as a support that stops the body from sliding away, a message says what. Afterwards the message says in words what the results mean, and so does the [Study Guide](#studyGuideButton).

#### Show Results {#showResultsButton icon=results-show}

Switches between the results and the model with its loads.

The lists beside it choose what the colors show, such as stress, movement or safety factor, which shape of a vibration or which moment of a print is shown, and how much the movement is enlarged. The safety factor is the yield strength divided by the stress. Below 1, the part bends for good.

A study of fatigue shows the **Life** as powers of ten, so that 6 stands for a million cycles, and the **Fatigue safety factor**, by which the loads can grow so that the part still lasts as long as you want.

For a flow, the lists choose the speed or the pressure, and where it is shown: as **Flow lines** that follow the fluid, on the **Walls**, or on a **Cut** through the fluid. The slider moves the cut.

Flows are steady and at most about 100 m/s fast in a gas. Behind a blunt body, a real flow often swings back and forth, and Spark Designer then shows a message. Drag and pressure loss are usually off by some percent, and more in narrow or short passages, so use them to compare shapes.

Around a body in the wind, Spark Designer makes the elements smaller by itself at thin edges, such as those of fins, and behind the body. Behind blunt edges and a flat tail the drag still comes out too high, and falls with smaller elements, which take longer. In trials, model rockets with fins came out a tenth to a third above the quick estimate of the Rocket tab, most with thick fins.

For cooling with air, the lists show the temperature of the parts, or the way, the speed and the temperature of the air. The message names the hottest part. Such a study takes about half a minute at the usual size. It counts round and slanted surfaces as small steps, so their results are less exact.

For several bodies, one list shows a single part, to see where the others touch it. For an impact, it has each moment and the highest stress of all moments.

#### Animate {#animateButton icon=results-animate}

Moves the body back and forth, to show how it bends or vibrates.

#### Min and Max {#extremesButton icon=results-extremes}

Marks the places with the lowest and the highest value.

At a sharp inner corner or at the edge of a fixed face, the stress keeps rising as the elements get smaller. That is a limit of the method. Add the fillet that the real part has.

#### Mesh Lines {#meshLinesButton icon=results-mesh}

Draws the edges of the elements on the result.

#### Report {#reportButton icon=study-report}

Saves the study with its material, loads, supports, results and pictures, as a web page or a PDF file.

#### Compare {#compareStudiesButton icon=study-compare}

Shows the results of two studies side by side, with the same colors for both and a table of their numbers.

Simulate both studies first, for example a study and a changed copy of it. The two views turn together. The last column of the table says by how much the second study differs from the first one.

#### Force Curve {#forceCurveButton icon=impact-curve}

Shows how the force of an impact grows and fades. The button is there after an impact study is solved.

The line marks the moment that is shown. Animate plays all moments, and the list under Results picks one.

#### Welds {#weldStrengthButton icon=weld}

Lists what each weld carries and how much of its strength that uses. The button is there after a study with [welds](#studyWelds) is solved.

| Column | What it says |
|---|---|
| Force | What passes from one part to the other through the whole weld |
| Throat | The thickness of the weld that carries the load |
| Stress | At the place of the weld that is used most, as the standard counts it |
| Allowed | What the standard allows there |
| Used | The stress as a share of what is allowed. Above 100 %, the weld does not hold, and the row is bold |

After a [fatigue study](#fatigue), the list shows for each weld where a crack starts first, how long that takes, and by how much the loads can grow.

#### Lighter Shapes {#lighterShapesButton icon=study-lighter}

Finds shapes that carry the loads of a stress study with less material, and shows several of them side by side.

Set up a stress study of one body with its supports and loads. Say how much material should stay, and how the part is made: cut from all sides for a 3D printer, or straight through for a saw, a laser or a mill. Faces with supports and loads stay, and so do others that you pick. The window compares the weight, the stiffness and the safety factor of the shapes, and adds the one you choose as a new mesh body. **Save as STL** writes it to a file for a 3D printer. The safety factor is an estimate. The part's own weight is left out.

#### Export Mesh {#meshButton icon=mesh}

Divides a body into small elements and saves them for another simulation program.

Set the element size, then choose an INP file for CalculiX or an MSH file for OpenFOAM.

## Electronics tab {#electronics}

An electronic device is a circuit board with its components, as a 3D model that also knows its connectors and connections. You draw the circuit and the board in KiCad, a free program with windows of its own, and open the board here. A PLC can be made without it, with [New PLC](#newPlcButton).

KiCad 10 comes with Spark Designer for Windows and Linux, with its libraries of symbols, footprints and 3D models. They have thousands of parts, among them resistors, connectors, voltage regulators, ESP32 modules and other microcontrollers. KiCad does not run on Android, but finished devices open there.

- **At its first start**, KiCad asks a few questions. The answers that it suggests are fine.
- **On Windows**, KiCad is a choice in the setup of Spark Designer. If you left it out, start the setup again and choose it, or install KiCad 7 or newer yourself. KiCad's add-ons that need the Python package numpy do not run in the KiCad of Spark Designer. Install KiCad from [kicad.org](https://www.kicad.org) for them.
- **On Linux**, KiCad needs the system's package `fuse3`. The packages of Spark Designer install it. With the AppImage or the `.tar.gz` file, install it yourself if KiCad does not start.

Click **Electronics** in the [Environments tab](#environments) to open it.

#### New Circuit {#newCircuitButton icon=circuit-new}

Starts a schematic and a circuit board in KiCad.

1. Enter the length and width of the board, and click **OK**. You can change its outline in KiCad later.
2. Choose a name and a folder. The project gets a folder of its own there, because KiCad saves several files.
3. KiCad opens with the new project. Double-click the schematic, the file that ends in `.kicad_sch`.
4. Press **A** to choose a component from the libraries, such as `ESP32-WROOM-32E`, and click where it belongs. Press **W** to draw a wire between two pins.
5. Save, then choose **Tools > Update PCB from Schematic**. Place the components on the board and draw the tracks between them.
6. Save the board. Spark Designer notices it, and [Open Board](#openKicadBoardButton) makes a 3D device from it.

#### Edit Circuit {#editCircuitButton icon=circuit-edit}

Opens the schematic and the board of this device in KiCad. If the document is not a device, or its board has moved, choose the KiCad file.

After you save the board in KiCad, [Update Board](#updateBoardButton) brings the changes in.

#### Open Board {#openKicadBoardButton icon=circuit-board}

Makes a 3D device from a KiCad board, with the board and every component as a body.

1. Save the board in KiCad.
2. Click **Open Board** and choose the `.kicad_pcb` file.
3. Save the document. It then holds everything, and can be opened on a computer without KiCad.

The middle of the board lies at the origin, with its bottom side on the XY plane. Components without a 3D model in KiCad are not shown, and a message names them. **File > Import into This Document** adds only the shape of a board to the document that is open.

Spark Designer does not follow later changes in KiCad by itself. [Update Board](#updateBoardButton) brings them in.

#### Update Board {#updateBoardButton icon=circuit-board-update}

Brings in what has changed in KiCad since the board was opened.

1. Save the board in KiCad.
2. Click **Update Board**. If the board file has moved, choose it.
3. Look at the list of changes and click **Update**.

What did not change on the board stays where it is, with everything that you added to it here. **Undo** brings the old board back.

#### KiCad {#kicadButton icon=kicad-project}

Opens KiCad's own start window, with all of its tools.

The editor for symbols, KiCad's add-ons and the projects that you opened last are only there. It is under **KiCad Tools**, like the next six commands.

#### Footprint Editor {#footprintEditorButton icon=kicad-footprint}

Draws footprints, the pads on a board that a component is soldered to. Use it for a component that the libraries don't have.

KiCad's start window opens: click **Footprint Editor** there. KiCad loads the libraries only this way.

#### KiCad Libraries {#kicadLibrariesButton icon=kicad-libraries}

Brings more symbols and footprints into KiCad than it has itself: those of SparkFun and Espressif, which come with Spark Designer, and your own from a folder.

1. Choose the folder with your libraries. Spark Designer finds the symbols (`.kicad_sym`) and footprints (`.pretty`) in it and in the folders below it.
2. Click **OK**. KiCad shows the libraries at its next start.

Spark Designer looks through the folder again each time it starts KiCad, so new libraries appear by themselves. It adds one line with the name Spark Designer to KiCad's list of libraries and leaves the others as they are. This needs KiCad 10, which comes with Spark Designer.

- **On several computers**, keep the folder in [Spark Vault](#pdm) or on a shared drive, and choose it once on each computer. With Spark Vault, choose the folder in your copies. Use **Get Latest** to get what others have changed, and **Check Out** before you change a library.
- **A library with the name of another one** is left out, because KiCad tells them apart by their names. A message lists it. Give the file or folder another name.
- **3D models** of your own footprints are found on every computer if their path in the footprint starts with `${SPARK3D_LIBRARY_FOLDER}`, which is the folder that you chose. KiCad has to be started from Spark Designer for that, and for the 3D models of SparkFun and Espressif.
- **Before you remove Spark Designer** and keep a KiCad 10 of your own, clear the folder and the check mark here. Otherwise KiCad reports that the list is missing.

Libraries that you download elsewhere, such as from the maker of a part, work too: save them in your folder.

#### Gerber Viewer {#gerberViewerButton icon=kicad-gerber}

Shows Gerber and drill files, which a board is manufactured from. Check them here before you order a board.

#### Image Converter {#imageConverterButton icon=kicad-image}

Makes a symbol or a footprint of a picture, such as a logo to print on the board.

#### Circuit Calculator {#circuitCalculatorButton icon=kicad-calculator}

Calculates values for circuits, such as the width of a track for a current, resistors for a voltage regulator, and distances between tracks.

#### Drawing Sheet Editor {#circuitSheetButton icon=kicad-sheet}

Changes the frame and the title block around a schematic or a board in KiCad. [Drawings](#drawings) of Spark Designer do not use it.

#### New PLC {#newPlcButton icon=plc}

Makes a programmable logic controller (PLC) as a new document: a housing for a mounting rail with two rows of terminals. It is of no maker.

1. Enter how many inputs and outputs it has. The digital ones are for 24 V, the analog ones for 0 to 10 V.
2. Click **OK**, and save the document. It opens in a tab of its own.
3. Write or choose its program in [Simulate Circuit](#simulateCircuitButton), or place it in an assembly first and connect it with [Wiring](#wiringButton).

X1 has the supply (24V and GND) and the inputs, X2 has the outputs.

#### Device Contents {#deviceContentsButton icon=device-contents}

Lists the connectors with their pins, the components and the connections of the board.

#### Simulate Circuit {#simulateCircuitButton icon=simulate-circuit}

Applies voltages to the board and calculates the voltage of every connection over time.

1. Check the ground and the voltages that are applied from outside. Spark Designer suggests them from names such as `GND` and `+5V`.
2. Enter the time to simulate. The voltages are switched on at its start.
3. Click **Simulate**, and check the connections to see in the graph. Point at the graph to read the values.

**Components** shows the voltage, current and power of each component, and what it does, such as "Lit 40 % of the time" for a lamp or "Turns at 2950 rpm" for a motor. One that gets more than its limit is red and at the top. The limits come from the size of a resistor, the kind of a diode or transistor, and a voltage in the value of a capacitor, such as `10uF/25V`.

These components are simulated: resistors, capacitors, inductors, diodes, LEDs, Zener diodes, common transistors, linear voltage regulators, common operational amplifiers, potentiometers, batteries, fuses, switches, jumpers, relays, lamps, DC motors, servos, buzzers, speakers and displays. **What is simulated** names the components that are left out, such as chips without a model, and what Spark Designer had to assume. The models are typical for their kind and not the data of a manufacturer, so check important values against the data sheet.

**Switches and potentiometers** can be moved before the simulation starts. A switch is not pressed, pressed, or pressed **For a time**, between two moments that you enter. A potentiometer is turned to a percentage of its way. Contacts close cleanly and don't bounce. Rotary switches and encoders are left out.

Some parts need their ratings in the value in KiCad:

| Part | Value, for example | What is assumed |
|---|---|---|
| Lamp | `12V 5W` | The resistance of the hot lamp, also while it is cold |
| DC motor or fan | `12V 0.5A 3000rpm` | Six times the current at standstill, and a load that takes the rated current at the rated speed |
| Relay | `12V` | A coil of 0.36 W that pulls in at 70 % and releases at 25 % of its voltage. Without a value, 5 V |
| Buzzer | `active` if it makes its own tone | Otherwise it needs a tone from the circuit |
| Speaker | `8` | Its resistance in ohms |

A servo turns to the angle that the length of its pulses asks for. The current it needs to move is not simulated.

**Displays** appears when the board has a display. Choose one, and move the slider to see what it showed at each moment:

- Displays of digits with seven segments, with one or more digits. Spark Designer reads them from the current in each segment.
- Text displays with an HD44780 or a compatible chip, on wires or behind an I2C adapter with "I2C" and "LCD" in its value. The size comes from the value, such as `LCD2004`.
- OLED displays with an SSD1306 or SH1106 on I2C, with 128 × 64 or 128 × 32 dots.

Text and OLED displays need an AVR chip or a Raspberry Pi computer with a program. I2C works on the I2C pins of the chip. The usual addresses are 0x27 for text and 0x3C for OLED, and another one can be in the value, such as `LCD1602 I2C 0x3F`. Characters that a program draws itself appear as ▒.

**Programs of microcontrollers:** a board with one of these microcontrollers can run its real program in the simulation:

| Chip or board | Works with the circuit | Needs |
|---|---|---|
| AVR, such as an ATmega328P or ATtiny85, and the Arduino Uno, Nano, Mini and Mega | Pins, PWM, analog inputs, serial port, displays | Nothing else |
| STM32 F0, F1, F4, F7 and G0, and boards such as the Blue Pill and Black Pill | Pins, PWM, analog inputs, serial ports | Renode |
| nRF52840 and FE310 | Pins and serial ports | Renode |
| ESP32, ESP32-S3, ESP32-C3 and ESP32-C6, and boards with them such as the ESP32 DevKit | Pins, PWM, analog inputs, the two analog outputs of the first ESP32, serial port and USB serial | Nothing else |
| Raspberry Pi Pico and Pico W, and other boards with an RP2040 | Pins, PWM, PIO, analog inputs, serial ports and USB serial, the LED on the Pico | Node.js |
| Raspberry Pi computers with a 40-pin connector, such as the Pi 3, 4, 5 and Zero | Pins, PWM, displays, analog converters, serial output of a program in Python | Python |

The Raspberry Pi Pico 2 and the ESP32-S2, C2, H2 and P4 can't run a program.

1. Make the compiled program, a `.hex`, `.elf`, `.uf2` or `.bin` file. In the Arduino IDE, use **Sketch > Export Compiled Binary**, and take the file without `with_bootloader` in its name. STM32CubeIDE and PlatformIO put an `.elf` file into the folder of the build. For a Pico, take the `.uf2` file that you would copy to it. For an ESP32, see below.
2. Click **Choose…** beside the chip and choose the file.
3. Check the clock of the chip. Spark Designer takes it from the crystal on the board, and otherwise suggests 8 MHz.
4. Click **Simulate**. **Serial output** shows the text that the program sends over its first serial port.

The digital pins, PWM, analog inputs and pull-up resistors of the chip act on the circuit and the circuit acts on them. A program starts from an empty EEPROM each time. Text can't be sent to the program, and other chips on the board, such as sensors and wireless modules, are not simulated. Times over 0.2 s are calculated in longer steps, which makes fast PWM less exact.

**Renode** is a free program that runs the programs of ARM and RISC-V chips. When a board needs it and Spark Designer can't find it, the window says so:

1. Click **Download Renode**. Take the file with `windows-portable` or `linux-portable` in its name, and unpack it.
2. Click **Choose Folder…** and choose the unpacked folder. Spark Designer remembers it.

These simulations are slow: a hundredth of a second of the circuit takes some seconds. The clock beside the chip must be the one that the program sets, for example 72 MHz for most programs of a Blue Pill. Spark Designer and the chip exchange the state of their pins up to 10,000 times in one simulation and never more often than every 5 microseconds, so shorter pulses are lost. Simulate a shorter time to see fast signals better. Conversions of analog values with DMA or interrupts don't work on the F1, F4 and F7.

**Node.js** is a free program that Spark Designer uses for the RP2040, the chip of the Raspberry Pi Pico. When it is missing, click **Download Node.js** in the window and install it, version 18 or later. If you unpacked it instead, click **Choose Folder…**.

These simulations are much faster than those with Renode, and the pins are exchanged up to 50,000 times and never more often than every 2 microseconds. The clock of the chip is the one that the program sets. Some things are different from a real Pico:

- Only the first of the two cores is simulated. Spark Designer says so when the program starts the second one.
- The LED, Wi-Fi and Bluetooth of a Pico W hang on another chip, which is not simulated.
- Text that the program sends over USB in its first hundredths of a second is lost, as with a real one, because the computer has not opened the connection yet. A serial port on pins shows it.
- MicroPython and CircuitPython programs can't be loaded, only compiled ones.

**For an ESP32**, take the `.bin` file whose name ends in `.merged.bin`, which the Arduino IDE makes with **Sketch > Export Compiled Binary**. The `.bin` file of the program itself, such as `firmware.bin` of PlatformIO, works too while the files of the bootloader and the partitions stay where the build put them. These simulations are about as fast as those of a Pico. Some things are different from a real ESP32:

- Wi-Fi and Bluetooth are not simulated. A program that waits for a connection keeps waiting.
- The signals of I2C, SPI, addressable LEDs and additional serial ports don't reach the pins, so displays and sensors on them don't work.
- The S3, C3 and C6 always run at their highest clock. If the program sets a lower one, short waits that count clock cycles end too early.
- Boards whose pins have other names than `GPIO4`, `IO4` or `D4` of the chip, such as the XIAO and Nano ESP32, are not recognized.
- If BOOT (GPIO0, or GPIO9 on the C3 and C6) is low at the start, the chip waits for a new program, as a real one does. Spark Designer says so.

**For a Raspberry Pi computer**, choose a program in Python, a `.py` file. A component is recognized by its value, such as `Raspberry Pi 5`, and its 40 pins, as KiCad's library has it. The program is not simulated: it really runs on your computer, with simulated pins and a simulated clock.

1. Install [Python](https://www.python.org/downloads/), version 3.9 or later. Spark Designer says so when it is missing. If your program uses GPIO Zero, also enter `py -m pip install gpiozero` in a terminal, or `python3 -m pip install gpiozero` on Linux.
2. Choose the program. Read it with **Show Program…** if it is not your own, because it can do what any other program on your computer can, such as change files.
3. Turn on **Allow this program**. Spark Designer remembers this for exactly this text, on this computer only. Without it, the simulation does not start.

Programs can use GPIO Zero, RPi.GPIO, spidev, smbus, smbus2 and serial. A Raspberry Pi has no analog inputs, so programs often read an MCP3008. That chip and the MCP3004, MCP3204 and MCP3208 work on the SPI pins GPIO9, GPIO10 and GPIO11, with GPIO8 or GPIO7 at CS. Text and OLED displays work too. Some things are different from a real Raspberry Pi:

- Only the time that the program waits passes in the circuit, because the speed of the computer is not simulated. A program that calculates for more than 3 seconds without a pause gets out of step, and Spark Designer says so.
- The program starts at once when the power comes on. A real one takes many seconds to start Linux.
- Linux itself, the camera, the screen, sound, and the libraries pigpio, lgpio and Blinka are not there. Other sensors on I2C don't answer.
- The network and the files that the program uses are those of your computer.
- A program can only be one file. Packages from the internet must be installed in the same Python.

**Programs of PLCs:** a PLC from [New PLC](#newPlcButton), or a component of a board with "PLC" in its value and terminals such as `24V`, `GND`, `I0.0` and `Q0.0`, runs a program in Structured Text, one of the languages of the standard IEC 61131-3. Nothing else has to be installed to run it. The free [OpenPLC Editor](https://github.com/Autonomy-Logic/openplc-editor) also draws ladder diagrams and function blocks, and turns them into Structured Text.

To write a program in Spark Designer:

1. Click **Edit Program of PLC1…** below the list of programs.
2. Choose an example under **Start from an Example**, such as a blinking lamp, a motor with start and stop buttons, a part counter, a traffic light or a thermostat. Or change the program that is there.
3. The list at the right has the terminals of this PLC and their places in the program. Double-click one to write its place at the cursor.
4. Spark Designer checks the program while you type, and says what is wrong and in which line. **Go to the Mistake** takes you there.
5. Click **Use Program**. **Save As…** also keeps it as an `.st` file, which the OpenPLC Editor and other programs can read.

To use a program from the OpenPLC Editor or another one:

1. Give the inputs and outputs of the program their places, as in the table. Build the project in the OpenPLC Editor. It writes the file `program.st` into a folder inside `build` in the folder of the project.
2. Click **Choose…** beside the PLC and choose the file. A mistake in the program is shown with its line.
3. Enter a time of some seconds, set the switches, and click **Simulate**.

| Terminal | Place in the program | Meaning |
|---|---|---|
| `I0.0` or `DI0` | `%IX0.0` | Input: on above 15 V, off below 5 V, and as before in between |
| `Q0.0` or `DO0` | `%QX0.0` | Output: connects the 24 V supply, up to 0.5 A |
| `AI0` | `%IW0` | Analog input: 0 to 10 V is 0 to 65535 |
| `AQ0` or `AO0` | `%QW0` | Analog output: 0 to 65535 is 0 to 10 V |

This program switches a lamp on half a second after a button is pressed:

```
PROGRAM Main
VAR
  Button AT %IX0.0 : BOOL;
  Lamp AT %QX0.0 : BOOL;
  Wait : TON;
END_VAR
  Wait(IN := Button, PT := T#500ms);
  Lamp := Wait.Q;
END_PROGRAM

CONFIGURATION Config
  RESOURCE Controller ON PLC
    TASK Main_Task(INTERVAL := T#20ms, PRIORITY := 1);
    PROGRAM Main_Run WITH Main_Task : Main;
  END_RESOURCE
END_CONFIGURATION
```

Spark Designer runs each task at its interval, with the standard timers, counters and functions. The time that a real PLC needs for its calculations is not simulated. Classes, methods, references, tasks that start with an event, and communication such as Modbus are not supported. Project files of Siemens, Allen-Bradley and other makers can't be opened: write the program again in the OpenPLC Editor, or export its Structured Text and adapt it. Test a program on the real machine with all its safety devices before you rely on it.

**How warm the board gets:** after a simulation, click **Board Heat…** to make a study of the board, with the average power that each component turned into heat.

1. Enter the temperature of the air and choose what cools the board. **Still air** and **Wind** follow the air around the board and its components, and need no other program. **A fixed number** is quicker, takes the board alone and needs [CalculiX](#calculix). About 10 W/(m²K) is right for still air then, and 25 to 50 for a small fan.
2. Enter how many copper layers the board has and how much of it they cover. Click **OK**, then **Simulate** in the Simulate tab.
3. The colors show the temperatures, and the model browser lists them. Double-click a component there to change its power.

The heat of a chip is what the other parts leave of the power from the supplies. If there are several such chips, Spark Designer shares that heat equally among them and says so. With **A fixed number**, all heat goes into the board and the air does not cool the components themselves, so the real board is usually a little cooler. The inside of a component is hotter than the board below it: its data sheet says by how much for each watt. The copper is spread evenly over the board, so wide copper areas below a hot part cool better than shown. With **A fixed number**, holes of up to 2 mm are left out, which [Mesh Settings](#meshSettingsButton) can change. The heat of motors is left out, and so are devices in an assembly. Simulate a time that is typical for the device, because the study uses the average power and shows the temperatures after they have settled.

The ground, the voltages, the switches, the time and the programs are saved in the document. Anyone who gets the document also gets the programs, those in Python as readable text.

#### Wiring {#wiringButton icon=wiring}

Connects the electronic devices of an assembly with wires, so that they can be simulated together.

1. Save each device in a document of its own, and place them in an assembly with [Place](#placeButton).
2. Click **Wiring**, then **Add Wire**, and choose the two pins. **Connect Pin by Pin** joins two plugs with one wire for each pin number.
3. Choose the cross-section of the copper and enter the length. Spark Designer suggests a length from the distance between the plugs. If the wire runs in a [Harness](#harnessButton), choose it under **Runs in**, and the length and the cross-section come from there.
4. Click **OK**, then **Simulate Circuit**.

**Save Wire List…** writes a table (`.csv`) for making the wires: the two ends of each one, its copper and its length, and how much wire of each size is needed.

The text below the wires names likely mistakes, such as a device without a ground wire. **Remove** takes out the selected wire.

**Simulate Circuit** then simulates all devices as one circuit. Each connection and component has the name of its device, such as `Display:1/VCC` and `R4 (Display:1)`. Every device keeps its own ground, so the voltage that is lost in the ground wires counts too. The voltages and programs come from the documents of the devices. A voltage that a wire brings from another device isn't applied a second time.

**Components** shows the voltage lost in each wire and its current. A wire that is too thin for its current is red. The limits are for a single wire in free air at 30 °C (DIN VDE 0298-4, and DIN VDE 0891-1 below 0.5 mm²). A wire in a bundle can carry less: about 75 % of it with 5 loaded wires and half with 14. The plugs themselves are taken as perfect.

Wires are saved in the assembly. They connect the devices that are placed in it directly, not those inside a placed assembly or made by a pattern.

## Aircraft tab {#aircraft}

This tab is for drones and airplanes. You make one from your own dimensions or start from a ready design, change its weights, motor, propeller and battery, see how well it flies, and watch it fly in the 3D view.

Click **Aircraft** in the [Environments tab](#environments) to open it.

The results come from calculations, not from measurements. Check a real aircraft yourself before you build or fly it.

#### New Drone {#newDroneButton icon=aircraft-new-drone}

Makes a drone from your own dimensions, with motors that can lift it.

1. Enter the number of motors, the distance from a motor to the one across, the propeller and the battery.
2. **Load** is what the drone carries, such as a camera. **Thrust / weight** is how strong it is at full throttle: 2 to 3 for calm flight and filming, 5 or more for racing.
3. Read the line below, which shows the weight, the time it hovers and the motor that fits. It changes with every number. **Kv** is how many turns per minute a motor makes for each volt.
4. Click **OK**.

The propeller has three numbers, as in shops: its diameter, its pitch and its blades. The line below them shows its name in inches, such as 7×3.5×3. The **pitch** is how far it would move in one turn without slip. More pitch is for fast flight, less pitch lifts more with the same power. Spark Designer estimates the thrust from these numbers. Most propellers with two blades give up to 15% more or less, and those with more blades can differ further.

**Battery type** is LiPo, Li-ion, LiFe (also called LiFePO4) or NiMH. A Li-ion battery is much lighter for the same energy, but its voltage drops more under a strong load.

Spark Designer works out the frame, the motors and all weights. The new document has the unit of the one before, and its bodies are named. The weights are estimates. Enter the values of the parts that you buy in **Aircraft Data**.

**Change the dimensions later:** click **New Drone** again while the drone is open. The panel then starts with its numbers. OK makes a new document, so changes to the 3D model and to the aircraft data are not in it.

#### New Airplane {#newAirplaneButton icon=aircraft-new-airplane}

Makes an airplane from your own dimensions, with a tail, motor and balance that fit.

1. Enter the wing, the length and width of the body, the propeller and the battery. The wing depth is measured from its front edge to its rear edge.
2. **NACA airfoil** is the cross section of the wing, as four digits: `2412` is good for most airplanes, `4412` for slow ones and gliders, and `0012` flies equally well upside down.
3. Read the line below, which shows the weight, the usual speed and the motor that fits.
4. Click **OK**.

Spark Designer works out the size of the tail and fin, and puts the battery where the airplane is in balance. When the tail is too heavy for that, it adds a weight in the nose. The weights are estimates, as for a drone, and the dimensions are changed later in the same way.

![A drone and the New Drone panel, with fields for the motors, size, propeller and battery. The line below them shows its weight and how long it hovers.](images/new-drone.png)

#### Open Design {#openAircraftButton icon=aircraft-open}

Starts a new document from a ready drone or airplane.

Choose a design to read what it is, who made it and which license it has, then click **Open**. There are three drones with open designs from other people, a trainer airplane and a motor glider. If you share a changed version of a design by someone else, keep its license and the name of its author, and say what you changed.

The parts are ordinary bodies, so every modeling command works on them. A change to the 3D model does not change the flight: enter new weights in **Aircraft Data**.

#### Aircraft Data {#aircraftDataButton icon=aircraft-data}

Changes the weights, battery, motors and propeller that the flight is calculated with.

- **Weights** lists each part with its weight and the place of its middle, measured forward, left and up from the origin of the design. Below the list are the whole weight and the center of gravity.
- **From the library** fills in a battery, motor or propeller from the hobby parts of the [Content Center](#fastenerButton), with its weight. The weight of a motor changes once its propeller is from the library too, because Weights lists both together. Below the choice is what its maker does not publish. Cells without a plug, such as those of Molicel, become a pack with the number of cells that is set. When you type another value, the choice goes back to **Own values**.
- **Kv** is how many turns per minute a motor makes for each volt. It is in the data sheet of the motor, with its resistance and highest current.
- **Type** of the battery fills in the usual voltage of a cell, resistance and usable part. Change them if you know better values.
- **Usable part** is how much of the battery a flight may use. Emptying it further harms the battery.
- **Camera and electronics** is the power that everything except the motors takes from the battery. It shortens the flight, most of all that of an airplane that needs little power.
- **Diameter**, **Pitch** and **Blades** are the numbers of the propeller. If you change one, Spark Designer estimates the thrust and power for the new shape. If the pitch is not known, the values of the old propeller stay.
- **Usual speed** is the speed of an airplane in calm level flight.

The data is saved in the document, and Undo takes a change back.

#### Analyze {#analyzeAircraftButton icon=aircraft-analyze}

Shows how long and how fast the aircraft flies, how much it can carry, and whether it is stable.

For an airplane, Spark Designer first calculates the air around the wings with flow5. This takes about a minute, and only happens again after a change that needs it. The body of the airplane is not part of that calculation.

- **Thrust compared with the weight** should be 2 or more for a drone.
- **Center of gravity ahead of the neutral point** says how stable an airplane is. Below 0% it turns over, and about 5 to 35% flies well.
- **Center of gravity behind the front of the mean wing chord** is the place to check by lifting the airplane with two fingers. The mean chord is the average depth of the wing.
- **Stall speed** is the slowest speed that carries the airplane without flaps. It is estimated from the airfoil, the size of the wing and the weight, for calm air and smooth wings. In a turn it is higher. Land and climb at least 20% faster.
- **Best glide** is how far the airplane glides for each meter of height that it loses.

The graph shows the flight time, power or throttle for other speeds or for extra weight. Choose above it what it shows, and point at it to read the values. Advice below the figures names what is wrong and what helps.

**Export CSV** saves the figures, the advice and the values of all graphs in a table for a spreadsheet.

![The analysis of a racing drone. The figures at the left say that it hovers for 12.6 minutes, and the graph shows how extra weight shortens the flight.](images/drone-analysis.png)

#### Fly {#flyAircraftButton icon=aircraft-fly}

Simulates a flight with JSBSim and plays it in the 3D view.

1. Choose the flight. Drones hover, climb, and fly a square or a circle. Airplanes fly straight without steering, in a circle, climb, or glide with the motor off.
2. Enter the height, size and speed, and the wind if you want some.
3. Click **OK**. The aircraft moves along its path, colored by speed, and thin lines show how high it is.

An autopilot steers, except in **Straight, without steering**. In the **Flight** panel you can pause, move the slider to any moment, play slower or faster, follow the aircraft or show the whole path, and choose what the graph shows. **End Flight** brings the model back to its place.

The propellers do not turn in the picture. The winged drone Peregrine only hovers and flies like a drone: its change to flying on its wings is not simulated.

![An airplane flies a circle in the 3D view. Its path is colored by speed, and the graph in the Flight panel below shows its height.](images/airplane-flight.png)

## CAM tab {#cam}

The **CAM** tab makes programs for machines that cut: 3-axis mills and routers, laser cutters and plasma tables. The programs are G-code for GRBL, LinuxCNC and Mach3.

Open it with [CAM](#openCamButton) in the Environments tab. The **CAM** panel lists the setups of the document. A setup is one job: a body or some flat parts, a machine, tools, and how to cut. Setups are saved with the document, and Undo takes back each change.

**Before the first cut:** Spark Designer checks every program, but it knows only the block, the tools and the machine that you entered. It cannot see clamps, a wrong zero point, or a tool that differs from the tool table. Run a new program above the material first, stay at the machine, and keep a hand near its emergency stop.

### The CAM panel {#cam-panel}

#### Edit {#camEdit icon=edit-feature}

Changes the selected line of the list: a setup, its machine, its tools or an operation. A double-click does the same.

Clear the check mark of an operation to leave it out.

#### Copy this setup {#camCopy icon=copy-object}

Adds a second setup with the same values, for example to try another tool.

The arrows beside it move an operation up or down. The machine runs them from top to bottom.

#### Delete {#camDelete icon=delete}

Deletes the selected operation or the whole setup. Undo brings it back.

### Mill a part {#cam-mill}

1. Select the body and click **Milling Setup**. Choose the side that the tool comes from, the size of the block and the zero point.
2. Click **Machine** and enter its controller, travel and speeds.
3. Click **Tool Table** and enter the end mills that you have.
4. A new setup starts with some operations. Double-click each one and set the tool, the feed and the spindle speed for your material. Add more with **Roughing**, **Waterline** and **Raster**.
5. Click **Simulate** and look at the result.
6. Click **Save Program**.

To mill the other side, add a setup for the opposite side and turn on **Go on with the block of the setup before**. Turn the block over around the X axis in the machine. The simulation then starts with what the first setup left.

### Cut flat parts from sheets {#cam-sheets}

1. Select the flat bodies and click **Cut Sheets**. Enter the quantity of each part and the size of the sheet.
2. Click **Machine** and enter its controller and travel.
3. Click **Cutting Values** and enter the width of the cut, the feed and the power for your material.
4. Click **Simulate** to see how the parts lie on the sheets.
5. Click **Save Program**, or **Save Sheets as DXF** in the simulation for another program.

Spark Designer turns the parts and lays them close together. Holes are cut before the outline around them, and the path is moved to the side by half the width of the cut, so that the parts keep their size.

### Setup

#### Milling Setup {#millSetupButton cam.mill icon=mill-setup}

Mills a body from one side with a router or a 3-axis mill.

- **The tool comes from** is the side of the body that faces up in the machine.
- **Block** is how much larger the raw material is than the part. The simulation starts with this block, so measure yours.
- **Depth** stops the tool at that depth below the top of the part. 0 mills the whole part.
- **Zero point** is the corner or middle of the block where X, Y and Z are 0. Set the machine to the same point. **Zero point in the machine** is its number, G54 to G59.

#### Cut Sheets {#cutSheetsButton cam.sheets icon=cut-sheets}

Lays flat parts on sheets and cuts them with a laser, a plasma torch or a router.

Each part must be flat, with the same thickness everywhere. Clear **May turn** for material with a grain, such as plywood. **Between the parts** has to be at least as wide as the cut. Spark Designer widens it when you choose a cutter that does not fit.

### Machine and tools

#### Machine {#camMachineButton cam.machine icon=cam-machine}

Sets the controller, the travel and the speeds of the machine for the selected setup.

- **Popular machine** fills in what the makers of popular hobby routers, small mills and lasers publish: controller, travel and speeds. A speed of 0 is one that the maker doesn't state. Compare the values with your own machine, because makers change them.
- **Controller** is what reads the program. For **Other**, Spark Designer writes only the commands that nearly all controllers know.
- **Travel** is how far each axis can move. With it, the check finds programs that are too large for the machine.
- **Changes tools within a program** is for machines with M6. Without it, each tool gets a file of its own, and you change the tool between them.
- **Number after S for full power** is for lasers. In GRBL it is the setting `$30`, usually 1000.

When the machine can't reach the speeds of the setup, Spark Designer lowers them. A slower spindle also gets a slower feed. Small machines bend easily, so start with a small **Down for each level**.

These machines are not in the list, because their controllers need other commands or have not been checked: Onefinity, xTool, Tormach and Langmuir. For a plasma table with its own software, choose **Save Sheets as DXF** in the simulation and open that file there.

The next setup starts with the machine that you used last.

#### Tool Table {#toolTableButton cam.tools icon=tool-table}

Lists the end mills of the selected milling setup: flat, ball and bull nose.

**Out of the holder** is how far the tool sticks out, and **Holder diameter** how thick the holder is. The check uses both to find a holder that would touch the part.

**Remember** keeps the tools on this computer, and **From My Tools** takes them into another setup. A setup keeps its own copy, so later changes don't reach it.

### Operations

#### Roughing {#roughingButton cam.roughing icon=mill-roughing}

Removes most of the material, level by level, with a flat end mill.

**Material to leave on the part** stays for the operations after it. A smaller **Down for each level** is gentler to the tool and takes longer.

#### Waterline {#waterlineButton cam.waterline icon=mill-waterline}

Goes around the part at each height. This gives steep walls a clean surface.

**Only walls steeper than** leaves flatter faces to **Raster**.

#### Raster {#rasterButton cam.raster icon=mill-raster}

Goes over the part in lines side by side, for flat and slightly curved faces.

A ball end mill and a small distance between the lines give a smooth surface.

#### Cutting Values {#cuttingButton cam.cutting icon=cutting-values}

Sets how the laser, the torch or the router cuts the sheets of the selected setup.

- **Width of the cut** (kerf) is the material that the beam removes. Cut a small square, measure it, and enter the difference between the drawn and the measured size.
- **Lead-in** starts the cut beside the part, so that the first hole of the beam doesn't mark the edge.
- **Tabs** are for routers: small bridges hold each part until you cut them by hand.

### Program

#### Simulate {#camSimulateButton cam.simulate icon=simulate-program}

Reads the finished program back, cuts a virtual block with it, and lists the faults that it finds.

The simulation doesn't use the planned paths. It reads the lines of the program, as the machine does. Play it, or move the slider to any moment. **Show the way of the tool** draws where it cuts, with thick lines for what is done. For a milling program, only the way close to the tool is drawn, so that you still see the block.

The check looks for cuts into the part, rapid moves through material, a holder that touches the block, levels deeper than the cutting edges, and moves beyond the travel of the machine. Click a fault to see where it happens. A program with a fault that would do damage can't be saved. A tool that sticks out too little stays higher, so that its holder doesn't touch the block. A note then says that some material stays.

The time is an estimate. It leaves out tool changes, and how the machine speeds up and slows down.

#### Save Program {#saveProgramButton cam.save icon=save-program}

Checks the program and saves it as G-code for the machine.

One program becomes one file. For several, choose a folder: each sheet, and each tool when the machine doesn't change tools itself, gets a file of its own.

### What CAM cannot do {#cam-limits}

- Drill with drilling cycles, or cut threads.
- Move more than three axes at once, or turn on a lathe.
- Measure the part in the machine, or send the program to it. Use the program of your controller for that.
- Work out feeds and speeds for a material. Ask the maker of the tool.

## Motion tab {#motion}

The **Motion** tab lets the parts of an assembly move under gravity, motors, springs and forces, and shows how fast they get and what the joints and motors have to carry. Use it to find the torque of a motor, the load on a pin, or how long a lid takes to fall.

Open it with [Motion](#openMotionButton) in the Environments tab. The **Motion** panel lists the studies of the document. They are saved with it, and Undo takes back each change. The assembly itself stays where it is, unless you choose [Keep Position](#motionKeepButton).

To only try how an assembly moves, without numbers, use [Free Mode](#freeModeButton).

### Make a motion study {#motion-first}

1. Connect the parts with [joints](#jointButton) on the Assemble tab, and ground the one that stands still.
2. Click **New Study** and enter how long the motion takes.
3. Add a **Motor**, a **Spring** or a **Force**, or let gravity do the work.
4. Click **Run**. The parts move, and the panel says what the motion comes to, for example which joint carries the most.
5. Click **Output Grapher** to see the values over time.

The check marks in the panel show what is done and what comes next.

### The Motion panel {#motion-panel}

Each study has two folders: **Joints** and **Motors and Loads**. Clear a check mark to leave a motor or a load out. A joint without a check mark only says where the parts are at the beginning. Spark Designer clears it by itself for angles and for joints that are held at a value.

#### Edit {#motionEdit icon=edit-feature}

Changes the selected study, motor or load. A double-click does the same.

#### Copy this study {#motionCopy icon=copy-object}

Adds a second study with the same values, for example to try another motor.

#### Delete {#motionDelete icon=delete}

Deletes the selected motor, load or study. Undo brings it back.

#### Back to the beginning {#motionToStart icon=drive-start}

Ends the playback and puts the parts back where the study begins.

#### Play or pause {#motionPlay icon=play}

Shows the solved motion in the view. The list beside it makes it slower, and the slider goes to any moment.

#### Play again and again {#motionRepeat icon=play-repeat}

Starts the motion again when it has come to its end.

### Study

#### New Study {#motionStudyButton motion.study icon=motion-study}

Adds a motion study to the assembly.

- **Things fall** is where gravity pulls. Clear **Gravity** for a machine where weight does not matter.
- **Parts stop each other** makes parts bump into each other. This takes longer to work out. Parts that a joint connects still pass through each other, and so do parts that overlap at the beginning.
- **Floor** catches what falls.

#### Study Settings {#motionSettingsButton motion.settings icon=motion-settings}

Changes the duration, gravity, floor and collisions of the selected study.

### Motors and Loads

#### Motor {#motionMotorButton motion.motor icon=motion-motor}

Turns or slides a joint.

- **Speed** keeps the joint at that speed. The motor starts gently, within about 0.05 seconds.
- **Torque or force** pushes with the same strength all the time.
- **Position** brings the joint to an angle or a distance and holds it there.

**Strongest** limits what the motor can do. Enter the torque of your real motor there to see whether it is strong enough.

#### Spring {#motionSpringButton motion.spring icon=motion-spring}

Pulls two parts together or pushes them apart.

Pick a face, an edge or a corner on each part, or let one end hold on to a fixed point. **Damping** makes the swinging die away. With a stiffness of 0 and some damping, it is a damper.

#### Force {#motionForceButton motion.force icon=motion-force}

Pushes on a face or an edge.

**Turns with the part** keeps the direction the same as seen from the part, like a rocket motor. Without it, the force keeps pointing the same way.

### Simulation Player

#### Run {#motionRunButton motion.run icon=motion-run}

Works out the motion of the selected study and plays it.

Below the answer are the buttons of the player: go to the beginning, play or pause, repeat, and how fast it plays. Drag the slider to any moment. A result is kept until the document changes.

#### Keep Position {#motionKeepButton motion.keep icon=motion-keep}

Leaves the parts where the player shows them now. Undo puts them back.

Relationships that hold the parts at a certain place, such as an angle, bring them back with the next change of the assembly.

#### Save Video {#motionVideoButton motion.video icon=motion-video}

Saves the motion as a video (AVI), or as numbered pictures.

### Results

#### Output Grapher {#motionGraphButton motion.graph icon=motion-graph}

Draws the values over time: heights, speeds and accelerations of the parts, the loads in the joints, and what the motors and springs do.

Set the check marks of the curves that you want to see. Click in the graph to move the parts to that moment.

#### Save Table {#motionTableButton motion.table icon=motion-table}

Saves all values over time as a table for a spreadsheet.

### What motion studies cannot do {#motion-limits}

- Joints have no friction of their own. Real machines need a little more torque.
- Parts are stiff. To see how they bend, enter the load of a joint in a [stress study](#simulate).
- When two hinges hold the same part, only their loads together are certain. How they share them depends on how stiff the parts are.
- The load on the teeth of gears is not in the loads of the joints.
- The mass comes from the material of each part, so give every part its material first.

## Building tab {#building}

The **Building** tab plans a building with levels, walls, doors, windows, floors, roofs, rooms, columns, footings, beams, stairs, ducts and pipes. It exchanges buildings with other programs as IFC.

Open it with [Building](#openBuildingTabButton) in the Environments tab. The **Building** panel lists the levels with their parts. A document holds one building. It is saved with the document, and Undo takes back each change.

The building is drawn beside the bodies of the model but is not made of bodies, so commands such as Fillet or Combine do not work on it.

1. Click **New Building**. Start with empty levels, or with an example.
2. Click **Plan View** and draw the walls, then put doors and windows into them.
3. Add floors, columns, stairs and ducts.
4. Click **Collisions** and **Check**.
5. Click **Save Building As** for the drawings as PDF or for IFC.

### The Building panel {#building-panel}

Click a part in the list or in the 3D view to select it. Ctrl+click adds another part or takes it out again. Drag a window in the view to select all parts in it. Clear the check mark of a level to hide it.

#### Edit {#buildingEdit icon=edit-feature}

Changes the selected parts or the selected level. A double-click does the same.

#### Copy {#buildingCopy icon=copy-object}

Copies the selected parts.

#### Delete {#buildingDelete icon=delete}

Deletes the selected parts, with the doors and windows in them. A level must be empty first.

### Start, open and save {#building-files}

#### New Building {#newBuildingButton bim.new icon=building}

Starts a building with as many levels as you want, or with an example. A building that is there already is replaced. Undo brings it back.

#### Open Building {#openBuildingButton bim.open icon=open-building}

Reads an IFC file (IFC2x3, IFC4 or IFC4.3), or the walls of a floor plan in a DXF or DWG file. Spark Designer says what it could not read.

**File > Open** opens an IFC file in a document of its own.

DWG plans can be read on Windows and Linux. On Android, save the plan as DXF first, in the program that made it.

#### Save Building As {#saveBuildingButton bim.save icon=save-building}

Saves the building for other programs: IFC, all sheets as PDF, a floor plan as DXF, an exact 3D model as STEP, or a 3D model of triangles.

**Rooms for energy programs (gbXML)** saves the rooms with their walls, windows and U-values. Programs such as OpenStudio calculate the energy of a whole year with it.

The document itself is saved with [Save](#saveButton) as always.

#### Level {#levelButton bim.level icon=building-level}

Adds a level at a height. Parts stand on their level.

### Draw in the view {#building-drawing}

**By clicking in the view** is the first choice under **Where** in the panels for walls, doors, windows, floors, columns, beams and ducts. The parts appear while you click. OK keeps them all as one step for Undo.

- Clicks land on the level that the panel names. They snap to ends, corners, crossings and middles of what is there, and to lines straight on, at 45 degrees, or in line with another end. Other places are rounded, the finer the closer you zoom in.
- **Next length** gives the next line an exact length. The click only says the direction.
- Backspace takes back the last click. Esc ends a line, and pressed again it closes the panel. On a tablet, two quick taps end a line.

To change a part, select it and drag it. The marked ends of a wall, a beam, a duct or a pipe can be dragged too. Walls that were joined stay joined. A door or a window goes along its wall.

### Parts {#building-parts}

#### Wall {#buildingWallButton bim.wall icon=building-wall}

Adds walls from click to click, a wall between two typed points, or a wall along each line of a sketch.

**Up to** ends the wall at a level instead of at a height of its own, for example 250 mm below it. When the level moves, the wall follows.

Walls that meet are joined, at any angle. A wall that ends at the side of another one stops there.

#### Door or Window {#openingButton bim.opening icon=building-opening}

Cuts an opening into a wall and puts a door or a window into it, where you click or at a typed distance **from the start of the wall**.

Every straight wall takes doors and windows, also a slanted one. They move with their wall.

#### Floor, Roof or Room {#floorButton bim.floor icon=building-floor}

Adds a floor, a flat roof, a ceiling or a room: a rectangle, an outline with any number of corners, or the outline of a sketch.

A rectangle goes between two corners. A closed outline inside another one becomes a hole. Rooms are not solid. They are used for the list of rooms and for checks.

**Room between walls** needs only one click inside the room. It finds the walls around that place and follows them when they move. [Check](#checkBuildingButton) lists rooms whose walls leave a gap.

A **ceiling** hangs at a height above the floor of its level.

#### Sloped Roof {#slopedRoofButton bim.roof icon=building-roof}

Adds a roof over the outer edge of the walls on a level, over the outline of a sketch, or over corners that you click.

The outline can have any number of corners.

- **Hip roof** slopes on all sides. **Gable roof** leaves the short ends upright. **Shed roof** rises from its longest side.
- **Overhang** is how far the roof reaches past the outline.
- **The walls go up to the roof** lets the walls below end at the underside of the roof, also under a gable. A single wall can be tied to a roof, or freed again, with **Up to** in [Edit Part](#editBuildingPartButton).

#### Columns {#columnButton bim.column icon=building-column}

Adds one column or a grid of them, or footings.

#### Beam {#buildingBeamButton bim.beam icon=building-beam}

Adds a beam between two points.

#### Stair {#stairButton bim.stair icon=building-stair}

Adds a stair from one level to another: straight, with a quarter turn, or with a half turn.

Stairs that turn have a landing. In the view, the first click is the middle of the first step, and the second one says which way the stair goes. The number of steps follows the height, and you can change it.

**Railings on both sides** adds railings that follow the stair when it changes.

#### Ramp {#rampButton bim.ramp icon=building-ramp}

Adds a ramp along a line, with its width and its rise. [Check](#checkBuildingButton) lists ramps that are too steep.

#### Railing {#railingButton bim.railing icon=building-railing}

Adds a railing along a line, or on both sides of a stair. You choose its height, the distance of the posts, and the distance of the bars.

#### Glass Wall {#glassWallButton bim.glasswall icon=building-glass-wall}

Adds a wall of glass panes in frames. You give the largest size of a pane, and the wall is divided evenly. Rooms end at glass walls as at other walls.

#### Duct or Pipe {#ductButton bim.duct icon=building-duct}

Adds a duct or a pipe between two points at a height above the level.

Click several points for a run with corners. **Falls by** lowers it on its way, for example by 1 % for a waste pipe. Ducts can be **Round**, and pipes always are.

Where ducts or pipes meet, Spark Designer adds the bends, the branches and the reducers, and lists them with their weight. When you drag one of them, the ones that are joined to it get longer or shorter and keep their direction, and the devices at them go along.

#### Place Part {#placedPartButton bim.part icon=building-place-part}

Puts a part from a Spark Designer file or a STEP file into the building, for example a railing or a special column that you designed.

Choose what kind of building part it is, click its places, and turn it by an angle. The building keeps the shape. When you change the file later, place the part again.

#### Types {#buildingTypesButton bim.types icon=building-types}

Adds a type or changes one. All parts of a type change with it, also in the lists.

The panels for walls, floors, roofs, doors, windows, columns, beams and ducts offer the types under **Type**.

- Walls, floors and roofs have **layers**, each with a material and a thickness. For a wall, the first layer is on its left, seen from its start. For a floor or a roof, it is on top. The panel shows the thickness and the thermal resistance of all layers together.
- The material fields find the names of the [materials library](#materialsButton) while you type. The weight and the thermal resistance come from there.
- Other parts have a width and a height.
- Windows, doors and glass walls also have a **U-value**, and glass says how much heat and light of the sun comes through. [Energy](#energyButton) uses these values.

Parts added by size get a plain type by themselves, such as "200 mm, Masonry". A part whose size or material you change with **Edit Part** gets the plain type for it, and the other parts of its old type stay as they are.

### Change parts {#building-change}

#### Edit Part {#editBuildingPartButton bim.edit icon=edit-feature}

Changes the type, the place, the size, the name and the material of the selected part.

For a wall, a beam or a duct, these are its two ends. For a door or a window, it is the place in the wall. A room has its temperature in winter. A door also has the side of its hinges and the side that it opens to, as plans show it. Start, end, left and right are seen along the wall from its start.

When several parts are selected, it changes what they have in common: type, material, phase, and the thickness and height of walls.

#### Move or Turn {#moveBuildingPartButton bim.move icon=building-move}

Moves the selected parts by typed distances or by the way between two clicks, or turns them around their middle.

**Keep joined walls joined** stretches the walls that end at a moved one.

#### Copy Part {#copyBuildingPartButton bim.copy icon=copy-object}

Copies the selected parts to another place or to another level. **Copies** and **Rows** make several at once, each at the same distance from the one before.

#### Delete Part {#deleteBuildingPartButton bim.delete icon=delete}

Deletes the selected parts or the selected level.

#### Plan View {#buildingPlanButton bim.plan icon=building-plan}

Shows the level of the selected part, or the selected level, straight from above and cut open 1.2 m above its floor.

Click it again to go back to the view from before.

#### Show {#showBuildingButton bim.show icon=building-show}

Chooses which levels, trades and phase are in the picture, and whether collisions are red.

**Phase** shows a conversion as it was, with what is torn down, or when it is finished. [Edit Part](#editBuildingPartButton) says for each part whether it is there already, new, or torn down. Walls close where a door or a window is not there in that phase. The views of a [drawing](#buildingDrawingButton) have the same choice, and lines of parts that are torn down are dashed.

### Structure {#building-structure}

[Columns](#columnButton) and [Beam](#buildingBeamButton) offer the rolled steel sections of the Content Center, such as IPE 200, HEB 300 or W12x26. Choose **Section** and **Size**, and turn the section with **Turned by**. [Edit Part](#editBuildingPartButton) changes it later.

#### Frame Check {#frameCheckButton bim.frame icon=building-frame}

Calculates the forces, the bending and the use of all beams and columns as one frame.

Type the load on the floors and the wind, and say whether the feet of the columns and the ends of the beams can turn. Spark Designer adds the weight of the beams, the columns and the floors, and gives each floor to the beams below it.

- **Use** compares each part of steel or wood with what it can carry, with buckling. More than 100 % is red. For concrete, it says about how much steel the bending needs.
- **Sag** is how far a beam bends down, beside a usual limit. For a column, it is how far its top moves to the side.
- The second table has the forces on the foundations.

Click a line to select its part. The result is a first estimate and does not replace a structural engineer.

#### Reinforcement {#reinforcementButton bim.reinforcement icon=building-reinforcement}

Puts steel bars into the selected beams, columns, floors and footings.

Beams and columns get bars along them with stirrups around, floors and footings get a mat of bars. Beams and columns need a rectangular section. The bars follow the part when it moves or changes, and the [list](#schedulesButton) of reinforcement counts them.

#### Steel Joint {#steelJointButton bim.joint icon=building-joint}

Adds a plate with bolts to the ends of the selected beam, or to the foot of the selected column.

The beam is cut so that its plate lies on the column, the beam or the wall that it runs into. The panel says what the bolts carry. The plate, its weld and the other part are not checked.

### Services {#building-services}

#### Equipment {#equipmentButton bim.equipment icon=building-equipment}

Adds air outlets, radiators, washbasins, sockets, lights and other devices, and what feeds them.

Choose the kind and click the places. Each kind has a usual height, flow and power, which you can change here or with [Edit Part](#editBuildingPartButton). **Connect to the nearest duct or pipe** leads a new run from the device straight up or down and then square to it.

Air needs an air handling unit or a fan, heating needs a boiler or a heat pump, water needs a water meter or a water heater, and electricity needs a distribution board. The end of a duct or a pipe is connected when it touches the device.

#### Sizes {#runSizesButton bim.sizes icon=building-sizes}

Finds the sizes of ducts and pipes from what flows through them to the devices.

Spark Designer adds up the devices behind each duct and pipe and takes the next standard size that keeps the speed and the friction below your limits. For drinking water, it counts how much flows at a time in a home, after DIN 1988-300. Rectangular ducts keep their height and get wider. The note says how much pressure is lost on the way to the least favorable device.

**OK** gives the ducts and pipes the new sizes. Runs that form a ring and waste pipes cannot be calculated.

#### Circuits {#circuitsButton bim.circuits icon=building-circuits}

Puts sockets, lights and machines on circuits, with the breaker and the cable for each one.

Every device goes to the nearest distribution board of its level. Machines from 2,000 W get a circuit of their own. The cable is chosen for its breaker and so that the voltage does not drop too much on the way. Click a line to select the devices of a circuit.

The result is a first plan for mains with 230 and 400 V or with 120 and 240 V. An electrician has to check it.

### Site {#building-site}

#### Terrain {#terrainButton bim.terrain icon=building-terrain}

Shows the ground around the building. It is dug out by itself where floors and walls lie in it.

- **Around the building, with four heights** makes a sloping piece of ground. Type the height at each corner.
- **Measured points** takes one point in each line: X, Y and the height in meters. **Read Points** reads them from a CSV or text file of a survey. When a survey counts from far away, Spark Designer fills in the zero of the building, which you can correct. From large surveys, it uses up to 600 points that are spread evenly.

Schedules say how much earth is dug out. In a drawing, check **Ground and property line** in a view of the building to show the ground. There is one terrain in a building, and Terrain changes it again.

#### Property Line {#propertyLineButton bim.propertyline icon=building-property-line}

Draws the border of the property and says how far the building must stay away from it.

Click the corners, take the outline of a sketch, or type X and Y of each corner. The panel shows the area. **Walls keep away by** is the distance that your building rules ask for. [Check](#checkBuildingButton) lists walls and columns that are closer or outside.

#### Location {#locationButton bim.location icon=building-location}

Says where the building stands on the earth, so that the sun shines from the right side.

Take **Latitude** and **Longitude** from a map. South and west are negative. **True north** is the angle from the top of the plan clockwise to north. IFC files keep the location. The [Render tab](#building-pictures) shows the building in the light of any day and hour there.

### Results {#building-results}

#### Collisions {#collisionsButton bim.collisions icon=building-collisions}

Lists parts that run into each other or are closer than your rules allow, also those of [linked buildings](#linkedBuildingsButton).

- **Lead It Below** lowers the selected duct or pipe until it is free.
- **Accept** takes a collision off the list that is all right, with a note that says why. It comes back when it gets worse.
- **Make Issue** turns the selected one into an [issue](#buildingIssuesButton).
- **Rules** says which parts must not meet, and how much room must be between them. A rule is about two trades, two kinds of parts, or every part. At first there is one rule: parts of different trades must not run into each other.

#### Linked Buildings {#linkedBuildingsButton bim.links icon=building-links}

Shows the buildings of other files beside yours, such as the plan of the structural engineer.

**Add File** takes IFC files, Spark Designer files with a building, and DXF or DWG plans. Move and turn a linked building until it fits. It appears in the 3D view and in the list of collisions, but not in drawings and lists. Only its own file can change it.

Spark Designer reads the files when you open the document. **Read Again** takes over newer versions. Keep the files in the folder of the document or below it, so that they are found when you move the folder.

#### Design Options {#designOptionsButton bim.options icon=building-options}

Keeps different solutions for one place in the building, such as two plans of a kitchen.

1. Type the place and a name, and choose **Add Option**. Do this for each solution.
2. Select parts in the view and choose **Put Selected Parts In**. Doors and windows go with their walls.
3. **Show** switches to the selected option.

Parts that are in no option are always there. Lists, checks and saved files count the options that are shown. Drawings use the main ones.

#### Work Together {#workTogetherButton bim.team icon=building-team}

Several people change one building at the same time. It is shared through [Spark Vault](#pdm).

1. One person chooses **Share this building** and a name. The building becomes an IFC file in the vault.
2. The others open a new document, choose **Join a building in the vault** and select it.
3. Everyone works in a copy of their own. **Synchronize** brings the changes of the others and gives them yours.

Changes of different parts never get in each other's way, and neither do different values of one part, such as its place and its material. When two people have changed the same value, Spark Designer asks whose counts. Undo takes back what Synchronize did in your copy, but not in the vault.

**Take** reserves a level or a work area for you. Others cannot change its parts until you choose **Give Back**. What they changed there before still arrives. For a work area, type a name such as Facade, choose **Add Work Area** and put selected parts in.

**Stop Sharing Here** makes the building in this document an ordinary one again. Give back what you have taken first.

Don't check the IFC file out by hand, because nobody can synchronize during that time. You can move or rename it in the vault. Issues, linked buildings, rules for collisions and drawings stay in the document of each person.

#### Compare {#compareBuildingButton bim.compare icon=building-compare}

Compares the building with an older version in an IFC or Spark Designer file, and shows what is different.

Added parts are green, changed ones orange, and removed ones red. The list says what changed, such as the place, the shape or the material. Click a row to select its part.

Only parts that come from the same building can be compared, because Spark Designer finds them by their IDs.

#### Issues {#buildingIssuesButton bim.issues icon=building-issues}

Lists what has to be changed or decided in the building, and exchanges it with other programs as BCF files.

**New for Selected Parts** writes an issue about the selected parts and keeps the view and a picture of it. Click an issue to select its parts and to see them as its author did.

- **Edit or Comment** changes the title, the status or who is responsible, and adds a comment.
- **Save BCF** writes all issues for other programs such as Revit, Archicad and Solibri. **Open BCF** takes over the issues and comments of others.

The issues are saved in the document. Your name only stands in them when you type it.

#### Requirements {#requirementsButton bim.requirements icon=building-requirements}

Checks the building with an IDS file and lists the parts that do not fit.

Customers and authorities use such files to say what they want to know about the parts, such as the fire rating of each wall.

Click a requirement to select the parts that do not fit, or open it to see why. **Make Issue** keeps them as an [issue](#buildingIssuesButton). Spark Designer says so when it cannot check a requirement, for example one about classifications.

#### Schedules {#schedulesButton bim.schedules icon=building-schedules}

Lists the parts by material, the doors and windows, the rooms, the materials or the types, with volumes, areas and weights.

The list of materials also has the carbon footprint. In the list of materials, each layer counts for its own material.

**Steel parts** and **Reinforcement** list equal parts together, with their length and weight. The **Cutting plan** says how to saw them from bars of the length that you can buy, with little left over. **Ducts and pipes**, **Equipment** and **Circuits** list the services.

Double-click a name, a mark, a material, a size or a cost to change it. The change goes into the building, and Undo takes it back. Click a row to select its parts. **Save for Excel** writes the list as an Excel or a CSV file.

#### Building Drawing {#buildingDrawingButton bim.drawing icon=building-drawing}

Makes a [drawing](#drawings) of the building: a plan of each level with its dimensions, the four sides and two sections.

Ceiling plans are a choice too. Pick the paper and the scale, or leave the scale to Spark Designer.

Save the building first. The drawing opens in a tab of its own and is saved in the file of the building. To open it again later, use [File Contents](#fileContentsAction). Its views and dimensions follow the building.

- Double-click a view to change its level, its cut, its scale and what it shows.
- [Building](#buildingViewButton) in the Drawing tab adds more views.
- Add dimensions, texts, tables and symbols as in any other drawing, and double-click the title block to fill it in.

#### Check {#checkBuildingButton bim.check icon=building-check}

Lists faults in the model, such as doors without a wall, and doors and stairs that are too small.

The sizes are compared with a few rules from the United States (ADA and IBC). Other countries have other rules.

#### Stress {#buildingStressButton bim.stress icon=building-stress}

Calculates stress and bending of the floors, columns, beams and footings with CalculiX.

The loads are their own weight, a load on the floors and a push from the side. All parts count as one block of material. The result is a first estimate.

#### Energy {#energyButton bim.energy icon=building-energy}

Shows how much heat each room needs, how much daylight it gets, and how much the sun heats it. The building needs rooms.

- **Heat loss** says how many watts keep a room warm on the coldest day, and through which parts they get lost. Rooms can have a temperature of their own in [Edit Part](#editBuildingPartButton). Radiators that are too small for their room are red.
- **Daylight** says how much of the light outside arrives in the room under a cloudy sky.
- **Heat of the sun** shows the hottest hour of a clear day. It needs the [Location](#locationButton).

The materials and layers come from [Types](#buildingTypesButton). The note under the table lists every value that Spark Designer had to assume. The results are first estimates and no proof for an energy certificate.

### The building in other programs {#building-programs}

Spark Build is a program of its own for buildings. It shares the Building tab with {designer}, and both keep buildings in the same files, so you can go on in either of them. {instructor} makes work instructions, for example for the order in which a building goes up.

#### Open in another program {#openInOtherButton bim.open_other icon=building}

Saves the document and opens it in Spark Build, or from Spark Build in {designer}.

Close it in one of them before you change it in the other. Both programs warn when a file was changed on the disk.

#### Open in {instructor} {#openBuildingInInstructorButton bim.open_instructor icon=presentation}

Saves the building as a STEP file beside the document and opens that file in {instructor}, for work instructions.

After a change of the building, click it again. It asks before it replaces the file.

**If a program is not found,** install it, or choose its place on the **View** tab of the program Spark Vault.

### What the Building tab cannot do {#building-limits}

- Replace an architect, a structural engineer or a building permit. All checks and calculations are first estimates.
- Round walls, round stairs and dormers.
- Read every shape of an IFC file. Shapes that are turned or swept along a curve are left out, and Spark Designer lists them.
- Make bodies from the building. Save it as STEP and import that instead.

## Drawing tab {#drawings}

This tab shows a sheet of paper in place of the 3D view. The views on it are made from the model and change with it. Any other tab brings the model back.

While the sheet is shown, the tab is called **Place Views**, and **Annotate** beside it has the dimensions, texts, symbols, tables and balloons.

![A sheet with three views and an isometric view of the plate, and a title block in the lower right corner.](images/drawing-sheet.png)

A drawing is a file of its own, which can show several parts and assemblies. [New Drawing](#newDrawingAction) starts one and asks for the paper. A small drawing can also stay inside the document of its part: open it with [Drawing](#openDrawingButton) in the [Environments tab](#environments).

Then make the drawing:

1. Click **Base View**. Drag the view to its place, and click beside it for each other view you want. Then click **OK**.
2. Add more views with **Projected View**, **Section** or **Detail**.
3. Add sizes with **Dimension**, and notes with **Text**.
4. Double-click the title block to fill it in.
5. Click **Export PDF**.

On the sheet:

- Drag a view, a dimension or a text to move it. Projected views stay in line with the view they come from. To let one leave that line, right-click it and choose **Break Alignment**.
- Double-click something to change it. Right-click it for more.
- **Delete** removes what is selected, together with the views made from it. **Esc** goes one step back.
- The wheel zooms, the middle button moves the sheet, and a double click with the middle button fits it.
- Undo and Redo work on the drawing while the sheet is shown.
- A right click on a view offers the views that can be made from it, and what it shows: **Hidden Lines**, **Thread Lines**, center lines and more.
- Views show the threads of holes, shafts and screws in the way of the standard, but not in isometric views.
- A view of a large model is a dashed box until it is finished. You can keep working meanwhile. **Cancel** in the bar above the sheet stops the work, and **Continue** takes it up again.

A dimension whose edge is no longer in the model turns purple and shows a question mark. Delete it and add it again.

The browser at the left lists the sheets with their views and tables, and a view stands below the one that it comes from. Click a view to select it, and double-click it to change it. Double-click a sheet to show it, or right-click it for **Edit Sheet** and **Delete Sheet**.

The paper on the screen is cream. It prints white.

On the tablet, tap **Drawing** in the menu. See [Make a drawing](#tablet-drawing).

#### Models of a drawing {#drawingBrowser icon=drawing}

A drawing with a file of its own keeps only the paths of its parts and assemblies. The browser lists them under **Models**.

- The drawing follows its models. A change in a part that is open in another tab shows at once, also before you save it.
- Right-click a model and choose **Open** to change it.
- A model that was moved or renamed is red. Right-click it and choose **Replace Model** to say where it is. This also puts another part into the drawing in its place.
- When you move a drawing to another folder, move its models with it.
- The dimensions use the unit that you chose when you started the drawing.

The ribbon of such a drawing only has the tabs for drawings.

#### Base View {#baseViewsButton icon=base-views}

Puts one view of a part or an assembly on the sheet. While the panel is open:

- Choose in **File** what to draw. The list has the models of the drawing and the documents that are open, and **Another File** takes one from a folder.

- Drag the view to where it belongs.
- Turn it with the small cube beside it: the four arrows show the next side, the round arrows turn it on the paper, and a click on the cube changes to the isometric view and back. **Orientation** in the panel does the same.
- Move the mouse beside the view to see what the model looks like from there, and click to add that view. To the left, right, top and bottom are straight views, and in the corners isometric ones. Drag them to adjust their distance. **Backspace** takes the last one back.

**OK**, **Enter** or the right mouse button puts all of them on the sheet, and **Esc** none. To change them later, double-click the base view: the same panel opens. A double click on one of the others changes only that one.

![The Base View panel over a cream sheet with the front, top, side and isometric views of the plate. A small cube marked FRONT is beside the base view.](images/base-view.png)

**Name of the view** is what the browser calls it. **Name on the sheet** writes the name above the view, with the scale when it is not the one in the title block.

**Automatic** takes the largest usual scale that leaves room for other views. When the views that you add would overlap or leave the sheet, it takes a smaller one for all of them. You can also type a scale, such as `1:4`.

**Shaded** colors the faces. Bodies are gray, or have the colors of [Part Colors](#partColorsButton) while that is on. **Dimensions** adds the sizes as [Automatic Dimensions](#autoDimensionButton) does. A shaded view keeps its colors in a PDF file, but a DXF file only gets the lines. **Annotations of the model** shows the sizes, notes and [weld symbols](#modelWeldButton) that were put on the model, each in the view that it faces.

With two or more bodies, **Parts** can draw them apart, as [Exploded View](#explodeButton) shows them. In a [presentation](#savePresentationButton), it offers the views of the presentation. Views made from this one show the parts the same way, and all of them follow when you move a part or change the spacing. Thin lines lead from where a part belongs to where it is drawn. Annotations of the model are not shown in such a view. To change a view that is on the sheet already, double-click it.

**Bodies** makes a sheet for one piece of a larger model, such as one leg of a frame. Choose **Only checked** and check what the view shows. The list names each body by the step that made it, unless you gave the body a name of its own. In a long list, type a part of the name into **Find by name** and click **Check All in the List**. Views, sections and details made from this view show the same bodies. Its parts list, balloons, dimensions and annotations leave out the rest, and the parts keep their numbers from the list of the whole model. A weld is shown when all bodies that it joins are. To change the choice later, double-click the base view.

To give each piece a sheet of its own, add a sheet with [New Sheet](#newSheetButton) and place a base view with other bodies there. **PDF** writes all sheets into one file, a page for each.

See it done step by step: [Drawing - views and dimensions of a shaft](#example-010), [Base View - front, side and 3D view of a frame](#example-025).

#### Automatic {#autoDrawingButton icon=auto-drawing}

Fills an empty sheet by itself. It picks the front view, adds the views that show something new, and writes the sizes.

A sheet that already has views stays as it is, and the drawing gets a new one. The panel shows the result before you accept it, and you choose what it adds:

- **Isometric view** and **Hidden lines**.
- **Dimensions**, as [Automatic Dimensions](#autoDimensionButton) makes them.
- **Notes at holes** with the size, the depth, the thread and how many there are.
- **Bodies**: all of them, or only the ones you check, as in [Base View](#baseViewsButton).
- **Parts list and balloons** for an assembly. An assembly only gets its overall dimensions, because its parts have drawings of their own.

A long round part lies level, as in a lathe. The scale is the largest usual one at which nothing overlaps, but at least half of the largest that fits, so a few texts can touch in a crowded drawing. Check the drawing before you give it to someone: the program does not know which sizes matter for the function of the part.

#### Projected View {#projectedViewButton icon=projected-view}

Makes a view of another side of the model, in line with an existing view.

1. Click the view to start from.
2. Move to the left, right, top or bottom for a straight view, or to a corner for an isometric one, and click.
3. Click again for more views, or press **Esc**.

The projection in **Sheet Setup** decides which side of the model a view shows.

#### Auxiliary View {#auxiliaryViewButton icon=auxiliary-view}

Looks squarely at a slanted face, so that its true size can be measured.

Click the straight edge that the face makes in the view. Then click where the new view goes.

#### Section {#drawingSectionButton icon=drawing-section}

Cuts the model along a line and shows the inside, with hatching on the cut faces.

1. Click the view to cut.
2. Click where the cutting line starts and where it ends. It snaps to the centers of holes and to a level or upright line.
3. Click where the section view goes. The side you choose sets the direction of the arrows.

The cutting line can have bends, so that one section goes through holes that are not in line. After the second click, keep clicking on the view. A click away from the view places the section. To place it close to the view, first right-click and choose **Continue**, or press Enter. **Esc** takes the last bend back.

For a half section, end the line in the middle of the part and add a last click at a right angle to it, outside the part. That half is cut, and the other half shows the outside.

Where the line runs on a slant, that part of the section is turned flat and shown in its true size, for example for the holes of a flange. To show it as seen from the front instead, right-click the view and clear **Slanted Parts Turned Flat**.

Standard screws, nuts, washers, pins and rivets are not cut. To choose which parts of an assembly stay whole, such as a shaft, double-click the section view and check them in the list.

#### Detail {#detailViewButton icon=detail-view}

Enlarges a round part of a view.

Click the middle of the part and then how large the circle is. Then click where the detail goes. Double-click the detail to change its scale.

For a frame with corners, right-click before the first click and choose **Rectangle**. The second click is then a corner. **Shape** in the panel of the detail changes it later.

#### Overlay View {#overlayViewButton icon=overlay-view}

Shows moving parts in another position too, in thin lines with dashes and dots. This tells how far an arm swings or a slide travels.

1. Click a base, projected or auxiliary view.
2. In **Position**, choose a joint of the assembly, an exploded view or a parameter.
3. Enter the angle, distance or value of the other position. The sheet shows it at once.

Use the command again to add more positions to the same view. The model itself stays as it is. To remove them, double-click the view and clear **Show the other positions of the parts**.

#### Draft View {#draftViewButton icon=draft-view}

Makes an empty view with its own scale, for something that has no model, such as a clip or a wiring sketch.

Choose the scale, then draw inside the dashed frame with [Line](#sheetLineButton), [Rectangle](#sheetRectangleButton), [Circle](#sheetCircleButton) or [Arc](#sheetArcButton). What you draw there moves with the view, and dimensions measure it at the scale of the view.

#### Building {#buildingViewButton icon=building-view}

Adds a view of a building: a plan or a ceiling plan of a level, a section or an elevation. A plan can get its dimensions at once.

- **Cut above the floor** says at which height a plan is cut open.
- **Looks** says to which side a section or an elevation looks, or at which angle.
- Names of rooms, marks of doors and windows, axes with levels, and hatching can be turned off.

[Building Drawing](#buildingDrawingButton) in the Building tab makes a whole set of sheets.

#### Break {#breakViewButton icon=break-view}

Leaves out the middle of a long part, so that the rest is large enough to read.

Click the view, then where the part to leave out starts and where it ends. Dimensions across the break still show the real size. Views above, below or beside it that share the length are shortened too.

To show everything again, double-click the view and clear **Leave out what is between the break lines**.

#### Break Out {#breakOutButton icon=break-out-view}

Takes a piece off the front of the part, so that the view shows the inside there. The cut faces get hatching.

1. Click the view.
2. Click points around the piece. Click the first point again, or press Enter, to close the outline.
3. Choose how deep the cut goes. **To the middle** cuts to the middle of the hole inside the outline, or of the part if there is none. **Distance** is measured from the front of the part.

To change it later, right-click the view and choose **Edit Break-Out**. To remove it, double-click the view and clear **Show the inside at the break-outs**.

#### Slice {#sliceViewButton icon=slice-view}

Shows only the cut faces of the part, without anything behind them. This suits wings, blades and other shapes that change along their length.

1. Click the view that should show the slices, such as a side view.
2. In another view, click where a cutting line starts and where it ends. Draw as many lines as you need.
3. Press Enter when all lines are drawn.

Slices take no dimensions. To see the whole part again, double-click the view and clear **Show only the slices**.

#### Crop {#cropViewButton icon=crop-view}

Leaves out everything outside a frame.

Click the view, then two opposite corners of the frame. Dimensions and notes on edges that are left out are hidden, and come back with their edges. To see everything again, double-click the view and clear **Show only what is inside the frame**.

#### Flat Pattern View {#flatViewButton icon=flat-pattern-view}

Shows a sheet metal part unfolded, with its bend lines and a table of its bends.

Choose the part, the scale and what the sheet should show. Each bend gets its direction, angle and inner radius. The view follows the part. It takes dimensions like any other view, and these are sizes of the flat sheet.

It works for parts made in the Sheet Metal tab. A part from another program has to be converted there first.

#### Drawing Dimension {#drawingDimensionButton icon=drawing-dimension}

Writes a size on the sheet. It follows the model when the model changes.

- For a length or a hole, click the edge and then the place for the text.
- For a distance, click two points, two parallel edges, or a point and an edge.
- For an angle, click two edges that are not parallel.
- For the diameter of a round part in a section, click its two sides.
- For the circle on which holes lie, click that circle. [Automatic Center Lines](#autoCentersButton) shows it.

Where a hidden line runs close beside a visible one, such as the inside of a tube, a click takes the visible one. Zoom in to pick the hidden line.

Double-click a dimension to add text, a tolerance or more decimals, or to mark it as exact or for reference. The same panel has more ways to measure:

- A circle can show its diameter, its radius or the length of the arc. A radius whose center is far away can have a folded line.
- A distance to a circle can go to its center, or to its nearest or farthest side.
- **Gaps where its lines cross other dimensions** interrupts the thin lines there.
- **Ø before the size** marks a distance as a diameter.

Sizes in an isometric view are not true, so it takes no dimensions.

#### Automatic Center Lines {#autoCentersButton icon=auto-centers}

Chooses which center marks and center lines the views draw by themselves. It changes the selected view, or all straight views when none is selected.

- **Circles seen from the front** get a center mark.
- **Round faces seen from the side** get a center line.
- **Rounded corners** get a center mark too.
- **Circles through holes at even distances** joins the holes of a bolt circle.

**Smallest radius** and **Largest radius** leave out what is smaller or larger.

#### Baseline Dimensions {#baselineDimensionButton icon=baseline-dimension}

Measures several places from the same edge, with the dimensions stacked beside each other.

1. Click the edge or point to measure from.
2. Click the edges, points or holes to measure to. Click one again to take it back.
3. Click beside the part where the dimensions go. The side decides whether they are level or upright.

#### Chain Dimensions {#chainDimensionButton icon=chain-dimension}

Measures from each place to the next one, all on one line.

Click the edges, points or holes in any order, then click beside the part where the dimensions go.

#### Ordinate Dimensions {#ordinateDimensionButton icon=ordinate-dimension}

Writes only a number at each place: how far it is from the first one.

Click the edge or point that is zero, then the others, and then beside the part. This saves room when a part has many holes.

#### Automatic Dimensions {#autoDimensionButton icon=auto-dimension}

Adds the overall size, the holes, the radii and the places of holes and steps.

It works on the selected view, or on all straight views. Several views do not repeat the same size. Choose how the places are given, or leave them out. The program does not know what the part is for, so check the result, and delete or add what your part needs.

#### Arrange Dimensions {#arrangeDimensionsButton icon=arrange-dimensions}

Puts the dimensions around a view at even distances, the short ones closest to the part.

Numbers that need more room get it. Use it again after you add tolerances. It works on the selected view, or on all views. Dimensions inside a view stay where they are.

#### Retrieve Model Dimensions {#retrieveDimensionsButton icon=retrieve-dimensions}

Brings the sizes of sketches and features onto the views that can show them.

Double-click one of them to change the part itself.

#### Center Mark {#centerMarkButton icon=center-mark}

Puts a cross on a circle or an arc. It follows the model.

Views mark round holes by themselves. Use this for arcs and for views where **Center marks and center lines** is off. Select a mark and press **Delete** to remove it.

#### Center Line {#centerLineButton icon=center-line}

Draws a center line midway between two edges, or through two holes or points.

Click both. The line reaches a little beyond the part and follows the model.

#### Hole Circle {#holeCircleButton icon=hole-circle}

Draws the circle on which the middles of several holes lie.

Click at least three holes, then click beside them or press **Enter**. They have to lie on one circle or in a row.

#### Text {#drawingTextButton icon=drawing-text}

Writes a note on the sheet. Click where it goes and type the text.

In an ASME drawing, these become signs: `(CB)` counterbore, `(SF)` spotface, `(CS)` countersink, `(DEEP)` depth, `(SQ)` square, `(CF)` continuous feature and `(ST)` statistical tolerance.

#### Leader Text {#leaderTextButton icon=leader-text}

Writes a note with an arrow. Click what the arrow points at, then where the text goes.

Drag the tip of the arrow or the text to move it. Both move along with the view.

#### Hole and Thread {#holeNoteButton icon=hole-note}

Writes the size of a hole, its depth, its counterbore or countersink, its thread and how many equal holes the view has.

Click the circle of the hole, then where the text goes. The note follows the model. To add words, double-click the note and write around `<NOTE>`, which stands for the measured size.

Threads made with the Thread command, and those of tapped holes, are named. Threads that are cut into the solid are not.

See it done step by step: [Drawing - hole distances, slots and a thread note](#example-017).

#### Chamfer Note {#chamferNoteButton icon=chamfer-note}

Writes the length and the angle of a chamfer, such as `4 X 45°`.

Click the slanted edge, then the edge it makes the angle with, and then where the text goes. When the view shows more chamfers of this size, the note begins with their number, such as `2X`. A section does not count them.

#### Bend Note {#bendNoteButton icon=bend-note}

Writes how a line of a flat pattern is bent, such as `UP 90° R2`.

Click the bend line, and then where the text goes.

#### Punch Note {#punchNoteButton icon=punch-note}

Writes the size of a punched shape in a flat pattern, and how many there are.

Click an edge of the shape, and then where the text goes.

#### Styles {#drawingStylesButton icon=drawing-styles}

Sets the font, letter height, arrows and distances of dimensions and texts.

The first style is for everything without another one. New Style makes one that you can give to single dimensions and texts: double-click or right-click them.

#### Layers {#drawingLayersButton icon=drawing-layers}

Sets the color, width and type of each kind of line, and hides it if you want.

New Layer makes a layer of your own. Right-click something on the sheet to put it there.

#### My Symbols {#ownSymbolButton icon=own-symbol}

Puts a symbol on the sheet that you drew yourself, or took from a DXF file.

Draw it with Line, Rectangle, Circle, Arc and Text, and then put a frame around it. A text such as `<PART>` asks for its value each time.

#### Magnetic Line {#magneticLineButton icon=magnetic-line}

Draws a line that notes, balloons and symbols stick to. It is not printed.

Double-click the line for even distances.

#### Table of Sizes {#versionsTableButton icon=versions-table}

Lists the sizes that the part comes in, from its table of configurations.

The table follows the part.

#### Surface Texture {#surfaceTextureButton icon=surface-texture}

Says how smooth a face has to be, such as `Ra 3.2`.

Click the edge of the face and then where the symbol goes. Close to the edge, it stands on the edge. Further away, it gets an arrow. **Material removal** adds the bar for a machined face, or the circle for one that must stay as it is.

#### Geometric Tolerance {#geometricToleranceButton icon=geometric-tolerance}

Limits the form, direction or place of a face or a hole, with a frame after ISO 1101 or ASME Y14.5.

Click the edge and then where the frame goes. Choose what it limits, and type the tolerance and up to three datums. Type numbers in the unit of the document.

Letters in brackets become signs: `(M)` and `(L)` for the most and the least material, `(P)`, `(F)`, `(T)`, `(U)`, and `(ST)` for a statistical tolerance. **Goes** puts the circle for all around or all over at the arrow. **Second row** adds a tighter tolerance below the first: *Composite* shares its sign, and any other choice has its own.

Concentricity and symmetry are no longer part of ASME Y14.5, so they are only offered with ISO. Use position, profile or runout instead.

#### Datum {#datumButton icon=datum}

Names a face or an axis with a letter that geometric tolerances refer to.

Click the edge and then where the letter goes. Each one gets the next free letter. Double-click it to change the letter. Press **Esc** when you are done.

#### Weld Symbol {#weldSymbolButton icon=weld-symbol}

Says how two parts are welded together.

Click the joint and then where the symbol goes. Choose the weld and its side, and type what you need: the size, the length, the angle and root gap of a groove, the shape of the surface, and the process. **Both sides, different** gives each side values of its own.

With **AWS A2.4**, a sign below the line stands for the side that the arrow points at. With **ISO 2553**, that side is on the solid line, and the other one on the dashed line.

See it done step by step: [Dimensions and weld symbols on a drawing](#example-026).

#### Balloon {#balloonButton icon=balloon}

Shows the number that a part has in the parts list.

Click an edge of the part and then where the balloon goes. Press **Esc** when you are done. The numbers follow the list.

Double-click a balloon to change its shape: a circle, a circle with the quantity, a hexagon, a square, or only a line. The shape can go to all balloons of the drawing.

#### Automatic Balloons {#autoBalloonButton icon=auto-balloon}

Gives every part that a view shows a balloon, and puts the balloons in lines around the view.

It works on the selected view, or on all views. Parts that already have a balloon on the sheet are left out.

#### Align Balloons {#alignBalloonsButton icon=align-balloons}

Puts the balloons of a view in lines around it, or on one side.

**Numbers** can count the parts in the order of their balloons, clockwise from the upper left. The parts list then has that order too. **In the order of the model** takes this back.

#### Draw a Line {#sheetLineButton icon=sheet-line}

Draws lines on the sheet.

Click each corner. Double-click or press **Enter** to finish, or click the first point to close the shape. A line that starts in a view belongs to it: it snaps to the points of the model and moves with the view. Elsewhere it belongs to the sheet.

Double-click the line to make it thick, dashed or a center line. Drag it to move it, or drag one of its points.

#### Draw a Rectangle {#sheetRectangleButton icon=sheet-rectangle}

Draws a rectangle on the sheet. Click two opposite corners.

#### Draw a Circle {#sheetCircleButton icon=sheet-circle}

Draws a circle on the sheet. Click its middle, then how large it is.

#### Draw an Arc {#sheetArcButton icon=sheet-arc}

Draws an arc on the sheet. Click where it starts, where it ends, and a point on it.

#### Picture on a Sheet {#insertPictureButton icon=sheet-picture}

Puts a picture from a file on the sheet, such as a logo or a photo.

Drag it to move it, and double-click it to change its width. The document keeps a copy of at most 2,000 pixels on each side, without the date, place and names that a camera may have stored in the file. DXF files leave pictures out.

#### Parts List {#partsListButton icon=parts-list}

Lists the bodies of the model above the title block, with their number, name and material.

Bodies with the same name and volume share a line, and the list counts them. It follows the model. When a view is above the title block, the list goes to the nearest free place. Drag it to move it.

On a sheet whose view shows only some **Bodies**, the list has only those. When a sheet has several such views, select one before you click **Parts List**.

Double-click the list to choose its columns, their order and their headings. Every [property](#properties) of the parts can be a column.

See it done step by step: [Drawing - assembly with section, parts list and balloons](#example-011).

#### Weld Table {#weldTableButton icon=weld-table}

Lists the welds of the model with their type, size, length, process and weight.

It lists the solid [welds](#weldButton), also those whose symbol is hidden, and the welds that were made with [Weld Symbol](#modelWeldButton) on both faces of a joint. **QTY** is the number of places of each symbol. **LENGTH** is that of one weld, and the weights and the total count all places. The table follows the model. The weight of a solid weld is that of its body. The others use the density of the document's material, and leave out what stands proud of a groove.

#### Cut List on a drawing {#cutTableButton icon=cut-list}

Lists the pieces to cut for the frames, pipes and wires of the model.

Each line has the quantity, the length from tip to tip, how far the ends are off a square cut, and the mass. Pieces that are the same share a line, and plates and gussets are counted. The table follows the model. The [Cut List](#cutListButton) command on the Design tab shows the same list for the model and saves it for a spreadsheet.

See it done step by step: [Cut List and Weld Table on a drawing](#example-027).

#### Harness {#harnessSheetButton icon=harness-drawing}

Draws a cable laid flat, as on the board where it is made, with its wire list and connector table.

1. Make the cable with [Harness](#harnessButton) on the Design tab.
2. Choose the cable, the parts of the drawing that you want and the scale. **Automatic** takes the largest scale that leaves room for the tables.
3. Drag each part to where it should go. Double-click the cable to change its scale.

The longest way through the cable lies level. All lengths are to scale, but the angles of the branches are not those of the model. The number above each piece is its length, and below it are its thickness and how many wires run in it. A cable that forms a ring can't be laid flat, but its tables still work. The drawing follows the model.

#### Hole Table {#holeTableButton icon=hole-table}

Lists the place, diameter and depth of the round holes in a view.

1. Click a view that shows the holes from the front.
2. Click the corner to measure from.
3. Click where the table goes.

Holes of the same size have the same letter in the table and in the view. The table follows the model. A thread is listed with the diameter of its hole.

#### Bend Table {#bendTableButton icon=bend-table}

Lists the bends of a flat pattern with their direction, angle, radius and K-factor.

Select the flat pattern first when the sheet has several. The numbers in the table stand at the bends in the view. The table follows the model.

#### Custom Table {#customTableButton icon=custom-table}

Puts a table on the sheet that you fill in yourself.

The first row holds the headings. **Ctrl+V** pastes cells from a spreadsheet, and **Read CSV File** takes a whole table. Double-click the table on the sheet to change it. It can have up to 200 rows and 20 columns.

#### Revision Table {#revisionTableButton icon=revision-table}

Lists what changed in the drawing, and when.

Each click on the button adds a line. To change or remove one, choose it under **Line**. The title block shows the last revision, unless you type another one in **Sheet Setup**.

#### Revision Cloud {#revisionCloudButton icon=revision-cloud}

Draws a cloud around what has changed. Click two opposite corners.

A cloud that starts in a view moves with it. It carries the letter of the last revision. Double-click it to change the letter, or to leave it empty.

#### Revision Mark {#revisionMarkButton icon=revision-mark}

Puts the letter of the revision in a triangle beside a change. Click where it goes.

It takes the last line of the [Revision Table](#revisionTableButton). Double-click it to change the letter.

#### New Sheet {#newSheetButton icon=new-sheet}

Adds an empty sheet to the drawing. The tabs below the sheet switch between sheets.

Right-click a tab to delete its sheet.

#### Sheet Setup {#sheetSetupButton icon=sheet-setup}

Sets the paper size, landscape or portrait, the projection, the standard for dimensions and the texts of the title block.

**Dimensions** follow ASME Y14.5-2018 in new drawings:

- All numbers are level, and lines have a gap for them.
- Sizes in inches have no zero before the point, such as .500, and as many decimals as their tolerance. Sizes in millimeters have the zero, such as 0.5, and no zeros at the end.
- Counterbores, countersinks and depths have their signs, and repeated holes are written as 4X.
- A box beside the title block says the unit, the tolerances for sizes without one of their own, and the standard.

Choose **ISO** for numbers along the lines and the style of ISO drawings. Drawings from earlier versions stay ISO until you change them.

**Tolerances** is the text for that box. Separate several with a semicolon. While it is empty, the general tolerance from [Annotation Settings](#annotationSettingsButton) is used. If there is none either, the box leaves tolerances out, so fill it in before you send a drawing to a shop.

**Zones along the border** are the letters and numbers that say where something is on the sheet, such as B3. ASME drawings count from the lower right corner, ISO drawings from the upper left one. New drawings have them, and drawings from earlier versions do not until you turn them on.

**Edit Sheet** has only what belongs to one sheet. Right-click the sheet in the browser or its tab, or double-click the tab. Sheet Setup has these fields too:

- **Title block** says in which corner the title block stands. The parts list goes with it, and the views stay where they are.
- **Sheet revision** is for this sheet only. While it is empty, the sheet shows the revision of the drawing.
- **Leave out of the count** takes the sheet out of the numbers in the title block, such as 2 / 3. The sheet itself shows a dash.
- **Leave out of prints and PDF files** keeps the sheet in the drawing only. The browser marks it as not printed. It can still be exported as DXF or DWG.

Third angle projection is usual in North America, first angle in Europe and Asia. It applies to all sheets, and so does the title block.

Gray texts come from the document and are used while the field is empty. Spark Designer never fills in **Drawn by**.

#### Open Template {#openTemplateButton icon=open-template}

Gives the sheet the paper, the notes and the tables of a template. All sheets get its title block and projection.

Views and dimensions stay. Turn on **Start new drawings with it** to use the template for every new document. To go back, choose **Standard sheet** and turn it on again.

#### Save Template {#saveTemplateButton icon=save-template}

Saves this sheet without its views as a template for other drawings.

A template keeps the paper, the projection, the title block, the notes without an arrow, and the tables of parts and revisions. It leaves out what you typed into the title block, so that no names are passed on. The file ends in `.spark3dsheet`.

#### Title Block {#titleBlockButton icon=title-block}

Puts your own title block on all sheets, from a DXF file, or brings the standard one back.

To make your own:

1. Choose **Save this one as DXF** to get the title block in use as a file, or start with an empty DXF file.
2. Change it in a program that draws DXF files. Use lines, circles, arcs and texts. Pictures and hatches are left out.
3. Choose **My own, from a DXF file** and open it. It goes to the lower right corner of the sheet.

These texts are replaced by their values: `<TITLE>`, `<NUMBER>`, `<AUTHOR>`, `<MATERIAL>`, `<DATE>`, `<SCALE>`, `<REVISION>`, `<SHEET>`, `<SHEETS>`, `<PROJECTION>`. Any other name in capital letters, such as `<COMPANY>`, gets its own line in **Sheet Setup**. A long text gets smaller, down to half its height, before it is cut off.

#### Export Drawing as PDF {#exportDrawingButton icon=export-pdf}

Saves all sheets as a PDF file with one page for each sheet.

When the drawing is still empty, the file gets the standard views with the overall width and height.

#### Export Drawing as DXF {#exportDrawingDxfButton icon=export-drawing-dxf}

Saves the sheet as a DXF file for other CAD programs, in millimeters.

Lines, circles and texts stay what they are. Dimensions become lines and texts. With several sheets, it saves the one that is shown. Pictures and the colors of shaded views are left out.

#### Export Drawing as DWG {#exportDrawingDwgButton icon=export-drawing-dwg}

Saves the sheet as a DWG file for AutoCAD and similar programs, in millimeters.

The file has the same content as a DXF file: lines, circles and texts stay what they are, and dimensions become lines and texts. It is a DWG file of AutoCAD 2000, which newer versions open too. With several sheets, it saves the one that is shown. DWG files can be written on Windows and Linux.

#### Print Drawings {#printDrawingsButton icon=print-drawings}

Prints the drawings of several documents at once, on a printer or as PDF files.

1. Open documents are in the list. **Add Files** adds others without opening them.
2. Clear the check mark of what you do not want, such as parts without a drawing. Drag the lines to change the order.
3. Choose a PDF file for each document, one PDF file with all of them, or a printer.

A sheet is printed at its true size when the paper is large enough. On smaller paper it is reduced to fit, so its scale is no longer true. A message names the documents that have no drawing or are incomplete.

## Render tab {#render}

This tab makes photorealistic pictures of the model. While it is open, the picture takes the place of the 3D view. It is grainy at first and gets clearer by itself. Nothing you change here changes the model.

Click **Render** in the [Environments tab](#environments) to open it.

![A picture of a steel flange on a red base. The materials are listed at the right, and the line below the picture shows how far it is.](images/render-tab.png)

| To do this | Do this |
| --- | --- |
| Turn the camera | Drag with the left mouse button |
| Move the picture | Drag with the middle or the right mouse button |
| Zoom | Roll the mouse wheel |
| See everything | Press **Home** |
| Select a part for its material | Click it in the picture or in the list of parts. Click beside the model to select all parts |
| Select several parts | Hold **Ctrl** and click them |
| Take back a change | Press **Ctrl+Z** |

On the tablet, tap **Render** at the top right. See [Make a photorealistic picture](#tablet-render).

A quick start: choose a material for each part, choose a light under **Lighting**, then click **Save Picture**. The document keeps these settings.

### Pictures of buildings {#building-pictures}

A building from the [Building tab](#building) appears with brick, roof tiles, wood, glass and other looks that fit its materials.

It stands on grass under the sky at first, with a few trees. Hidden levels and trades stay hidden. The list of parts has the levels and the parts on them, and you can give each one another material, for example from the group **Buildings**.

- **Lighting**: **Sun by place and time** puts the sun where it stands on a day at an hour. [Location](#locationButton) tells where the building is. **Hours from UTC** are those of the clocks there, with summer time.
- **Background**: the floor lies a little below the entrance. **Trees** sets how many there are.
- **Camera**: **Look from** goes to the front, the sides or a room, at the height of the eyes. **Automatic brightness** makes rooms as light as you would see them.

Rooms need more passes than the outside until they are clear. Choose **High** or **Best** for them.

#### Materials {#renderMaterialsButton icon=render-materials}

Gives parts, bodies and faces the look of metal, plastic, paint, wood, stone, glass and more.

1. Click a part in the picture or in the list of parts, or **All parts** to change everything. For one face, switch on **Select single faces** first.
2. Click a material in the list. **As in the model** goes back to the appearance that the part has in the other tabs.

In an assembly, every part can look different. The list of parts shows the material of each one.

- **Several parts:** hold **Ctrl** and click them, in the list or in the picture. **Select several parts** does the same without the key.
- **Equal parts:** select one bolt, then click **Select All Copies** to give all of them the same look.
- **An assembly inside the assembly:** open its row to see the parts in it. Its own row changes all of them at once. When a cut in the outer assembly goes through it, only the whole can be selected.

**Add Material Folder** makes a material from pictures of a real surface. Sites such as [ambientCG](https://ambientcg.com) and [Poly Haven](https://polyhaven.com/textures) offer them for free. Download one as JPG or PNG, unpack it into its own folder and choose that folder. **Picture width** sets how large the pattern is on the model.

These materials only affect the picture. The physical material with its density is in the quick access bar.

#### Lighting {#renderLightingButton icon=render-lighting}

Chooses where the light comes from: a studio, the sun and sky, or a photo of a real place.

| Light | Good for |
| --- | --- |
| Soft studio | Most parts |
| Light tent | Shiny parts, with hardly any shadows |
| Dark studio | Bright lines along edges, for metal and dark parts |
| Warm room | Furniture and household items |
| Sun and sky | Clear shadows. **Sun height** sets the time of day |
| Overcast | Even daylight |
| Photo of surroundings | Reflections of a real place. See Open Surroundings |
| Only your own lamps | Switches all other light off |

**Turn** moves the lights around the model. With **Lights follow the camera**, they keep their place beside you when you turn the view.

**Add Lamp** adds a lamp that shines to all sides, and **Add Spot** one with a beam. Drag a lamp, or the ring that it shines at, in the picture. Each has a color, a brightness and a diameter: large lamps make soft shadows. A picture can have 16 of them.

#### Open Surroundings {#renderPhotoButton icon=render-surroundings}

Lights the model with a photo of all directions around a place, so that it reflects that place.

It opens files that end in `.hdr`. [Poly Haven](https://polyhaven.com/hdris) and [ambientCG](https://ambientcg.com) offer them for free. A width of 2K is enough for reflections, and 4K looks better as a background. To see the place behind the model, set **Background** to **Surroundings**.

Keep the photo in the folder of the document. A document only remembers photos and material folders that are beside it.

#### Background {#renderBackgroundButton icon=render-background}

Sets the floor below the model and what is behind it.

**Ground** can be a floor of any material, **Shadow only**, or **None**. The floor lies at the lowest point of the model.

**Background** can be two colors that blend from top to bottom, the **Surroundings**, or **Transparent**. A transparent picture with the ground set to **Shadow only** fits on any page.

#### Camera {#renderCameraButton icon=render-camera}

Sets the view angle, the depth blur, the brightness and the colors of the picture.

- **View angle**: a small one looks like a telephoto lens, a large one makes the model look big and close.
- **Depth blur**: a small f-number blurs what is in front of and behind the center of the view.
- **Exposure**: makes the whole picture lighter or darker.
- **Automatic brightness**: finds the brightness that suits the picture. **Exposure** is added to it.
- **Colors**: **Natural colors** keeps the colors of the materials, and **Film** adds contrast.
- **Round edges**: lets sharp edges catch the light, as real ones do. The model stays sharp.

#### Save Picture {#renderPictureButton icon=render-picture}

Makes the finished picture in the size and quality you choose, and saves it as PNG or JPG.

A frame around the picture shows what will be on it. **Good** is enough for most pictures. Choose **High** or **Best** when glass, depth blur or dark corners still look grainy or smeared. A large picture can take many minutes, and **Cancel** stops it. A transparent background needs PNG.

## Presentation tab {#presentation}

This tab is there while a presentation is open. To make one, see [Save as Presentation](#savePresentationButton).

[Exploded View](#explodeButton) draws the parts apart. It is the same command as in the **Assemble** tab, and [Animation](#animationButton) can show the parts coming together.

A **presentation** shows a part or an assembly in one or more views. Each view has its own spacing between the parts, hidden parts, camera and animation. The presentation follows the changes of its model.

#### Save as Presentation {#savePresentationButton saveAsPresentationAction icon=new-presentation}

Makes a presentation with views of the model or assembly, and opens it in a tab of its own. It goes into the file of the model.

1. Open the part or assembly and save it.
2. Click **Save as Presentation** in the **File** menu.
3. The presentation starts with the views **Assembled** and **Exploded**. A part with one body gets one view.
4. Double-click a view in the browser to show it. What you now change with [Exploded View](#explodeButton), by dragging a part, by hiding parts or with [Animation](#animationButton) belongs to that view.
5. Save the presentation like any other document.

Undo works for all changes to the views. To rename or delete one, right-click it in the browser.

A presentation can have a drawing and render settings of its own. It cannot change the model, so the tabs for modeling are away while it is open. To get a presentation with a file of its own, use **Own File** in [File Contents](#fileContentsAction). Keep both files in one folder then, or move them together. If the presentation does not find its model, it asks for it when you open it.

#### Open Model {#openModelButton icon=open-part}

Opens the part or assembly that the presentation shows, in a tab of its own.

#### Update {#updatePresentationButton icon=update-parts}

Reads the model again, after it or one of its parts was changed and saved.

Spark Designer also does this when you come back to the tab of the presentation. The views stay, but the steps before the update can no longer be undone.

#### New View {#newViewButton icon=new-view}

Keeps what you see now as one more view of the presentation: the spacing, the hidden parts and the camera.

#### Save Camera {#saveViewCameraButton icon=save-view}

Lets the view that is shown look from where the camera is now.

This tab also makes assembly instructions with one step for each body. The exported files list the steps in the order in which the bodies were made, not in the order that Storyboard proposes.

#### Storyboard {#storyboardButton icon=storyboard}

Proposes an order in which the parts can be put together without colliding.

#### MBOM / BOP {#mbomButton icon=process-plan}

Lists the parts to make and the assembly steps. MBOM is the manufacturing bill of materials and BOP the bill of process.

#### Animation {#animationButton icon=animation}

Moves the model over time, and saves that as a video.

1. Turn and zoom the 3D view to how the animation should begin, then click **Animation**.
2. Each row of the table changes one thing, from one value to another and between two times. The list in the first column has the view, every part, every parameter, and the joints of an assembly that can turn or slide. Click **Add** for more rows. Rows can run at the same time or after each other.
3. Click **Play** to see it, or drag the slider.
4. Choose a size and click **Save Video**. For single pictures, choose **Numbered pictures** as the file type.
5. Click **OK** to keep the animation in the document. **Cancel** drops the changes.

- **Turn the model** goes around the upright axis. 360° is one full turn, and a negative number turns the other way.
- **Exploded view** moves the parts apart, from 0 % where they are together to 100 % where [Exploded View](#explodeButton) puts them. From 100 to 0 it shows how they go together.
- **Move** and **Turn** take one part along or around the axis that you choose. **Show or hide** lets it fade, from 100 % where it is solid to 0 % where it is gone.
- **Zoom** 2 is twice as large as at the beginning.
- With **Gentle**, a motion starts and stops slowly.
- The part itself does not change. Parameters and joints get their own values back afterwards.
- The video is an AVI file (Motion JPEG) with 30 pictures for each second, without sound. Such files are large. A video program can turn them into MP4.

#### Assembly Manual {#assemblyManualButton icon=assembly-manual}

Makes a PDF file with pictures that show how the parts go together, step by step.

1. Click **Assembly Manual**. Spark Designer finds an order in which no part is in the way of the next one, and in which screws come after the parts that they hold.
2. Change the steps when you know a better way: **Earlier** and **Later** move a step, **Join with Previous** makes one of two, and **Split** gives each kind of part a step of its own. **Suggest Again** goes back to the first proposal.
3. Give a step a title when the picture alone does not say enough, such as "Tighten to 10 Nm".
4. Choose the paper, how many steps go on a page, and whether the pictures are shaded, then click **Save PDF**.

The first page lists all parts with their names and how many there are. Screws are drawn at their true size there when they have room, so that you can hold one against the paper. In each step, the new parts are blue, arrows show where they go, and the frame beside the number counts what you need.

The parts come from the side on which [Exploded View](#explodeButton) puts them. When an arrow points the wrong way, move that part there by hand and make the manual again. In a presentation, the pictures look from where the camera of the view is, hidden parts are left out, and the view keeps the steps. A part or an assembly that is not a presentation proposes new steps every time. Parts that are meshes appear in no picture.

#### Export HTML {#exportHtmlButton icon=export-html}

Saves the assembly instructions as a web page.

#### Export Instructions as PDF {#exportPdfButton icon=export-pdf}

Saves the assembly instructions as a PDF file.

## Addons tab {#addons}

Add-ons bring new commands, panels and windows into Spark Designer without a new version of it. The **Addons** tab is always there, and has the commands of the add-ons that you switched on.

Some add-ons [come with Spark Designer](#addon-bundled). You only switch them on. Of the others, there are two kinds:

| | With scripts | With a program of its own |
| --- | --- | --- |
| Can reach | The open part, and nothing else | Everything that you can reach on this computer |
| Can show | A panel that asks for values, with a preview | Panels beside the 3D view, and windows of its own |
| When it has a fault | It is stopped, and the part stays as it was | The same, because it runs beside Spark Designer and not inside it |
| Is made with | JavaScript | C++, Python or any other language |
| Is safe from people you don't know | Yes | No |

### Use add-ons {#addon-use}

#### Add-On Manager {#addonsButton icon=plugins}

Adds add-ons that you or other people made, switches them on and off, and removes them.

1. Click **Add-On Manager**. For an add-on that comes with Spark Designer, go on with step 3. For another one, click **Add** and choose a ZIP file, a folder, or one of the two samples.
2. Read on the right what the add-on says about itself, and whether it runs a program of its own.
3. Check its box. Spark Designer asks whether you trust the author when the add-on is a program. Its commands are now in the **Addons** tab.
4. Click a command and fill in its panel, if it has one. One **Undo** takes back all that a command did.

- An add-on is off until you check its box, also when it replaces an older version of itself.
- What an add-on makes are ordinary features. They stay in the document and can be edited when the add-on is gone, also by people who never had it.
- Add-ons with scripts work on parts, not on assemblies or drawings, and one run ends after two minutes or when you click **Stop**. The others say where each command works.
- An add-on with a program starts with its first command, and ends when you uncheck its box or close Spark Designer.
- When such an add-on works for long, a window with **Stop** appears. Stopping it changes nothing in the document.
- An add-on that is written in Python needs Python on your computer. Spark Designer tells you when it is missing.
- An [AI program](#assistantButton) can use the add-ons with scripts that are on. It cannot use those with a program, add one or switch one on.
- Add-ons with a program work on Windows and Linux, not on tablets and phones.

### Add-ons that come with Spark Designer {#addon-bundled}

They are in the list of the **Add-On Manager**, and off until you check their box. They have no program of their own and are safe to use.

- **In a part**, a command makes bodies beside what is there.
- **In an assembly**, it makes a part for each different piece, saves the parts in the file of the assembly and places them. The bill of materials, cut lists and drawings work as usual. The placed parts are grounded.
- One **Undo** takes back all of it. For another size, take it back and run the command again, or edit the features.
- An AI program can use them in parts, when they are on.

**Cabinet & Kitchen Builder**

- **Cabinet** makes a cabinet with a back and shelves from its outside sizes. **Tabs and slots** joins the panels for a CNC router or a laser cutter.
- **Kitchen** makes a row of units with doors, drawers, worktop, sink and hob. Type the widths of the units, with `d` after a unit with drawers and `s` after the one with the sink, such as `600d, 600, 800s, 600`.

**Gridfinity**

- **Bin** makes a bin on the open Gridfinity grid, with compartments, a lip for stacking, a shelf for a label, a round floor to get small things out, and holes for magnets.
- **Baseplate** fills a drawer. Type the inside sizes of the drawer. What is left over goes around the grid as a border.

**Brick Builder**

- **Brick** makes a brick, a plate or a tile with studs. **Stud fit** makes the studs a little larger or smaller, because every printer is different. Print one brick first, and change the fit until it holds well.
- **Brick Model** makes a wall, a tower or steps out of bricks, or a list of your own. In the list, `2x4@0,0,0 red` is a brick with 2 by 4 studs at the place 0, 0, 0, and `2x4p@4,0,3 blue` is a plate. The third number counts in heights of a plate, and a brick is three plates high. In an assembly, [Assembly Manual](#assemblyManualButton) makes the building instructions, layer by layer.

**Fans**

- **Fan Guard** makes a guard with rings and screw holes for fans from 40 to 200 mm.
- **Fan Opening** cuts the opening and the screw holes for a fan into a flat wall, with a grille if you like. Afterwards, a Cooling [study](#simulate) can blow through it.
- **Fan Wheel** makes a propeller, an axial wheel or an impeller.

**Steel Connections**

Click the flat end or side of a steel member first. The commands work in parts, for example on the members of a [Frame](#frameButton).

- **Base Plate** puts a plate with holes for anchors under a column, with ribs if you like.
- **End Plates** puts two plates with bolts on the end of a beam.
- **Fin Plate** puts a plate with bolt holes on the side of a member.

They make shapes only. Whether a connection holds has to be [calculated](#simulate).

### Write an add-on with scripts {#addon-scripts}

Click **New Add-On** in the Add-On Manager and type a name. Spark Designer writes a small add-on that makes a plate, and switches it on. Click **Show Files** to see its folder. Change the files, click **Reload**, and try the command again.

The samples under **Add** show more. An add-on is a folder with a file `addon.json`, a [script](#scriptsButton) for each command, and an icon if you like, a PNG picture. For a ZIP file, put the files at its top and not in a folder.

```
{
    "api": 1, "id": "round-plate", "name": "Round Plate", "version": "1.0",
    "commands": [{
        "id": "make", "title": "Round Plate", "script": "plate.js",
        "fields": [
            { "name": "size", "label": "Diameter", "kind": "length", "value": 50 },
            { "name": "thick", "label": "Thickness", "kind": "length", "value": 4 }
        ]
    }]
}
```

The script `plate.js` finds the answers in `values`, and builds with the same commands as in the Scripts window:

```
model.cylinder(values.size / 2, values.thick, { name: "Round plate" });
```

| Kind of field | The script gets |
| --- | --- |
| `length`, `angle`, `number`, `count` | A number, in millimeters or degrees. `min` and `max` limit it |
| `yes_no` | `true` or `false` |
| `choice` | One of the texts in `choices` |
| `text` | A text |
| `pick` | A face, edge or body that the user selects. `"of": ["face", "edge"]` says which, `"many": true` gives a list, and `"optional": true` lets it stay empty |

- `throw new Error("...")` shows its text in the panel and changes nothing. `print()` writes a line below the fields.
- `"group"` puts a command into a panel of the ribbon with that name.
- After a change to the files in the folder that **Show Files** opens, click **Reload**. An add-on in another folder has to be added again.

### Write an add-on with a program {#addon-programs}

Spark Designer starts such an add-on as a program, and the two exchange messages. The folder `addon-kit` beside Spark Designer has all that you need: a small file for Python, two header files for C++, and a sample for each. Its `README.md` describes the messages for other languages. The folder is under the MIT license, so you can use its files in an add-on with any license, also in one that you sell.

This is a whole add-on in Python:

```
from spark3d_addon import Addon

class Plates(Addon):
    def run(self, command, values):
        self.call("model.add_feature", type="Box", dx=60, dy=40, dz=values["thick"])

Plates().main()
```

And the same in C++:

```
#include "spark3d/addon/addon.hpp"

class Plates final : public spark3d::addon::Addon {
public:
    using Addon::Addon;
    void Run(const std::string& command, const Json& values) override {
        spark3d.Call("model.add_feature", {{"type", "Box"}, {"dx", 60}, {"dy", 40}, {"dz", values["thick"]}});
    }
};
SPARK3D_ADDON(Plates)
```

`addon.json` is the same as above, with `"api": 2`, without `script`, and with these entries:

| Entry | Meaning |
| --- | --- |
| `"program": { "windows": "plates.exe", "linux": "plates" }` | The program for each system. One is enough, and Spark Designer asks only for the file of the system it runs on. `"program": "plates.py"` is the same file for both |
| `"runs_with": "python"` | What starts the file, when it cannot start by itself. Everybody who uses the add-on needs it installed |
| `"where": "part"` | In each command: `part`, `assembly` or `anywhere` |

The add-on calls these functions of Spark Designer:

| Function | What it does |
| --- | --- |
| `model.add_feature`, `model.list_bodies` and others | The commands that scripts and AI programs have too. `model.list_feature_types` says what a feature can be |
| `document.info` | The `kind`, `name`, `file` and `unit` of the document. `content` is another text after each change |
| `document.selection` | What is selected, with IDs |
| `document.export` | Writes the `file`, such as a STEP file, with all bodies or with those in `bodies` |
| `document.import` | Adds the shapes of a `file` |
| `edit.begin`, `edit.end`, `edit.cancel` | Makes one undo step of several changes that come from a window of the add-on. A command is one step already, and so is a button of a panel |
| `panel.show` | Shows a panel beside the 3D view with an `id`, a `title` and `items`. Without `items` it brings back one that was closed, and `"quietly": true` leaves it closed |
| `panel.close` | Closes the panel with this `id` |
| `ui.status`, `ui.message` | Shows a `text`. The `kind` of a message is `info`, `warning` or `question` |
| `ui.ask` | Asks for `fields` as in `addon.json`, and gives back `answers`, or `null` after Cancel |
| `ui.choose_file` | Asks for a file. The `kind` is `open`, `save` or `folder` |

Spark Designer draws the items of a panel, one below the other:

| Item | What it is |
| --- | --- |
| `{ "kind": "note", "text": "..." }` | A text |
| `{ "kind": "length", "name": "size", "label": "Size", "value": 5 }` | A field, as in `addon.json`, of each kind but `pick` |
| `{ "kind": "table", "name": "list", "columns": ["Body"], "rows": [["Solid1"]] }` | A table. Its value is the number of the chosen row, from 0 |
| `{ "kind": "button", "name": "save", "label": "Save" }` | A button. Spark Designer calls `pressed` with its name and the values of the panel |

- An error that leaves `run` or `pressed` shows its text, and the document stays as it was.
- `changed` tells the add-on that the document or the selection is another one.
- To show new values, call `panel.show` again. Items that are the same as before keep what the user entered.
- While a command runs, the user can only stop it. Open windows of your own after it has ended.

## Spark Vault tab {#pdm}

Spark Vault is the product data management (PDM) of Spark Designer. Earlier versions called this tab **PDM**, and vaults and servers from then keep working. It is also a [program of its own](#spark-vault-app). A **vault** keeps every version of every model, with who changed it, when and why. It also makes sure that two people never change the same file at the same time.

![A vault in the Spark Vault tab. The folders of the vault are at the left and the files in the middle. The properties and a preview of the selected file are below them.](images/pdm-tab.png)

The vault is in your **Google Drive**, or on a **Spark Vault server**: this computer, or another one in your network. You choose it when you connect. You never work in the vault itself. Spark Designer puts copies of the files into a folder on your computer, and stores them as new versions when you check them in.

**A new model** goes straight into the vault: save it, choose **In the Vault** and type a name. [Add This Document](#pdmAddDocumentButton) does the same.

**How it works from day to day:**

1. Select a file and click [Check Out](#pdmCheckOutButton). It is now reserved for you, and others see your name beside it.
2. Click [Open](#pdmOpenButton), change the model and save it as usual, as often as you like.
3. Click [Check In](#pdmCheckInButton) and write what is new. The vault now has one more version, and others can change the file again.

If you save a copy that is not checked out, Spark Designer offers to check it out first.

**Type** in the list tells parts, assemblies, drawings and presentations apart. All of them end in `.SPARK`. Files that are in the vault keep the endings of older versions. A file with [several documents](#one-file) is checked in and out as a whole.

**Small pictures** beside the names show what each file looks like. A file that an older version checked in gets its picture when you see it in the list. **Pictures** beside the search field turns them off, which makes room for more files. **Part number** is a column of its own as soon as a file in the list has one, see [Vault Settings](#pdmVaultSettingsButton).

**The preview** at the lower right shows the selected file without opening it. On a computer, rest the pointer on another file in the list to see that one instead. It shows models, the first sheet of a drawing, pictures, and the first page of guides: PDF files, web pages (`.html`), Markdown and texts. A [work instruction](#work-instructions) from {instructor} shows its model and the list of its steps. Drag its left edge to make it larger.

A web page shows only the pictures that are in the file itself, and a PDF file with a password shows none. To see the other pages, or each step of an instruction with the parts that it adds, open **Comments** on the file and choose the page there.

**Below the list of files** you find the properties of the selected file with its path in the vault and on your device, and the path of each part that it uses. Rest the pointer on a long path to read all of it. The other tabs show all its versions, the parts it uses, the assemblies it is used in, its history, and its [work instructions](#work-instructions). **Checked Out** at the left lists what everyone is working on. The search field looks in names, properties and the comments of all versions. **Right-click** a file for what you can do with it. [Find](#pdmFindButton) looks for more than words, and keeps your searches in the list at the left.

### Set up a vault {#pdm-set-up}

First choose where the vault is. The rest works the same way in both, and you can use one vault of each kind.

| | In Google Drive | On a Spark Vault server |
| --- | --- | --- |
| Made for | One person with several devices | A team, or one person |
| A computer that stays on | Not needed | Needed as soon as others connect |
| Away from your network | Works anywhere with internet | Needs a VPN |
| Without internet | Only with files that are already on the device | Works in your own network |
| Users and what they may do | Whoever can open the Google account can do everything | [Users](#pdmUsersButton) with roles |
| [Share View](#pdmShareViewButton){either:| in Spark Designer} | Not possible | Possible |
| Where the models are | At Google, not encrypted by {app}, and every version counts toward your storage | On your computer |

**In Google Drive:** go on with [Set up a vault in Google Drive](#pdm-drive).

**On a Spark Vault server:** you set up the vault once, on one computer with Windows or Linux. Everyone else only connects to it.

![The computer with the vault in the middle. Other computers, tablets and phones connect to it. A copy of the vault goes into the folder of a cloud service.](images/pdm-overview.png)

| Who will use it | What to do |
| --- | --- |
| Only you, on one computer | [Set up the vault](#pdm-set-up-desktop) and leave **Let other computers in the network connect** off |
| You on several devices, or a team | Choose the computer that is on whenever someone works, [set up the vault](#pdm-set-up-desktop) there, and turn that option on. Then connect the [computers](#pdm-connect-desktop), [tablets](#pdm-tablet) and [phones](#pdm-phone) |
| Everyone | [Back it up](#pdm-backup) into a cloud folder or onto another disk |

Never put the folder of a server's vault into the folder of OneDrive, Google Drive or Dropbox. It is a database that changes while people work, and a cloud service that copies it piece by piece can damage it. Such a folder is the right place for the **backup**. A vault made with **In Google Drive** is built differently and has no such folder.

### Set up a vault in Google Drive {#pdm-drive}

{app} signs in to Google Drive itself. No server and no other program from Google is needed. It can only see the files that it made there itself, not the rest of your Google Drive.

**Get the client files from Google.** Google wants to know which program signs in. You tell it once, with a free project of your own, and get a small file for it. The names on Google's pages can change a little.

1. Open [Google's page for a personal project](https://console.cloud.google.com/auth/overview/personal) in your web browser, with the Google account that will hold the vault. **Personal** means that only this account can sign in, and that Google does not check the program first. It cannot be changed later.
2. Let it make a new project. Choose **Desktop app** as the type of the application, and finish.
3. Download the file with **Download JSON** before you close the window. Google shows the whole secret only this once. This is the file for **computers**.
4. Open [the page of the Google Drive API](https://console.cloud.google.com/apis/enableflow;apiid=drive.googleapis.com), check that your new project is chosen, and click **Enable**.
5. For an Android tablet or phone, open [Clients](https://console.cloud.google.com/auth/clients) in the same project and click **Create client**. Choose the type **TVs and Limited Input devices**, give it a name, and download its file too. This is the file for **Android**.

The names of the files start with `client_secret`. They work like a key, so do not send or publish them. If you lose one, open the client under **Clients** and add a new secret.

**Make the vault** on your first computer:

1. Open the **Spark Vault** tab and click [Connect](#pdmConnectButton).
2. At **The vault is**, choose **In Google Drive**.
3. **Google client file:** choose the file for computers. {app} remembers it.
4. **Your name** is shown beside your changes. Use the same one on all your devices.
5. **Folder for the copies:** choose a folder on this computer, such as `C:\Spark Designer Copies`. It must not be a folder that Google Drive or another cloud service copies.
6. Click **Connect**. Your web browser opens. Choose your Google account and allow {app} to use its files. Then go back to {app}.
7. Choose **A new vault**, give it a name and click **Open**.
8. Put your first models into it with [Add Files](#pdmAddFilesButton){either:, or with [Add This Document](#pdmAddDocumentButton) for the one that is open|}.

![The window Connect to a Vault for a vault in Google Drive, with the client file, a name and the folder for the copies.](images/pdm-drive-connect.png)

![The window Vault in Google Drive with a new vault that gets the name Workshop.](images/pdm-drive-vault.png)

[Play the video: make a vault in Google Drive and add the first models](videos/pdm-drive.gif)

**On another computer**, do steps 1 to 6 with the same client file and the same Google account. Choose the vault from the list and click **Open**. There is no address, password or firewall to set up.

### Use a vault in Google Drive on Android {#pdm-drive-android}

Copy the client file for Android to the device first, for example with a USB cable. Do not mail it.

**On a tablet:**

1. {either:In Tablet mode, tap the name of the document at the top left, then **Spark Vault**, then **Connect**|Open Spark Vault and tap **Connect**}.
2. Choose **In Google Drive** and the client file for Android. Type your name and tap **Connect**.
3. {app} shows a code. Tap **Open Google's Page**, sign in with the same Google account as on the computer, and give the code there. You can also open `www.google.com/device` on another device.
4. Go back to {app}. Choose the vault and tap **Open**.

![The window Sign In at Google with a code and the button Open Google's Page.](images/pdm-drive-code.png)

Then [work on the files](#pdm-tablet) as with a server.

**On a phone:**

1. {either:On the start screen of Spark Designer, tap **Open from Spark Vault**, then|Open Spark Vault and tap} **Google Drive**.
2. Tap **Choose the Google Client File** and choose the file for Android. Then tap **Connect**.
3. Tap **Open Google's Page**, sign in with the same Google account, and give the code that {app} shows.
4. Go back to {app}. If you have several vaults, choose one. Tap a model or a drawing to look at it{either:| in Spark Designer}.

![Three screens of a phone: choosing Google Drive, the code for Google's page, and the files of the vault.](images/pdm-drive-phone.png)

### Work safely with a vault in Google Drive {#pdm-drive-rules}

- **Check in when you stop.** Other devices only see what is checked in.
- **Check out while you have internet.** You can then work without it, and check in when you are back.
- **Leave the folder of the vault in Google Drive alone.** Do not rename, move or delete anything in it, not even the folder. Use {app} for that.
- **Use the same version of Spark Designer and Spark Vault on all devices.**
- **Keep a second copy elsewhere.** From time to time, select all files in each folder of the vault, click [Get Latest](#pdmGetLatestButton), and copy the folder for the copies to another disk. It holds the newest versions, not the older ones.
- **When you give a device away**, click [Server Info](#pdmServerInfoButton), then **Sign Out of Google**. On a phone, tap **Sign Out**. If a device is lost, take its access back in your Google account, under the programs that are connected to it.

If a part was changed on two devices, only the one that had it checked out can check it in. On the other one, save your work under another name.

### Set up the computer with the vault {#pdm-set-up-desktop}

1. Open the **Spark Vault** tab{either:, at the right end of the ribbon. The [Home page](#home) has it too|}.
2. Click [Connect](#pdmConnectButton).
3. Click **Set Up a Server on This Computer**.
4. Give the vault a name, such as `Workshop`. It cannot be changed later.
5. **Folder of the vault:** choose a new, empty folder on a disk of this computer, such as `C:\Spark Designer Vault`. Do not use a folder that OneDrive or another cloud service copies, or a network drive. On many Windows computers the suggested folder, **Documents**, belongs to OneDrive. A cloud or a green check mark beside the files there shows it.
6. **Folder for the copies:** choose another folder for the files that you work on, such as `C:\Spark Designer Copies`.
7. Choose your user name and a password with at least 8 characters. You are the first administrator. {app} cannot tell you the password later, so write it down in a safe place.
8. Turn on **Let other computers in the network connect** if other computers, tablets or phones will use the vault.
9. Click **Set Up**.

![The window Set Up a Server on This Computer, filled in for a vault with the name Workshop.](images/pdm-set-up.png)

[Play the video: set up a vault and add the first part](videos/pdm-set-up.gif)

If Windows asks whether `spark3d-pdm-server` may use the network, allow it for **private networks**. If you clicked it away, search for **Allow an app through Windows Firewall** in the Start menu, click **Change settings** and then **Allow another app**, and choose `spark3d-pdm-server.exe` in the folder of {app}. That is `%LOCALAPPDATA%\Programs\{app}` if you used the installer.

**Put your first files into it:** {either:open a model and click [Add This Document](#pdmAddDocumentButton). [Add Files](#pdmAddFilesButton) takes many files at once|click [Add Files](#pdmAddFilesButton) and choose them. The parts of an assembly come along by themselves}.

### Add the people who may use it {#pdm-add-people}

1. Click [Users](#pdmUsersButton) on the computer with the vault.
2. Click **Add User**, type a name and choose a first password.
3. Choose under **May** what they can do.
4. Give them their name and password. They can change the password with [Server Info](#pdmServerInfoButton), then **Change Password**.

![The window Users of the Vault with two users and what each of them may do.](images/pdm-users.png)

Use a name of their own for each person, so that the vault shows who changed what. One person can use the same name on a computer, a tablet and a phone.

**Find the address:** click [Server Info](#pdmServerInfoButton) on the computer with the vault. It shows the **address for others**, such as `workshop-pc:47820`, and the fingerprint.

![Server Info with the address for others and the fingerprint of the server.](images/pdm-server-info.png)

Tablets and phones often cannot find a computer by its name. They need its number, such as `192.168.1.20`. In Windows, open **Settings > Network & internet**, click **Properties** of your network and read **IPv4 address**. On Linux, type `hostname -I` in a terminal. The router can give the computer another number later. Most routers have a setting that keeps it, called an address reservation.

### Connect another computer {#pdm-connect-desktop}

1. Install {app} and start it. Then open the **Spark Vault** tab and click [Connect](#pdmConnectButton).
2. **Server:** type the address from **Server Info**, such as `workshop-pc` or `192.168.1.20`.
3. Type your user name and password.
4. Choose a folder for the copies on this computer. It must not be a folder that a cloud service or another computer shares.
5. Click **Connect**.
6. The first time, {app} shows the fingerprint of the server. Compare it with the one under **Server Info** on the computer with the vault. Click **Trust This Server** if they are the same.

![The window Connect to a Vault with the address of the server, a user name and the folder for the copies.](images/pdm-connect.png)

![The question whether this is the right server, with its fingerprint.](images/pdm-fingerprint.png)

[Play the video: connect a second computer](videos/pdm-connect.gif)

Then work as described [above](#pdm): check out, change, check in.

[Play the video: check a part out, change it and check it in](videos/pdm-check-in.gif)

### Use the vault on a tablet {#pdm-tablet}

A Windows tablet has the whole program. It can connect to a vault or keep one itself, as on a [desktop computer](#pdm-set-up-desktop). An Android tablet connects to a vault on a computer. It cannot keep one.

1. Put the tablet into the same network as the computer with the vault, for example the same Wi-Fi.
2. In Tablet mode, tap the name of the document at the top left, then **Spark Vault**.
3. Tap **Connect**. Type the number of the computer with the vault, such as `192.168.1.20`, then your user name and password. [Add the people who may use it](#pdm-add-people) says where to find the number.
4. The first time, compare the fingerprint with the one under **Server Info** on the computer with the vault, and tap **Trust This Server**.

![The menu of the document in Tablet mode with the entry Spark Vault.](images/pdm-tablet-menu.png)

![The vault in Tablet mode, with large buttons for Connect, Open, Check Out and Check In above the files.](images/pdm-tablet.png)

**To work on a file:** tap it, then **Check Out**, then **Open**. Change the model and save it. Tap **Spark Vault** again, then the file and **Check In**. **Back to Model** closes the vault without leaving it.

**Add This** puts the open model into the vault. **More** has the other commands, such as **Release**, **Get Version** and **Server Info**.

**To see what a button does,** press and hold it, or rest a mouse or pen on it. The description leads to this manual, and its microphone takes a question.

[Play the video: open a part from the vault on a tablet](videos/pdm-tablet.gif)

On Android, the copies are inside the app. Removing the app deletes them, so check your work in first. Working without the network is possible with files that are already on the tablet. Check them in when you are back.

### Look at the vault on an Android phone {#pdm-phone}

A phone shows models and drawings from the vault. It cannot check files out or change them. An administrator can give the user the role **View and get files** under [Users](#pdmUsersButton).

1. Put the phone into the same Wi-Fi as the computer with the vault, or connect it through your VPN.
2. On the start screen of Spark Designer, tap **Open from Spark Vault**.
3. Type the number of the computer with the vault, such as `192.168.1.20`, then your user name and password, and tap **Connect**.
4. The first time, compare the fingerprint and tap **Trust This Server**.
5. Tap a folder to open it, or type a name into the search field. Tap a model or a drawing to look at it. The parts of an assembly come with it.

![Three screens of a phone: the start screen with Open from Spark Vault, signing in, and comparing the fingerprint.](images/pdm-phone.png)

![Three screens of a phone: the files of the vault, an assembly and a drawing.](images/pdm-phone-open.png)

[Play the video: open an assembly and a drawing on a phone](videos/pdm-phone.gif)

The phone does not store your password, so it asks again after each start. It keeps the last models for a while, so that they also open without a connection. See [Spark Designer on a phone](#phone) for the tools.

**Without the app**, or for someone who has no name in the vault, use [Share View](#pdmShareViewButton). It makes a link that shows one model in the web browser of any phone, tablet or computer in your network.

### Open the vault in a web browser {#pdm-browser}

Everyone with a user name can open the vault in a web browser, also on an iPhone, an iPad or a Mac. Nothing has to be installed.

1. An administrator turns on **Users may open the vault in a web browser** under [Vault Settings](#pdmVaultSettingsButton). It is off at first.
2. On the other device, type the address of the server into the browser, with `https://` in front and the port behind, such as `https://192.168.1.20:47820`. [Server Info](#pdmServerInfoButton) shows it on the computer with the vault.
3. The first time, the browser warns that it does not know the certificate, because the server made it itself. Compare its SHA-256 fingerprint with the one under **Server Info**, then choose to go on.
4. Sign in with your user name and password.

You see the folders, files and their pictures, properties, versions, parts lists and [files for production](#pdmProductionButton), and can download them. You can write comments, send files to review, and approve or release files and [change orders](#pdmOrdersButton), as far as your rights go. **My Tasks** shows what waits for you.

Checking files in and out, settings and users need Spark Designer or Spark Vault. The PDF, DXF and STEP files of a release are made once the person who released it opens the vault there. A vault in Google Drive has no server, so it does not open in a browser.

Click **Sign Out** on a computer that others use. Closing the tab signs you out too.

### Connect a business system {#pdm-business}

A program for purchasing, stock or planning (ERP) can read the vault: released files, parts lists, suppliers, costs, and the PDF, DXF and STEP files. It can also store suppliers and costs in the [items](#pdmItemsButton) of the vault. This needs a Spark Vault server.

The folder `addon-kit/vault` beside Spark Designer has a description of all commands for the person who writes the connection, a file for Python, and a sample that writes a table of what was released since the last time.

Give the program a user name of its own under [Users](#pdmUsersButton), so that you see what it did and can turn it off. Such a program needs no web page and no change in your router.

### Keep the server running {#pdm-keep-running}

A vault for you alone needs nothing: its server starts by itself, and stops when it was not used for 10 minutes.

The server for others runs until the computer is turned off. It starts again when someone connects on that same computer. To have it always there, let the computer start it.

**On Windows:**

1. Set the computer to stay awake, under **Settings > System > Power**.
2. Open **Task Scheduler** from the Start menu and click **Create Task**.
3. **General:** give it a name, and choose **Run whether user is logged on or not**.
4. **Triggers:** click **New** and choose **At startup**.
5. **Actions:** click **New**. Under **Program/script**, browse to `spark3d-pdm-server.exe` in the folder of {app}. Under **Add arguments**, type `--vault "C:\Spark Designer Vault" --network` with your folder.
6. **Conditions:** turn off **Start the task only if the computer is on AC power** on a laptop.
7. **Settings:** turn off **Stop the task if it runs longer than**.
8. Click **OK**, then right-click the task and choose **Run**.

**On Linux**, with the `.deb` file, write this into `/etc/systemd/system/spark3d-pdm.service`. Put in your folder, and the name of the Linux user who owns it:

```
[Unit]
Description=Spark Designer vault
After=network.target

[Service]
User=owner
ExecStart=/opt/{either:spark-designer|spark-vault}/bin/spark3d-pdm-server --vault "/srv/Spark Designer Vault" --network
Restart=on-failure

[Install]
WantedBy=multi-user.target
```

Then type `sudo systemctl enable --now spark3d-pdm`. If the firewall `ufw` is on, type `sudo ufw allow 47820/tcp` too.

**A computer without a screen** can keep the vault too. Make it with this command, which asks for the password of the administrator:

`spark3d-pdm-server --vault "/srv/Spark Designer Vault" --create "Workshop" --administrator anna`

**From outside your network:** connect through a VPN, for example the one that many routers have. Never open port 47820 to the internet in the router. The server is made for a network where you know the people.

### Back up the vault with a cloud service {#pdm-backup}

A backup is a complete copy of the vault, with every version of every file. Making one works while others use the vault. The folder of a cloud service is a good place, because the copy then also survives a fire, a theft or a broken computer.

1. Install the program of your cloud service on the computer with the vault, and sign in. It makes a folder that it copies to the cloud, such as **OneDrive**, **Google Drive** or **Dropbox**.
2. Make a folder in it, such as `Spark Designer Backups`.
3. In {app} on the computer with the vault, click [Server Info](#pdmServerInfoButton), then **Back Up**.
4. Choose the folder from step 2. {app} makes a folder in it with the name of the vault, the day and the time.
5. Wait until the cloud service has copied everything before you turn the computer off.

![A folder for backups inside the folder of a cloud service, with a backup of the vault Workshop.](images/pdm-backup.png)

[Play the video: back up into the folder of a cloud service](videos/pdm-backup.gif)

**Back Up** is only there on the computer with the vault. Each backup needs as much space as the vault, so delete old ones, but keep more than one.

The backup is not locked with a password. Whoever can open your cloud folder can read the models in it. Do not share that folder.

**Every night by itself, on Windows:** make a second task in **Task Scheduler**, as in [Keep the server running](#pdm-keep-running), with these differences. The trigger is **Daily**. The arguments are `--vault "C:\Spark Designer Vault" --backup "D:\OneDrive\Spark Designer Backups\Nightly"` with your folders. Choose **Run only when user is logged on**, because most cloud services only work then. The first time, the folder must be new or empty. After that, the same folder is brought up to date, which only copies what is new.

**On Linux**, type `crontab -e` and add a line, here for 2 o'clock each night:

`0 2 * * * /opt/{either:spark-designer|spark-vault}/bin/spark3d-pdm-server --vault "/srv/Spark Designer Vault" --backup "$HOME/Dropbox/Spark Designer Backups/Nightly"`

If it says that the backup is not complete, the cloud service was just reading the old one. The next run finishes it.

### Get the vault back from a backup {#pdm-restore}

Try this once before you need it. You then know that your backup works.

1. Let the cloud service bring the whole backup folder to the computer. In OneDrive, right-click it and choose **Always keep on this device**.
2. Stop the server if it still runs, with **Server Info**, then **Stop Server**. Move the damaged vault away.
3. **Copy** the backup folder to the place where the vault was, with the same name as before, such as `C:\Spark Designer Vault`. Never use the folder in the cloud itself.
4. Click [Connect](#pdmConnectButton). **This computer** is still filled in under **Server**. Sign in as before.

**On a new computer**, install {app}, copy the backup to a folder such as `C:\Spark Designer Vault`, and start the server as in [Keep the server running](#pdm-keep-running). Then connect to `localhost`.

The server then has a new fingerprint. Everyone sees **This is not the server that you used before** once. Tell them the new fingerprint from **Server Info**, and that they can trust it. What was checked in after the backup is missing, but the files are still in the folders for the copies. Copy them to another place before you connect.

### When it does not connect {#pdm-problems}

| What you see | What to do |
| --- | --- |
| The server does not answer | Check that the computer with the vault is on and awake, and that both are in the same network. Guest networks often keep devices apart |
| It works with the number, not with the name | Use the number, such as `192.168.1.20` |
| It works on the computer with the vault, but nowhere else | Allow `spark3d-pdm-server` through the firewall, and check that **Let other computers in the network connect** was on. If it was not, start the server with `--network` as in [Keep the server running](#pdm-keep-running) |
| “This is not the server that you used before” | The vault was brought back from a backup, or the address now belongs to another computer. Compare the fingerprint before you trust it |
| The password is refused again and again | After five wrong tries, wait a minute. An administrator can set a new one under [Users](#pdmUsersButton) |
| The administrator lost the password | On the computer with the vault, run `spark3d-pdm-server --vault "C:\Spark Designer Vault" --reset-password name` |
| “Google gives this client no code” | On Android, choose the file of the client with the type **TVs and Limited Input devices** |
| “The Google Drive API is not turned on” | Turn it on, as in step 4 of [Set up a vault in Google Drive](#pdm-drive), and wait a few minutes |
| “Spark Designer was not allowed to keep files in Google Drive” | Connect again, and leave the tick for Google Drive on Google's page |
| “The sign-in at Google has ended” | Connect again. Google ends it when you take the access back, for example |
| There is no vault in the list, but you made one | Sign in with the same Google account, with client files from the same Google project |
| “Your Google Drive is full” | Make room in it. The bin of Google Drive counts too |
| Another program uses the port | Start the server with `--port 47821`, and connect to `workshop-pc:47821` |

### Versions and revisions {#pdm-states}

A **version** is a number that goes up with each check-in. A **revision** is a letter that goes up with each release: A, B, C and so on. The letters I, O, Q, S, X and Z are left out, as on drawings.

| State | What it means |
| --- | --- |
| In Work | The file can be checked out and changed |
| In Review | It is locked while someone looks at it |
| Released | It is approved and locked. [New Revision](#pdmNewRevisionButton) opens it again under the next letter |
| Obsolete | It should no longer be used |

An assembly can only be released when its parts are released, or together with them. From then on it keeps exactly these versions of its parts. While it is in work, [Part Versions](#pdmPartVersionsButton) sets which ones it takes.

An assembly can't contain itself, not even through other assemblies. The vault refuses a check-in that would do this, and names the files.

Each user has one of four roles: view and get files, change files, change and release files, or do everything.

#### Connect {#pdmConnectButton pdmTouchConnect icon=pdm-connect}

Opens a vault in Google Drive or on a server, or sets up a new one.

See [Set up a vault](#pdm-set-up). {app} remembers the place and your name. It asks for the password of a server each time, but keeps the sign-in at Google in the password store of your computer.

#### Users {#pdmUsersButton icon=pdm-users}

Adds people to the vault, and sets what each of them may do.

Only administrators can use it, and only with a Spark Vault server. Turn off **Can sign in** for someone who has left: their name stays in the history.

#### Server Info {#pdmServerInfoButton icon=pdm-server-info}

Shows where the vault is and where your copies are, with the address and fingerprint of a server.

You can disconnect here, sign out of Google, or change your password on a server. For a vault on this computer, you can back it up and stop its server.

#### Storage {#pdmStorageButton icon=pdm-storage}

Checks whether the files in the vault are all there and undamaged, and deletes uploads that nothing uses.

- **Check Now** compares every stored file with its checksum. A Spark Vault server also does this by itself while it runs, for each file once a month. With Google Drive, the list is checked each time you open it.
- **Repair from This Computer** sends a file again when your copy still has the right contents.
- **Repair from Backup** does the same with the folder of a [backup](#pdmServerInfoButton). It is only there with a Spark Vault server.
- **Clean Up** deletes uploads that no version uses, for example after a check-in that was interrupted. They must be 7 days old. All versions stay, and so do the files under **Deleted Files**.

Only administrators can use it. In a Google Drive vault, everyone can.

#### Vault Settings {#pdmVaultSettingsButton icon=pdm-vault-settings}

Sets what holds for everyone in the vault.

- **Give each new part and assembly a part number** turns on numbers that the vault counts itself. In the pattern, each `#` stands for a digit: `P-#####` makes P-00001, P-00002 and so on. **Next number** is where it goes on. A new file gets its number when you add it or check it in, also for the parts inside it. A part that has a number keeps it, and no number is given twice.
- **Files that each release makes** chooses the [files for production](#pdmProductionButton).
- **Whose computer makes them** can name one user in place of the person who releases. Sign in with that name on a computer of its own and leave Spark Designer or Spark Vault open there. It makes the files of all releases a short time after each one. The user needs the right to release files. If the name can no longer sign in, each computer makes the files of its own releases again.
- **Someone else approves** stops people from approving their own work. Nobody can approve a file whose latest version they made, or a [change order](#pdmOrdersButton) that they started or sent to review. This needs at least two people who may release files. In a Google Drive vault, it goes by the name that each person signs in with.
- **All comments on the files are marked as done** refuses a release while a [comment](#pdmCommentsButton) is open.
- **Users may open the vault in a web browser** turns on the [pages of the vault](#pdm-browser). It is only there with a Spark Vault server.
- **More Patterns and States** opens a window with two lists:
  - **Patterns for some files only**, for example `A-#####` for assemblies, or `M-####` for the parts in one folder. The first line that fits a new file counts. All other files get the usual pattern.
  - **States with names of your own**, such as "Waiting for a Quote". Choose the usual state that each one works like, and who may set it. [Own State](#pdmOwnStateButton) gives them to files.

Only administrators can use it. In a Google Drive vault, everyone can. After someone changes a Google Drive vault with this version of Spark Designer, everyone needs this version or a newer one to open it.

#### Folder Rights {#pdmFolderRightsButton icon=pdm-folder-rights}

Sets who may see, change or release the files of one folder and all folders in it.

Choose the folder at the left first. Each choice counts at once:

- **Everyone else** is for all users that have no choice of their own here.
- **No access** hides the files everywhere, also in searches. An assembly that uses hidden files still opens its parts list, but without their names, and it cannot be opened itself.
- The other choices are the same as under [Users](#pdmUsersButton). They count in place of the one for the whole vault, so a user can have more or less rights in a folder.

A folder without choices is like the folder around it. Administrators may do everything everywhere, and only they can set rights. In a Google Drive vault, everyone can do everything, so there are no rights to set.

#### Archive {#pdmArchiveButton icon=pdm-archive}

Puts the folder of a finished project away, or brings it back.

Choose the folder at the left and click **Archive**. It moves to **Archive** at the left, with all folders in it. Its files can still be opened, also as parts of other assemblies, but nobody can change them, and searches leave them out. [Same Shape](#pdmSameShapeButton) still finds them.

A folder cannot be archived while a file in it is checked out or in an open [change order](#pdmOrdersButton). To bring it back, choose it under **Archive** and click **Archive** again. This needs the right to release files.

#### Share View {#pdmShareViewButton icon=pdm-share-view}

Makes a link that shows the open model in a web browser, as the 3D view shows it now.

Others can turn it, hide parts, draw on it and write comments, without Spark Designer and without a password. The link works for everyone who reaches your Spark Vault server.

#### Shared Views {#pdmSharedViewsButton icon=pdm-shared-views}

Lists the views that are shared, with their links and comments. **Delete** ends sharing at once and removes the model and the comments from the server for good.

A view whose time is over can no longer be opened. The server deletes it with its comments 30 days later. The one who shared it, or an administrator, can delete it here before that. The files in the vault stay.

#### Add This Document {#pdmAddDocumentButton pdmTouchAdd icon=pdm-add-document}

Puts the open document into the vault, with all parts that it uses. A presentation takes its model along.

Choose the folder of the vault at the left first.

**A document that was never saved** goes straight into the vault. Type its name and what is new, and click **Save**. No other copy is made.

**A document that is saved already** is copied into the vault. A list shows every file that will be added. From then on you work on the copy, and the file that you started from stays where it was, unchanged.

A new assembly that uses parts from outside the vault is saved in a folder of yours first. After that, it is copied into the vault together with its parts.

#### Add Files {#pdmAddFilesButton icon=pdm-add-files}

Puts files from this computer into the vault, with all parts that they use.

Any kind of file can be added, such as a PDF or a STEP file. {either:Spark Designer only knows the parts of its own documents|Spark Vault only knows the parts of files from Spark Designer, and the model of a work instruction from {instructor}}.

#### New Folder {#pdmNewFolderButton icon=pdm-new-folder}

Makes a folder inside the folder that is selected at the left.

#### Check Out {#pdmCheckOutButton pdmTouchCheckOut icon=pdm-check-out}

Reserves files for you and gets their newest version, so that you can change them.

Others can still open the last version, but not change it. Files that are not checked out are read-only on your computer.

#### Check In {#pdmCheckInButton pdmTouchCheckIn icon=pdm-check-in}

Stores your changes as a new version, and lets others change the files again.

{either:The open document is saved first|Save and close the file in its program first}. Other parts of an assembly that you have checked out are listed too, and you can leave them out. Turn on **Keep the files checked out** to store a version and go on working. A file that you didn't change gets no new version, and its comment isn't kept. {app} names such files afterwards.

#### Undo Check-Out {#pdmUndoCheckOutButton pdmTouchUndo icon=pdm-undo-check-out}

Gives files back without a new version. Your changes since the check-out are lost.

An administrator can also do this for files that someone else has checked out.

#### Get Latest {#pdmGetLatestButton pdmTouchLatest icon=pdm-get-latest}

Brings the newest version of files to this computer, with all the parts they use.

Files that you changed on this computer stay as they are.

#### Get Version {#pdmGetVersionButton icon=pdm-get-version}

Brings an older version of a file to this computer, with its parts as they were then.

The vault does not change. **Get Latest** brings the newest version back.

#### Open {#pdmOpenButton pdmTouchOpen icon=pdm-open}

Gets the newest version of the file and opens it{either:| in Spark Designer or {instructor}}. You can also double-click the file.

For a file that {either:Spark Designer cannot read|neither of them can read}, its folder opens instead.

#### Place in Assembly {#pdmPlaceButton icon=pdm-place}

Places the selected part into the open document, like Place Component.

#### Parts List {#pdmPartsListButton icon=pdm-parts-list}

Lists all parts of the selected assembly at all levels, with how many it needs of each.

**Levels** shows what is inside each assembly. **Totals** has each part once, with its quantity in the whole assembly, and **Export** saves it for Excel or another spreadsheet. Standard parts, such as screws, are listed too. Suppressed parts count as 0.

A question mark stands for a file that an older version of Spark Designer checked in. {app} counts its parts when someone who may change files opens its **Parts List**.

**Compare Versions** shows which parts are new, gone, or there in another quantity or version. Choose the two versions of the assembly at the top. It starts with the last released version and the newest one.

#### Manufacturing List {#pdmManufacturingButton icon=pdm-manufacturing}

Lists what the workshop makes and buys for the selected assembly, with suppliers and costs.

It starts with the parts of the design. Select a line under **Levels** to change the list without changing the design:

- **Edit Item** enters the supplier, the cost and more for the part number. See [Items](#pdmItemsButton).
- **Add Part** adds something that the design does not have, such as glue or packaging, to the selected assembly.
- **Quantity** sets another quantity, for example for spare screws.
- **Leave Out** takes a part off the list. It stays there with a line through it, so that you can bring it back.
- **As in the Design** takes back what you changed about a part.

Changed lines are bold. They belong to the part number of the assembly, so they stay when the design gets a new version. The assembly and the part both need a part number.

The parts of an assembly that you buy are not listed, because they come with it. Below the list is the cost of one whole assembly. An assembly that you make costs its own cost, such as the work, plus that of its parts. **Totals** has each part once, and **Export** saves the list that you see for Excel.

#### Items {#pdmItemsButton icon=pdm-items}

Shows who sells each part number, what it costs, and whether you make or buy it.

Click **New** for an item. It needs no file, so glue, paint and packaging can be items too. When the vault gives part numbers, leave the number empty to get the next one. Select several items and click **Edit** to change them together: what you leave empty stays as it is.

A file with the same part number uses the item in the [Manufacturing List](#pdmManufacturingButton). Without an item, the list takes the **Description**, **Vendor** and **Cost** that you entered as [properties](#pdmEditPropertiesButton) of the file. Costs in different currencies are added up separately.

#### Where Used {#pdmWhereUsedButton icon=pdm-where-used}

Lists every assembly that the selected file ends up in, at all levels.

Use it before you change a part, to see what the change reaches. Assemblies in bold under **All Assemblies** are not part of any other. An older version of an assembly is listed only where something still uses it.

#### Part Versions {#pdmPartVersionsButton icon=pdm-part-versions}

Sets which version of each part the selected assembly takes while it is in work.

1. Select an assembly that is in work.
2. Click **Part Versions**, and choose for each part:
   - **Newest** takes every new version. This is how all parts start.
   - **Newest released** waits until a new version is released.
   - **Always version** keeps one version, whatever happens to the part.
3. Click **Apply**, then [Get Latest](#pdmGetLatestButton).

A released assembly keeps the exact versions that it was released with. The **Uses** tab shows this as "Fixed by the release".

#### Release {#pdmReleaseButton icon=pdm-release}

Approves files for production and locks them.

This needs the right to release files. See [Versions and revisions](#pdm-states). A release also makes [PDF, DXF and STEP files](#pdmProductionButton).

#### New Revision {#pdmNewRevisionButton icon=pdm-new-revision}

Opens released files for changes again, under the next revision letter.

The released version stays in the vault.

#### Send to Review {#pdmToReviewButton icon=pdm-to-review}

Locks files while someone checks them before the release.

#### Back to Work {#pdmToWorkButton icon=pdm-to-work}

Ends the review without a release, so that the files can be changed.

#### Make Obsolete {#pdmObsoleteButton icon=pdm-obsolete}

Marks files that should no longer be used. They stay in the vault.

#### Production Files {#pdmProductionButton icon=pdm-production}

Shows the PDF, DXF and STEP files that were made when a file was released.

A drawing gives a PDF file with all its sheets and a DXF file for each sheet. A part or an assembly gives a STEP file. A file with several parts and drawings in it gives files of each of them. The names end with the revision, such as `Bracket Rev A.step`, and the title block shows it too, unless the drawing has a revision of its own.

The files show the parts in the versions that belong to the release, not older copies that an assembly keeps. When a part is missing, or a constraint no longer works with its new shape, no file is made and this window says why. Correct the assembly, and release a new revision.

- **Open** shows a file in the program that your computer uses for it.
- **Save As** saves one file, and **Save All** saves all files of the newest release to a folder.
- **Make Again** makes the files of the newest release once more, also for a file that was released before the vault did this.

The computer that releases a file makes its files in the background. If you close the program before they are done, it goes on when you connect again. An administrator chooses the kinds under [Vault Settings](#pdmVaultSettingsButton).

#### Comments {#pdmCommentsButton icon=pdm-comments}

Shows what people wrote about a file, beside a picture of it.

1. Select a file, and click **Comments**.
2. Choose the version, and for a drawing the sheet, or for a model the side to look at.
3. To show what you mean, click **Draw** and draw on the picture. **Take Back Line** removes the last line.
4. Type your comment, and click **Add Comment**.

Click a comment in the list to see the version that it is about and what was drawn. **Mark as Done** closes a comment, and **Open Again** opens it. Comments stay in the vault, also for old versions. Everyone who can sign in may write them.

#### What Changed {#pdmWhatChangedButton icon=pdm-what-changed}

Shows in color what is different between two versions of a part or an assembly.

1. Select a file that has more than one version, and click **What Changed**.
2. Choose the two versions. It starts with the last released version and the newest one.
3. Drag in the picture to turn the model. Turn the mouse wheel or pinch to enlarge it, and drag with the right mouse button to move it. Double-click it, or click **Show All**, to see all of it again.

Green was added and red was taken away. The rest is gray, and changes inside the model show through it. Click a body in the list to see only what changed there. Below are the sizes and features that changed. **Show** switches between the changes, the version before and the version after.

The same window opens from [Comments](#pdmCommentsButton) for the version on show, and from a [change order](#pdmOrdersButton) for the selected file. For the parts that came, went or changed in an assembly, see also the page **Compare Versions** of the [Parts List](#pdmPartsListButton).

#### Waiting for You {#pdmWaitingButton pdmWaitingCount icon=pdm-waiting}

Lists what goes on in the vault only when you do something.

These are files and change orders that you can approve or release, your change orders that came back from the review, and open comments on files that you changed last.

Select a line and click **Show** to go on with it. While something waits, a button above the list shows how much it is, and Spark Vault tells you when something new comes.

#### E-Mail Notices {#pdmMailButton icon=pdm-mail}

Sends you an e-mail when something in the vault waits for you.

Type your e-mail address and click **Save My Address**. From then on, you get a message within a few minutes when something new comes into [Waiting for You](#pdmWaitingButton). Several things that come at the same time are in one message. To end the messages, delete the address and save again.

This needs a Spark Vault server, and an administrator turns it on first in the same window:

1. Get an e-mail account that the server can send with. Best is one of its own, not the one of a person.
2. Turn on **This server sends e-mail**. Enter the mail server, the kind of encryption, the user name, the password and the sender's address. Your mail provider lists these under "SMTP" or "outgoing mail".
3. Click **Save Account**. Then save your own address and click **Send a Test**.

Some providers, such as Gmail, want an app password, which you make in the settings of the account, in place of its usual one. Others no longer let programs sign in with a password at all. Then use another account.

The messages name files, change orders, people and comments, and they pass through your mail provider. Turn on **Leave out names and comments** to say only that something waits. The connection to the mail server is always encrypted. The server keeps the password and the addresses in the file `mail.json` in the folder of the vault, which only the user account of the server can read. They are not in a [backup](#pdm-backup), so enter them again after you bring a vault back from one.

#### Own State {#pdmOwnStateButton icon=pdm-own-state}

Gives files a state that your vault has besides the usual ones, such as "Waiting for a Quote".

An administrator adds these states under [Vault Settings](#pdmVaultSettingsButton). Each works like one of the usual states: a file in a state that works like Released is locked like any released file, and the same rules hold for getting there. The list of files shows the name of your state. It goes away when the file gets another state, or when you choose **None, only the usual state**.

#### Change Orders {#pdmOrdersButton icon=pdm-orders}

Reviews, approves and releases several files as one change.

1. Select the files that change, and click **Change Orders**.
2. Click **New**, and type a title and the reason. **Add the selected files** puts the files that you selected into the order at once.
3. To add files to an order that you made before, click **Add Selected Files**. The files must be in work, so click [New Revision](#pdmNewRevisionButton) first for a released one. **Make Selected Files Obsolete** adds released files that should no longer be used.
4. Look at **Affected Assemblies**. It lists every assembly that uses the files, also through other assemblies.
5. For an assembly that holds the old version, select it and click **Keep Old Version**, or add the assembly to the order.
6. Open **Checks** to see what is still missing in the files, and click **Send to Review**. The files are locked from then on.
7. Someone who may release files clicks **Approve**, then **Release**. All files are released together.

| What happens | What it means |
| --- | --- |
| In this order too | The assembly is released together with the file |
| Takes the new version | The assembly is in work and follows the newest version |
| Holds the old version: decide | The assembly was released with the old version, or always takes the same one. The order can't be approved until you decide |
| Keeps the old version | You decided that the old version is still right |
| Still uses the obsolete part | The assembly is in work. Let it use another part first |

When a new assembly uses one of the files after the review began, the order can't be released. Click **Back to Draft** and send it to review again, so that the reviewers see it.

A file can be in one open order at a time, and can't be released, revised or deleted outside it. **Cancel Order** sets the files free. **Release** still releases a single file without an order.

**What Changed** shows the selected file beside its last released version, [in color](#pdmWhatChangedButton).

**Checks** looks through the files of the order when you open the page:

- bodies without a material, damaged bodies, surfaces and features with errors
- parts of an assembly that overlap. Screws in their threads and pairs that you accepted in [Interference](#interferenceButton) are left out
- sketches that are open and that nothing uses
- drawings that miss a file or have nothing on them
- the [Model Rules](#modelRulesButton) that are set on your computer, such as the smallest hole

The findings are a help and stop nobody. The questions of **Send to Review**, **Approve** and **Release** repeat how many there are. They are not stored, so everyone who opens the page gets them for the versions as they are now.

**Record** shows who did what, when and why, with the versions before and after. Nobody can change it in {app}. If someone changes it with another program, a warning appears.

#### Branches {#pdmBranchesButton icon=pdm-branches}

Tries out a change beside the main version. Later you take it over, or drop it.

1. Select an assembly or parts, and click **Branches**.
2. Click **New from Selected Files** and type a name. The branch gets the files with all their parts.
3. Click **Show in Vault**. The files of the branch are in the folder `Branches`, below its name. Check them out, change them and check them in as always. An assembly in the branch uses the parts in the branch.
4. When the change is good, check everything in, click **Branches**, then **Take Over**. Each file that changed becomes the newest version of the main file, and new files are added.

To use another part of the main version in the branch, select it, click **Branches**, then **Add Selected Files**. Place the one in the branch, not the main one. {app} refuses to take over an assembly that uses files outside the branch, or parts with another name or folder than in the main version, because it would not find them there.

**Drop** ends the branch without a change to the main version. Its files go to **Deleted Files**.

| When taken over | What it means |
| --- | --- |
| Main version stays | The branch did not change this file |
| New version from the branch | Only the branch changed this file |
| New file | The file was made in the branch |
| Both changed: choose one | The main version changed after the branch began. Select the file, and click **Use from Branch** or **Keep Main Version**. {app} can't mix two models |
| Main file was deleted: choose | Restore it first to use the one from the branch, or click **Keep Main Version** |

Main files must be in work, and not checked out. Either the whole branch is taken over or nothing. New names, moved files and [Part Versions](#pdmPartVersionsButton) that you set in the branch are not taken over.

Files in a branch can't be released. Take the branch over first. The contents of a file are stored only once, so a branch needs hardly any space until you change something.

#### Copy Design {#pdmCopyDesignButton icon=pdm-copy-design}

Makes a new design from an old one: an assembly with its parts, and with the drawings and presentations of all of them.

1. Select an assembly, and click **Copy Design**.
2. Type the **New folder**. Parts in folders below the assembly go into the same folders there.
3. To change the names, fill in **Find in the names** and **Replace with**. Double-click a name in the list to change only that one.
4. Clear the check mark of each file that both designs should use, such as a bought part. Checking a part also checks the assemblies above it.
5. Click **Copy**.

The copies are in work and begin with version 1 and revision A. Their part numbers are empty, or new ones when the vault [gives numbers](#pdmVaultSettingsButton). The old design stays as it is, and changes of one design never reach the other, except in the files that both use.

#### Find {#pdmFindButton icon=pdm-find}

Looks for files in the whole vault, and shows them in the list.

1. Click **Find**.
2. Fill in what you know: words, the type, the state, who changed the file last or has it checked out, and how long ago it changed. Everything that you fill in has to fit.
3. Under **Property**, choose up to three properties, such as Vendor or Cost. **Is at least** and **is at most** compare numbers. **Is empty** finds files where a property is missing.
4. The number of files below shows at once how many fit. Click **Find**.

To use a search again, type a name in **Save as** and click **Save**. It is then in the list at the left, and a click shows the files that fit now. Saved searches stay on this computer.

Files that an older version checked in only have their part number, title and material in the vault. The other properties follow when the file changes the next time.

#### Same Shape {#pdmSameShapeButton icon=pdm-same-shape}

Finds parts that are in the vault already, before you draw or buy them again.

- With a part selected, it lists the files with a similar shape, also when they are larger, smaller, turned or mirrored. **Show from** sets how similar they have to be.
- With no file selected, it lists all parts that are in the vault more than once in the same size.

**Show in the List** shows the selected files, or all of them, in the list of the vault. The first search in a large vault takes a while, because it looks at every part once. Assemblies are not compared.

#### Edit Properties {#pdmEditPropertiesButton icon=pdm-edit-properties}

Changes the part number, title, vendor, cost and other properties of many files at once.

1. Select the files, and click **Edit Properties**.
2. Click a cell and type. To give all files the same text, choose the property at the top, type the text and click **Fill In**. Type another name there for a property of your own. With cells of several files selected, only those files get the text.
3. Texts in bold are new. Type a comment, and click **Save**.

Each file that changes gets a new version, and title blocks and parts lists show the new texts. Files that you have checked out are changed on this computer, and go into the vault when you check them in. Files that are released, or that someone else has checked out, can't be changed.

#### Rename {#pdmRenameButton icon=pdm-rename}

Renames the selected file, or the folder at the left when no file is selected.

Assemblies and drawings that use the file find it under its new name, also the released ones and all older versions. They get no new version for it. Your copies on this computer follow at once, and those of others with the next [Get Latest](#pdmGetLatestButton).

A file that is checked out keeps its name until it is checked in, and so does a file that a checked-out assembly or drawing uses. A released file gets a new name in its next revision.

#### Move {#pdmMoveButton icon=pdm-move}

Moves a file to another folder of the vault.

Assemblies and drawings find the file in its new folder, as after [Rename](#pdmRenameButton). The same rules apply.

#### Refresh {#pdmRefreshButton icon=pdm-refresh}

Reads the vault again. {app} also does this by itself when someone changes something.

#### Delete {#pdmDeleteButton icon=pdm-delete}

Deletes the selected files, or the empty folder at the left when no file is selected.

Nothing is lost: all versions stay under **Deleted Files**, and [Restore](#pdmRestoreButton) brings them back.

#### Restore {#pdmRestoreButton icon=pdm-restore}

Brings a deleted file back. Select it under Deleted Files first.

#### Roll Back {#pdmRollBackButton icon=pdm-roll-back}

Makes a new version that is the same as an older one.

The versions in between stay in the vault.

#### More {#pdmTouchMore icon=pdm-server-info}

Opens the other commands of the vault in Tablet mode, such as Release, Get Version, Share View and Server Info.

#### Back to Model {#pdmTouchClose icon=home-view}

Closes the vault in Tablet mode and shows the model again. You stay connected.

### Work instructions in the vault {#work-instructions}

A work instruction made with {instructor} (`.winst`) stays a file of its own in the vault, and {app} knows which model it was made from.

- **When you add an instruction,** its assembly goes into the vault with it, unless it is there already.
- **Select the assembly** and open the tab **Instructions** below the list of files. It lists every instruction for it. Double-click one to {either:get it. Spark Vault as a [program of its own](#spark-vault-app) opens it in {instructor}|open it in {instructor}}.
- **Made from version** says which version of the assembly the instruction shows. When the assembly has a newer one, the number is bold: look whether the instruction is still right.
- **Rename or move** either file as you like. The instruction still finds its assembly.

An instruction holds its own copy of the model, so it also opens when the assembly is missing. The vault treats it like a drawing of the assembly: to release it, release the assembly first or together with it, and an assembly that an instruction uses cannot be deleted.

Use this version of Spark Designer and Spark Vault on all devices. An older one does not see the link when it checks an instruction in.

### Spark Vault as a program of its own {#spark-vault-app}

Spark Vault is also a program of its own, for people who work with files from a vault without Spark Designer open. It opens each file in Spark Designer or in {instructor}, the program for work instructions.

It has the same commands and works with the same vaults as the **Spark Vault** tab, which stays in Spark Designer. On one computer both use the same connection and the same folder with copies. A file that you check out in one of them is checked out in the other too.

It has a manual of its own: click **Manual** on its **View** tab. **About** beside it lists the open source software in it.

**Install it:** it has a download of its own.

- **Windows:** open the file that starts with `Spark-Vault` and ends in `-setup.exe`. It needs no administrator rights.
- **Linux:** install the file that starts with `Spark-Vault` [in the same way as Spark Designer](#start-program), then start Spark Vault from the menu.
- **Android:** open the `.apk` file that starts with `Spark-Vault`. Spark Designer has to be on the device too, because it shows the files.

**Open a file:**

1. Click [Connect](#pdmConnectButton). Next time, Spark Vault connects by itself.
2. To change a file, select it and click [Check Out](#pdmCheckOutButton).
3. Double-click the file, or click [Open](#pdmOpenButton). Work instructions (`.winst`) open in {instructor} and all others in Spark Designer. If only one of the two programs is installed, models open in that one.
4. Save the file there and close it. Then click [Check In](#pdmCheckInButton) in Spark Vault.

**Save and close first:** Spark Vault cannot see changes that are not saved yet in the window of another program. A file that you opened without checking it out is read-only, so save changes to it under another name.

**If a program is not found:** Spark Vault asks where it is and remembers the answer. The **View** tab changes it later.

**On a tablet:** a part that you checked out can be changed in Spark Designer and saved, and then checked in here. An assembly goes to Spark Designer as a copy with all its parts, to look at. To change it, use the vault [inside Spark Designer](#pdm-tablet). **On a phone,** you can find and look at files, but not change them. There is no Android app of {instructor} yet.

**Light or dark:** on a computer, open the **View** tab and click **Light** or **Dark**. Spark Designer on the same computer has the same colors after its next start. On a tablet, tap **More**, then **Dark Colors**. On a phone, tap the moon at the top right, and the sun to go back.

#### Dark Colors {#vaultDarkButton icon=dark-theme}

Shows Spark Vault in dark colors on a tablet or phone. Choose it again to go back to light colors. Spark Vault remembers the choice.

#### Open in Spark Designer {#openInSpark3dButton icon=part}

Gets the selected file with its parts from the vault and opens it in Spark Designer.

Spark Designer opens parts, assemblies, drawings, presentations and models of other programs, such as STEP. On a computer, the file gets a tab in the window of Spark Designer that is open. A new window opens when there is none, or when it waits for an answer.

#### Open in {instructor} {#openInInstructorButton icon=presentation}

Gets the selected file with its parts from the vault and opens it in {instructor}.

{instructor} makes work instructions. It was called Instructor before. It opens its own files (`.winst`), and parts, assemblies, presentations, STEP, IGES and BREP files. It does not open drawings.

#### Open in Spark Build {#openInSparkBuildButton icon=building}

Gets the selected file with its parts from the vault and opens it in Spark Build, the program for buildings.

Spark Build opens the same files as Spark Designer, and buildings of other programs as IFC.

#### Where Spark Designer is {#chooseSpark3dButton icon=part}

Sets which Spark Designer on this computer opens the files of the vault.

You need this only when Spark Vault does not find it, or to use another version.

#### Where Spark Build is {#chooseSparkBuildButton icon=building}

Sets which Spark Build on this computer opens the files of the vault.

You need this only when Spark Vault does not find it, or to use another version.

#### Where {instructor} is {#chooseInstructorButton icon=presentation}

Sets which {instructor} on this computer opens the files of the vault.

You need this only when Spark Vault does not find it, for example because {instructor} was unpacked into a folder and not installed.

## Files {#files}

All files of Spark Designer end in `.SPARK`. They keep everything you make in Spark Designer: the feature history, sketches, parameters, material, drawing, annotations, studies, circuit settings and the settings of the picture. Results of simulations are not saved. [Several documents](#documentTab) can be open at once.

A document also holds the finished bodies. A large part opens faster that way, because Spark Designer does not have to calculate every step of its history again. Assemblies take the bodies from their parts.

The file is packed to save space. It is an ordinary ZIP file: rename a copy to `.zip` to look inside. The document is readable text, and each body is a BREP file that programs such as FreeCAD open. Files from older versions of Spark Designer open as before, and the next save packs them. Older versions of Spark Designer cannot open the files of this one, so update all your devices together.

Saving never leaves half a file behind, even when the computer goes off in the middle. The first time that Spark Designer saves over a file with several documents, it keeps the file from before with `.bak` at the end of its name. Every part of the file has a checksum, so Spark Designer notices damage when it opens it.

### One file for parts, assembly and drawings {#one-file}

One file can hold an assembly with all its parts, their drawings and presentations. Every part in it can be edited like a part with a file of its own.

- **Parts:** [Place](#placeButton) asks whether a part is copied into the file of the assembly or stays linked. New parts that you make in the assembly go into its file.
- **Drawings and presentations** go into the file of the model that they show.
- **Open** on such a file shows its main document. [File Contents](#fileContentsAction) lists the others and opens them, and [Open Part](#openPartButton) opens a part of the assembly.
- **Save** saves all open documents of the file.

**Link a part that several assemblies use**, such as a standard bracket. It keeps its own file and its own revision, and each assembly takes over its changes when you choose [Update Parts](#updateComponentsButton). A copy in a file does not follow the original.

An assembly keeps a copy of its linked parts in its file. It then stays as you saved it when a linked file changes, and can be opened when one is missing. To save space, clear **Keep a copy of linked parts in the file of the assembly** in [Application Options](#optionsButton). The assembly then always shows the newest parts. An assembly in a [Spark Vault](#pdm) does so too, because the vault keeps the versions of all parts. Remember that a file that you send also has the copies in it.

### Revisions in a file {#file-revisions}

Every part and assembly has a revision of its own, also when they share a file. A drawing has the revision of what it shows.

1. When the design is finished, open [File Contents](#fileContentsAction), select the assembly and click **Release**. That releases it with all its parts in the file.
2. Go on working. When you save a change to one part, that part gets the next revision, and so does every assembly around it. All other parts keep theirs.
3. Release again when the change is finished.

The revision goes up once for each release, however often you save and however many parts you change. When you undo a change, the old revision comes back. For example, after a change to the bracket only:

| | Before | After |
| --- | --- | --- |
| Assembly | B | **C** |
| Bracket | A | **B** |
| Shaft | C | C |

An assembly with a linked part gets a new revision when it takes over the changed part, not before. In a [vault](#pdm), [Release](#pdmReleaseButton) does the same for the whole file.

#### File Contents {#fileContentsAction icon=documents}

Lists the parts, assemblies, drawings and presentations in the open file, with their revisions and what they use, also from other files.

- **Open** shows the document in a tab.
- **Rename** changes its name. What uses it still finds it.
- **Delete** takes it out of the file. Nothing in the file may use it any more.
- **Own File** saves it as a file of its own. For a part that other assemblies need too, choose to use that file from now on.
- **Release** keeps its revision, see [Revisions in a file](#file-revisions).
- **Take In Linked Files** copies everything that the file links into it. You can then send this one file.


#### File menu {#fileButton tablet.file icon=folder}

Holds the commands that start, open, save and export a document.

#### New {#newButton file.new icon=new}

Starts a new part, assembly or drawing, or makes a presentation of the current model.

A small window asks for **Metric** or **Inch** dimensions first. It starts with your last choice.

#### New Part {#newPartAction menu.newPart homeNewPart icon=new-part}

Starts an empty document in the **3D Model** tab.

Choose **Metric (millimeters)** or **Inch** in the window that opens. You can change it later with [Document Units](#unitsButton).

#### New Sheet Metal Part {#homeNewSheetMetal icon=sheet-face}

Starts an empty part in the [Sheet Metal](#sheet-metal) tab. It is on the [Home page](#home).

#### New Building {#newBuildingAction menu.newBuilding homeNewBuilding file.new_building icon=building}

Starts a building in a document of its own, on the [Building tab](#building).

Choose empty levels or an example in the panel that opens. To add a building to the open document, use [New Building](#newBuildingButton) on the tab.

#### New Assembly {#newAssemblyAction menu.newAssembly homeNewAssembly icon=new-assembly}

Starts an empty document in the **Assemble** tab.

Choose **Metric (millimeters)** or **Inch** in the window that opens. Parts keep their size, whichever unit they were made in.

#### New Drawing {#newDrawingAction menu.newDrawing homeNewDrawing icon=new-drawing}

Starts a drawing in a tab of its own, with an empty sheet. It can show several parts and assemblies. A window asks for the paper first:

1. Choose metric or inch paper, then a size: A4 to A0, or ANSI A to E.
2. Choose **Landscape** or **Portrait**.
3. Choose the standard, which decides about the projection and the style of the dimensions.
4. Click **Create**.

The size that you chose last is selected the next time. If you have a start template, it comes first as **My template**. [Sheet Setup](#sheetSetupButton) changes all of this later.

Then click [Base View](#baseViewsButton), which starts with the model that was open. A model that has no file yet has to be saved first. The choice of metric or inch is also the unit of the dimensions.

A drawing is saved in the file of the first model that it shows. **Save As** makes a file of its own. See [Models of a drawing](#drawingBrowser).

In Tablet mode, the drawing stays in the document of its model, and its dimensions use the unit of the model.

#### New Presentation {#newPresentationAction menu.newPresentation homeNewPresentation icon=new-presentation}

Makes a presentation of the current model, as with [Save as Presentation](#savePresentationButton). Without a model, it asks for one.

#### Open {#openButton openAction homeOpen file.open icon=open}

Opens a document, drawing or presentation, or a file from another program: a SolidWorks or Inventor part, STEP, IGES, BREP, STL, 3MF, OBJ, PLY or glTF.

All files of Spark Designer end in `.SPARK`, in capital or small letters. What is inside says whether it is a part, an assembly, a drawing or a presentation.

Files from older versions end in `.SPARKS`, `.SPARKD`, `.SPARKP`, `.spark3d`, `.spark3ddraw` or `.spark3dshow`. Spark Designer opens them and gives them the new ending: `bracket.spark3d` becomes `bracket.SPARK`. When a model has that name already, a drawing becomes `bracket Drawing.SPARK`, and a presentation `bracket Presentation.SPARK`. Assemblies, drawings and presentations that use the file still find it. A file keeps its old ending when it cannot be renamed, when there is a file with the new name already, when it is in a Spark Vault, and on tablets when it is outside the app. Older versions of Spark Designer do not open the new endings.

A SolidWorks or Inventor part opens with its steps when Spark Designer can rebuild all of them, see [Parts from SolidWorks and Inventor](#native-parts). Any other file opens without its history. For a mesh, a panel asks how to use it, as in [Import](#importButton). Saving creates a new `.SPARK` file and leaves the original alone.

#### Save {#saveButton saveAction file.save icon=save}

Saves the document. An open sketch is finished first.

If you use a [vault](#pdm), Spark Designer asks where a new document goes. **In the Vault** asks for a name and a folder of the vault, and stores it there as version 1. **In a Folder** saves it anywhere else on your computer.

If the vault is not connected yet, Spark Designer connects first and asks for your password. If the document uses files from outside the vault, choose a folder for it first. Spark Designer then puts it into the vault together with those files.

#### Save As {#saveAsAction file.save_as icon=save-as}

Saves the document under a new name or in another folder.

If you use a [vault](#pdm), choose first whether the copy goes into the vault or into a folder, as with [Save](#saveButton).

#### Save Drawing as File {#saveDrawingAsFileAction icon=save-as}

Copies the drawing inside this document into a drawing file of its own.

The new file opens in its own tab, with all sheets, views and dimensions. The drawing inside the document stays as it is. Delete its sheets if you no longer need it.

#### Several Documents {#documentTab otherDocumentTab icon=documents}

Every open document has a tab at the bottom of the window. Click one to go on with it.

- **New** and **Open** use a new tab. What is open stays open.
- A document keeps its undo steps, its view and its simulation results while you work on another one.
- **View > Side by Side** shows [all of them at once](#sideBySideButton).
- **Ctrl+Tab** and **Ctrl+Shift+Tab**, or **Ctrl+Page Down** and **Ctrl+Page Up**, show the next and the previous document.
- **Open**, at the left of the tabs, lists all open documents, also those whose tabs do not fit into the window.
- **Open Part** shows a part of an assembly in its own tab. **Return** goes back to the assembly and takes over the changed part.

In Tablet mode, only the document that was shown last is available. New and Open replace it there, after asking about unsaved changes.

#### Close {#file.close closeAction closeDocumentTab icon=close-document}

Closes the document and asks about unsaved changes first.

You can also click the **×** on its tab. When you leave Spark Designer, it asks about every document with unsaved changes.

#### Automatic Saving {#automaticSavingAction icon=automatic-saving}

Keeps copies of unsaved changes, so that a crash or a power cut costs only about a minute of work.

Spark Designer makes a copy every minute while the document has unsaved changes, also of an open sketch. Under **File > Automatic Saving** you choose another time or turn it off. The copy is in a folder of its own on this computer. Your files only change when you save.

When Spark Designer starts after a crash, it shows the documents with unsaved changes:

- Each document has a picture, the time of its copy and the place where it was saved.
- **Restore** goes on from the copy. Save the document to keep the changes.
- **Save As** opens the copy and saves it under another name, so that you can compare it with your file.
- **Discard** throws the changes away.
- **Later** asks again at the next start. Such copies are deleted after 30 days, or earlier when all of them together need more than 2 GB.

A copy waits until an open command panel or window is closed. When you save the document or close Spark Designer, its copy is deleted.

#### Crash Reports {#help.crash_reports crashReportsAction icon=crash-reports}

Shows whether there are reports about crashes on this computer, and opens their folder. You find it in the **File** menu and in the search for commands.

A report helps to find the fault that made Spark Designer stop. Spark Designer keeps the last five and never sends them. A report holds a part of the program's memory, which can include names of folders and pieces of your document, so give it only to people you trust. Tablets and phones write no reports.

### New versions of Spark Designer {#updates}

#### Check for Updates {#help.updates updatesAction icon=check-updates}

Looks on GitHub for a newer version and shows what is new in it. You find it in the **File** menu and in the search for commands.

- **Open Download Page** shows the new version on GitHub. Download the file for your system there, close Spark Designer, and install it over the old version.
- The number of a version is its year, its month, and the build in that month: 2027.1.1 is the first build of January 2027. Spark Designer and Spark Vault have the same number. Versions before that were called 0.8.0 and lower.
- When you use Spark Designer from a folder that you unpacked, or as an `.AppImage` file, use the new one in place of the old one.
- **Skip This Version** hides it until the next one comes.
- Once a day, Spark Designer looks by itself after it has started, and a button at the bottom of the window says when there is something new. It sends nothing about you, your computer or your version. GitHub only sees that a computer with your network address asks for the list. You can turn this off in the [Application Options](#optionsButton), on the page **General**.
- **Stable versions** is the usual choice there. **Review versions too** also offers versions that are still being tried out.
- On tablets and phones, install the new version yourself.

### Files from other programs {#formats}

| Format | Ending | Holds | Open and import | Export |
| --- | --- | --- | --- | --- |
| SolidWorks part | .sldprt | Exact solids and their steps, see [Parts from SolidWorks and Inventor](#native-parts) | Yes, on Windows and Linux | No |
| Inventor part | .ipt | Exact solids and their steps, see [Parts from SolidWorks and Inventor](#native-parts) | Yes, on Windows and Linux | No |
| STEP | .step, .stp | Exact solids and surfaces | Yes | Yes |
| IGES | .igs, .iges | Exact surfaces, joined into solids when they are closed | Yes | Yes |
| BREP | .brep, .brp | Exact solids and surfaces of Open CASCADE | Yes | Yes |
| STL | .stl | A mesh without units | Yes | Yes |
| 3MF | .3mf | Meshes for 3D printing, with units | Yes | Yes |
| OBJ | .obj | Meshes without units | Yes | Yes |
| PLY | .ply | A mesh without units, often from a scanner | Yes | Yes |
| glTF | .glb, .gltf | Meshes for the web and for presentations | Yes, unless compressed | .glb |
| Building | .ifc | A building from any BIM program, see [Building tab](#building) | Yes | No |
| OpenRocket design | .ork | A model rocket, see [Rocket tab](#rockets) | Open only | No |
| KiCad board | .kicad_pcb | A circuit board, see [Electronics](#electronics) | Yes, on Windows and Linux | No |

Colors, textures and materials are not imported from mesh files.

From a STEP file, Spark Designer also takes what the file says about each part:

- **Color**: a body has one color. When the faces of a part have several, it gets the one that covers the most of it. Right-click the body in the model browser and choose **Color** to change it.
- **Material**: a name that the [materials](#materialsButton) of Spark Designer have gets their values. Any other name becomes a material with the density of the file and no other values, so choose one from the list before a simulation. Spark Designer names the materials that it left out because the file has no density for them.
- **Annotations**: see [Annotations in STEP files](#annotations-step).

A STEP file has no sketches and features. [Find Features](#findFeaturesButton) can make some from the shape. **Export STEP** writes the colors, the materials and their densities for other programs.

A mesh can be shown, measured as a whole, moved, scaled and exported, and changed with the [mesh commands](#meshCombineButton). Drawings leave it out. Every other command needs a solid: use [Convert to Solid](#meshToSolidButton) first.

### Parts from SolidWorks and Inventor {#native-parts}

Spark Designer opens `.sldprt` and `.ipt` files without those programs. It reads the exact shape and the steps, makes the steps again as its own sketches and features, and compares the result with the shape in the file:

- **Everything matches**: the part opens with all its steps in the model browser, and you can change them like your own. Steps that are switched off in the file or change nothing are left out.
- **A step cannot be rebuilt**, or the result is not the same: the part opens with its exact shape and without steps. Spark Designer names the step and the reason. [Find Features](#findFeaturesButton) can make some features from the shape.

Spark Designer rebuilds extrusions, turned bodies, holes, fillets, chamfers, shells, and mirrored, round and rectangular patterns. In sheet metal parts of SolidWorks, it also rebuilds the first sheet and rectangular walls along its edges. Walls with other outlines, bends along a sketched line, hems, corners, solids converted to sheet metal, sweeps, lofts and surfaces are not rebuilt yet. The constraints in the sketches do not come along.

A window with a **Cancel** button shows while Spark Designer works. A large part can take more than a minute. Assemblies and drawings of these programs do not open: save them as STEP or DXF there. The program `cadmpeg`, which comes with Spark Designer, reads the files. They stay on your computer and are not changed.

### Which file to export {#export}

| You need | Where to click | File |
| --- | --- | --- |
| 3D printing | **File > Export STL** | STL |
| 3D printing with units and separate bodies | **File > Export** | 3MF |
| Another CAD program | **File > Export STEP** | STEP |
| A CAD program that cannot read STEP | **File > Export** | IGES |
| A web page or presentation | **File > Export** | glTF |
| A printed drawing | **Drawing** tab, **Export PDF** | PDF |
| A drawing for another CAD program | **Drawing** tab, **Export DXF** or **Export DWG** | DXF, DWG |
| A flat pattern for cutting | **Sheet Metal** tab, **Export DXF** | DXF |
| Assembly instructions | **Presentation** tab, **Export HTML** or **Export PDF** | HTML or PDF |
| A mesh for simulation | **Simulate** tab, **Export Mesh** | INP for CalculiX, MSH for OpenFOAM |

Exports contain every body in the document, except a flat pattern or a mesh, which is made from one body.

## Tablet mode {#tablet}

Tablet mode is a layout for a touchscreen or pen. The model fills the screen, and the tools are in floating panels. Click the button at the top right corner of the desktop window, or press **Ctrl+Shift+T**. Your model stays the same. Tap **Desktop** to go back.

![Tablet mode with the top face of the plate selected. The tools for a face are listed at the left, and an arrow with a value of 0 mm is on the face.](images/tablet-mode.png)

### Move around and select {#tablet-navigate}

| To do this | Do this |
| --- | --- |
| Select a face or edge | Tap it |
| Select a whole body | Double-tap it, or tap it in **Items** |
| Select a work plane, axis or point | Tap it. **Sketch** then draws on a plane |
| Turn the view | Drag with one finger. The model stays upright |
| Move a part of an assembly | Double-tap it, then drag it with one finger |
| Pan or zoom | Drag or pinch with two fingers |
| See everything, or go to the home view | Tap **Fit** or **Home** |
| Undo or redo | Swipe left or right with three fingers, or tap **Undo** or **Redo** |
| See what an icon does | Press and hold it |

Tap more faces or edges to select them together. Tap one again to take it out, or tap beside the model to clear the selection.

Use a pen for small edges and corners. It hits what its tip points at, while a finger takes the nearest thing under it.

### Change a face, edge or sketch {#tablet-edit}

Tap a face, edge or sketch. The tools that fit appear at the left, and an arrow appears on the model.

- **Drag the arrow** to see the change as you make it. Tap somewhere else to keep it.
- **Type an exact size:** tap the value next to the arrow, type the number and tap **Done**.
- **Use another tool:** tap it in the list, for example Shell, Hole or Chamfer.

When you extrude a sketch that is on a face, outwards adds material and inwards cuts it away.

### Draw a sketch {#tablet-draw}

1. Tap **Sketch**, then a plane. To sketch on a face, tap the face first, then **Sketch** in its list.
2. Choose a tool and draw with a finger or a pen. Once you use a pen, one finger turns the view instead of drawing. **Look at** turns it back to the sketch.
3. Tap **Done** to finish, or **Cancel** to leave without keeping the changes.

**More** in the drawing tools holds the rest of them, such as center rectangles, arc slots, centerlines and equation curves. To trace a 2D print, tap **More**, then **Drawing**, and choose a DXF, SVG or PDF file.

To make a size follow another one, open its **Dimension** panel: select a line and tap **Dimension**, or double-tap a dimension. Every dimension then shows its name, such as `d5`. Tap one to put its name into the panel, type the rest of the formula, such as `/ 2`, and tap **OK**.

Otherwise the tools work as in Desktop mode.

### What is only in Desktop mode {#tablet-differences}

- The [Simulate tab](#simulate).
- The [CAM tab](#cam). The setups stay in the document when you change it in Tablet mode.
- The colored checks of the [Inspect tab](#checks): draft, wall thickness, zebra stripes, edge smoothness, curvature, curvature combs and reflections.
- Drawings with a [file of their own](#drawingBrowser), and documents [side by side](#sideBySideButton).
- **Fly** in the [Aircraft tab](#aircraft). Making and analyzing aircraft works in Tablet mode.
- [Selecting](#select) with a window, **Select Other** and **Select More**, and measuring into a value of a command panel.
- **Show in 3D**, **Check Fin Strength** and **Detailed Airflow** in [Rocket Flight](#rocketFlightButton). The rest of it is in the **More** menu of Tablet mode.

On a Windows tablet or a laptop, tap **Desktop** to use them.

### Make a drawing {#tablet-drawing}

1. Tap **Drawing**, and choose the paper the first time.
2. Tap **Base View**. Drag the view to its place, and tap beside it for each other view you want. Then tap **OK**.
3. Tap a group at the left, such as **Dimensions**, choose a tool and tap the sheet. A message says what to tap next.
4. Tap **Export** at the right for a PDF, DXF or DWG file, or **Done** to go back to the model.

Drag a view, a dimension or a text to move it. Drag beside them to move the sheet. Double-tap something to change it, or tap it and choose **Edit** or **Delete** at the bottom.

To place something exactly, keep the finger down and move it. The sheet shows the result, and lifting the finger puts it there.

The tools are described in [Drawing tab](#drawings).

### Make a photorealistic picture {#tablet-render}

1. Tap **Render** at the top right. The picture is grainy at first and gets clearer by itself.
2. Tap a part in the picture, or choose it from the list under **Part**, then tap a material. Tap beside the model to change all parts. Switch on **Select several parts** to change more than one at once.
3. Choose the light under **Lighting**, and what is around the model under **Background**.
4. Tap **Picture**, choose the size and the quality, then tap **Save Picture**.
5. Tap **Done** to go back to the model.

Drag with one finger to turn the camera. Move and pinch with two fingers to pan and zoom. Tap the open panel's icon again to close the panel and see a larger picture.

The settings are the same as in Desktop mode, and are described in [Render tab](#render). The Android app does not offer **Add Material Folder**.

### Menus and panels {#tablet-menus}

#### Render {#tablet.render icon=render-picture}

Shows a photorealistic picture of the model, with its materials, light, background and camera beside it.

#### Close the picture {#tablet.render_done icon=finish-sketch}

Goes back to the model. The document keeps the materials and settings of the picture.

#### Drawing {#tablet.drawing icon=new-drawing}

Shows the drawing sheet of the model, with its tools around it.

#### Edit on the sheet {#tablet.drawing_edit icon=edit-feature}

Changes the view, dimension, text, symbol or table that is selected on the sheet.

#### Delete from the sheet {#tablet.drawing_delete icon=delete}

Removes what is selected on the sheet, together with the views made from it.

#### Choose a sheet {#tablet.drawing_sheets icon=new-sheet}

Shows another sheet of the drawing.

#### Close the drawing {#tablet.drawing_done icon=finish-sketch}

Goes back to the model. The drawing stays in the document.

#### Add {#tablet.add icon=insert}

Holds ready shapes and parts, from a box to gears and rocket parts.

A box, cylinder or sphere asks for its size and position first. The menu also has freeform shapes, placed components, standard parts, and the parts of the [Design](#design) and [Rocket](#rockets) tabs.

#### Building {#tablet.building icon=building}

Holds the commands for buildings in Spark Build, in the order of the work: start, look, check on site, add parts, change them, and get the results.

In {designer}, the same commands are in the **More** menu.

#### Construct menu {#tablet.construct icon=construct}

Holds the [work planes, axes and points](#work-features).

#### Transform {#tablet.transform icon=transform}

Holds the [patterns and mirror](#pattern), and the commands that change whole bodies.

#### Tools {#tablet.tools icon=tools}

Holds the main modeling commands, such as Extrude, Revolve and Hole, and **Find Features** for imported parts.

#### More {#tablet.more icon=more}

Holds everything else, in one group for each desktop tab: assembly, sheet metal, surfaces, annotations, parameters, electronics, aircraft and more.

#### Items {#tablet.items icon=items}

Lists the bodies and sketches. Tap one to select it, or tap the eye to hide or show a body.

Copies with the same name have a number, in the order in which they were made.

#### History {#tablet.history icon=history}

Lists the steps of the model. Tap a step to change its numbers, its place or the step itself.

#### Edit step {#tablet.edit_step icon=edit-feature}

Opens the step again, with the values and items it was made with.

#### Earlier {#tablet.step_earlier icon=move-earlier}

Moves the step one place up in the history. A step cannot go before a step that it needs.

#### Later {#tablet.step_later icon=move-later}

Moves the step one place down in the history.

#### Suppress {#tablet.suppress_step icon=suppress}

Leaves the step out of the model without deleting it. Tap it again to bring the step back.

#### End here {#tablet.end_here icon=end-of-part}

Shows the model as it was after this step. New steps go in at this place.

#### To the end {#tablet.to_the_end icon=end-of-part}

Brings back all the steps after the place where the history ends now.

#### Delete step {#tablet.delete_step icon=delete}

Removes the step. Spark Designer asks before it deletes other steps that need it.

#### Section plane {#tablet.section_plane icon=section-view}

Chooses the plane of the section view: side, front, top, or the flat face that you select.

#### Flip section {#tablet.section_flip icon=flip-direction}

Shows the other half of the model in the section view.

#### Section position {#tablet.section_position icon=section-view}

Sets how far the plane of the section view is from its start. Tap it to type a number.

#### Visualize {#tablet.visualize icon=appearance}

Sets whether edges are shown, the finish of the model and the light.

#### Show or hide a body {#tablet.toggle_body tablet.hide icon=hide}

Hides a body so that you can see what is behind it, or shows it again. The body stays in the document.

#### Isolate {#tablet.isolate icon=isolate}

Hides every body except the selected one.

Tap **Show all** to bring them back.

#### Show all {#tablet.show_all icon=show}

Shows every body that is hidden.

## Spark Designer on a phone {#phone}

On an Android phone or a foldable, Spark Designer is a viewer. It opens models, assemblies and drawings, but does not change them, and it has no simulation.

### Open a model {#phone-open}

1. Tap **Open a file** and choose a Spark Designer document or drawing, or a STEP, IGES, BREP, STL, 3MF, OBJ, PLY or glTF file. You can also open a file from an email or a file manager and choose Spark Designer.
2. If an assembly or a drawing needs parts from other files, a message names them. Tap **Choose the folder** and pick the folder that holds them. Spark Designer also looks in the folders inside it.

You can also choose the assembly and its part files together in **Open a file**.

**Open from Spark Vault** opens models and drawings from a [vault in Google Drive](#pdm-drive-android) or [on a Spark Vault server](#pdm-phone).

The start screen lists the last 12 models. They are copies on the phone, so they also open without a connection. Android can clear them away when space runs out.

Mesh files that do not say their unit, such as STL, are shown in millimeters. Colors saved in a STEP file are not shown.

### Look around {#phone-navigate}

| To do this | Do this |
| --- | --- |
| Turn the view | Drag with one finger |
| Move or zoom | Drag or pinch with two fingers |
| See everything | Tap **Fit** |
| Look from one side | Tap that side of the cube, or tap **Views** |
| See the name, size and weight of a part | Tap the part |
| Go one step back | Use the back gesture or button of the phone |

Weight is shown when the document has a material.

### Tools on a phone {#phone-tools}

| Tool | What it does |
| --- | --- |
| **Parts** | Lists the parts. Tap a name to find the part, or its eye to hide it. On an open foldable the list stays at the left. |
| **Measure** | Measures a face or an edge, or the distance between two of them. Double-tap measures a whole part. |
| **Section** | Cuts the model open. Move the slider or the arrow. |
| **Explode** | Moves the parts away from each other. The slider sets how far. |
| **Look** | Changes edges, light and finish on the screen only. |

## Keyboard shortcuts {#shortcuts}

These work in Desktop mode. **Ctrl+Shift+T** and **F1** work in both modes. [Customize](#customizeButton) changes the keys of a command.

Type letters one after the other, for example C and then H for Chamfer. A box beside the pointer lists the commands that fit. A command starts as soon as no other one fits, or after a moment. **Enter**, **Space** or the right mouse button starts the marked one at once, the arrow keys mark another, and **Esc** closes the box.

### Files and view

| Shortcut | Command |
| --- | --- |
| F1 | Manual |
| Ctrl+N, Ctrl+O, Ctrl+S | New, Open, Save |
| Ctrl+W | Close the document |
| Ctrl+Tab, Ctrl+Shift+Tab | Next document, previous document. Ctrl+Page Down and Ctrl+Page Up do the same |
| Ctrl+Z, Ctrl+Y | Undo, Redo |
| Ctrl+F | Search commands |
| Ctrl+U | Local Update |
| Enter | Run the last command again, while no command is open. It does not repeat commands that delete something |
| Ctrl+Shift+T | Switch between Desktop and Tablet mode |
| Home | Zoom All |
| F6, F5 | Home View, Previous View |
| Page Up | Look At |
| Z | Zoom Window |
| Alt+V | Hide the selected bodies |
| F2, F3, F4 (hold) | Pan, Zoom, Orbit |
| Esc | Close the tool or panel, then clear the selection |

### Modeling

| Shortcut | Command |
| --- | --- |
| S | Start 2D Sketch |
| E, R | Extrude, Revolve |
| SW, LO | Sweep, Loft |
| H, F, CH | Hole, Fillet, Chamfer |
| SH, D, TH | Shell, Draft, Thread |
| O | Move a face |
| Delete | Delete the selected faces or feature |
| ], /, . | Work plane, work axis, work point |
| RP, CP, MI | Rectangular pattern, circular pattern, mirror |
| M | Measure |
| P, J, C, Ctrl+H | Place, Joint, Constrain, Replace. J, C and Ctrl+H need a part in the document |
| V, G | Free Move, Free Rotate, in an assembly |
| FA, CF, HEM, FO, PT, CR | Face, Contour Flange, Hem, Fold, Punch, Corner, while the Sheet Metal tab is open |

### In a sketch

| Shortcut | Command |
| --- | --- |
| L, C, A, A3 | Line, Circle, Center Point Arc, Three Point Arc |
| REC, REC3, POL | Rectangle, Three Point Rectangle, Polygon |
| EL, TC, SP, PO | Ellipse, Tangent Circle, Spline, Point |
| P | Project geometry |
| D | Dimension |
| TR, EX, O | Trim, Extend, Offset |
| F, CH, MI | Fillet, Chamfer, Mirror |
| RP, CP | Rectangular pattern, circular pattern |
| MO, RO | Move, Rotate |
| F7 | Slice Graphics |
| F8, F9 | Show Constraints, Hide Constraints |
| Delete | Delete the selection |
| Tab, Enter | While drawing: go to the next size, use the typed sizes |
| Esc | Stop the tool, then clear the selection |
| Ctrl+Enter | Finish the sketch |

### On a drawing sheet

| Shortcut | Command |
| --- | --- |
| BV, PV, AV | Base View, Projected View, Auxiliary View |
| SV, DV, BRV | Section, Detail and Break View |
| D, BDA, ODS | Dimension, Baseline and Ordinate Dimension |
| CM, CL | Center Mark, Centerline |
| T, LE, B, BA | Text, Leader Text, Balloon, Auto Balloon |
| FC, DI, ST, WS | Geometric Tolerance, Datum, Surface Texture, Weld Symbol |
| PL, HTV, TB | Parts List, Hole Table, Custom Table |

## Solve common problems {#problems}

| What you see | What to do |
| --- | --- |
| **OK** in a panel is grey | Fill in the field that still asks for a face, edge, body or value |
| Extrude asks for a plane although there is a sketch | A solid was already made from that sketch. Click the sketch in the model browser, then click Extrude |
| **OK** in the Extrude panel is grey | Click an area of the sketch in the 3D view. An area needs a closed outline |
| A tab is missing | The ribbon only has the [tabs that fit](#tabs) the document. Simulate, Electronics, Aircraft, Rocket, Drawing and Render open from [Environments](#environments) |
| “Draw a sketch first” | Finish a sketch, then start the command again |
| “Finish the sketch first” | Click **Finish Sketch** or **Cancel Sketch** |
| “This contradicts the other constraints” | Delete a dimension or constraint that you no longer need, then try again |
| “The constraints hold this in place” | Remove a constraint before you move or turn the selection |
| “The cut does not touch the body” | Choose the other direction in the Extrude panel |
| “The new shape does not touch the body” | Set **Result** to **New Solid** |
| “The hole does not touch the body at this position” | Click a place on the face, or use smaller offsets from its center |
| Shell reports an invalid shape | Use a thinner wall, or move the holes apart. Walls must be thinner than half the gap between two holes |
| A feature has a warning sign | Point at it to see the reason, then double-click it and pick its faces or edges again, or undo the last change |
| New features appear in the middle of the history | Right-click **End of Part** and choose **Move to the End** |
| “Pick a straight edge where the sheet ends” | A fold needs a straight edge between the large face of a sheet and its narrow side. An edge that already has a fold does not work |
| “Part of the body is not a sheet of the same thickness” | Remove what is not sheet metal, such as a block or a rib, before you unfold the part |
| “Opening a KiCad board needs KiCad 7 or newer” | KiCad comes with Spark Designer for Windows and Linux. Run the setup of Spark Designer again and choose KiCad, or install it from [kicad.org](https://www.kicad.org), then open the board again |
| “CalculiX, which does the calculation, is not installed” | Get it as described in [CalculiX](#calculix) |
| “OpenFOAM, which calculates flows, is not installed” | Install it as described in [New Study](#newStudyButton) |
| Simulate says that the body is not held | Add a **Fixed** support, or other supports that stop it from moving and turning in every direction |
| A part of an assembly is missing | Put its file back in the folder of the assembly, then click **Update Parts**. An assembly that [keeps copies](#one-file) opens without the file |
| An imported mesh cannot be drilled or cut | Use [Convert to Solid](#meshToSolidButton) first |
| Spark Designer does not reach the Spark Vault server | See [When it does not connect](#pdm-problems) |
| “No microphone was found” | Connect one, or type the command or question into the field of the window |
| “The document is damaged” or “saved by a newer version” | Open another copy of the file, or update Spark Designer |

## What Spark Designer cannot do yet {#limits}

- Turn the free curves of a mesh into exact faces, or make a solid with more than 20,000 faces. A detailed scan has to be simplified first.
- Import colors and textures, or read compressed glTF files.
- Save a drawing as a DWG file on Android. Save it as DXF there.
- Open a DWG file, except as a floor plan in the **Building** tab. Save it as DXF in the program that made it.
- Keep the pictures and shaded faces of a drawing in a DXF or DWG file.
- Model the threads of bolts and screws.
- Simulate how a material breaks, or flows and warping with several bodies.
- Calculate flows that change over time, or gases faster than about 100 m/s.
- Simulate in Tablet mode or on Android.
- Run on a Mac, an iPhone or an iPad.
- Change a model on a phone.
- Undo a change after you close the document.
- Keep a Spark Vault on an Android device, or check files out and in on a phone.
- Keep folders of your own materials for the Render tab in Spark Vault.
