# The SPARK3D document format

All files of SPARK3D end in `.SPARK`. Capital and small letters are the same. A file holds one document or several: parts, assemblies, [drawings](#drawings) and [presentations](#presentations). Older versions of SPARK3D gave each kind an ending of its own:

| Former ending | File |
| --- | --- |
| `.SPARKS` | An assembly |
| `.SPARKD`, `.spark3ddraw` | A drawing |
| `.SPARKP`, `.spark3dshow` | A presentation |
| `.spark3d` | A part or an assembly |

SPARK3D still opens those and then renames them, without changing what is inside. So a file can still name another one with its old ending. When there is no such file, look for the same name with the new ending. When that name belongs to a file of another kind, the kind is part of the new name, such as `Pump Drawing.SPARK`.

A file is an ordinary ZIP file. Rename a copy to `.zip`, or open it with any ZIP program, to look inside. Anyone may read and write this format.

| Entry | What it is |
| --- | --- |
| `manifest.json` | What the file holds, with a [checksum of every entry](#manifestjson) |
| `document.json` | A part or an assembly: features, sketches, parameters, material, annotations, studies and settings |
| `drawing.json` | A drawing, in place of `document.json` |
| `presentation.json` | A presentation, in place of `document.json` |
| `shapes/shapes.json` | Which finished bodies the document has, and the names of their faces and edges |
| `shapes/1.brep`, `shapes/2.brep`, ... | One finished body each, in the BREP text format of Open CASCADE. FreeCAD and other programs based on Open CASCADE open these files. |
| `media/` | Pictures, videos, sounds and drawings of a [presentation](#instructions-in-the-steps) |
| `released.json` | The [revision](#revisions) that was released last |
| `linked/` | [Copies of parts](#links-to-other-files) that have files of their own |

Only the one with the document must be there. Entries are stored or packed with deflate, and not encrypted. An entry or a file of 4 GB or more has the longer numbers of ZIP64. The dates in the ZIP file are always 1 January 1980, and there are no other dates: saving the same document again gives the same bytes.

SPARK3D writes a file under another name first, such as `Pump.SPARK.sparktmp.4711.09af33c1`, and puts it in the place of the old one when all of it is on the disk. When it saves a file with several documents for the first time after it was started, it keeps the file from before as `Pump.SPARK.bak`.

## Several documents in one file

The entries of the main document are at the top. Each further document has a folder with entries of the same names:

```
manifest.json
document.json                       the assembly "Pump"
parts/Shaft/document.json           a part
parts/Shaft/shapes/shapes.json
parts/Shaft/shapes/1.brep
parts/Bearing unit/document.json    an assembly in the assembly
drawings/Pump/drawing.json
presentations/Pump/presentation.json
```

A document names another one of the same file with `#` and its folder, such as `#parts/Shaft`. The names of the folders are those that the user sees. No two differ only in capital and small letters.

## manifest.json

UTF-8 JSON. A file without it is from an older version, and is read as before.

- `format` is `"SPARK3D_CONTAINER"`, and `container_version` is 1. A program must refuse a newer version.
- `kind` is what the main document is: `part`, `assembly`, `drawing` or `presentation`.
- `documents` has the `kind` of each further document by its folder. It is missing when there are none.
- `entries` has each other entry by its name, with its checksum in `sha256`, its unpacked size in `bytes`, and what it is for in `role`. `schema_version` is the version of the entry when it has one.
- `producer` says which program wrote the file. Its version is not there, because the same document would then not give the same bytes.

An entry with another checksum is damaged. SPARK3D refuses to open a damaged document, but builds finished bodies again when only those are damaged. A program that changes an entry has to write its new checksum.

SPARK3D saves one document into a file with others only when it can read where all of them are. Otherwise it says so and leaves the file as it is.

## Older documents

SPARK3D documents first were the text of `document.json` alone, without a ZIP file around it. SPARK3D still opens those, also when another program made them. The next save writes a ZIP file. Versions of SPARK3D from before this change cannot open the ZIP file, but they open the unpacked `document.json`.

## document.json

UTF-8 JSON. `format` is `"SPARK3D document"`, and `version` is 3. The version goes up when an older program could misread a new file, and a program must refuse a version that it does not know. A new key that an older program can leave out does not change the version.

Version 3 can name documents of the same file, and has JSON as JSON where version 2 had a text with JSON in it: in `properties` and `records`. A program that reads version 3 should understand both, because the text stays where it is not valid JSON or would not give the same text again. A standard part can end with `&thread=modeled` when its thread is cut into it, which older versions do not know.

From version 2 on, `offsetU` and `offsetV` count from the center of what the outer border of the face encloses. In version 1 they counted from the center of the area that earlier holes had left. A feature with `placedFromArea` still does. SPARK3D sets it when it opens a document of version 1, so that nothing moves.

- `features` is the history of the model, in order. Each one has a `type`, `parameters`, and the bodies, faces and edges that it works on. An imported body has its shape in `brep`, and a part of an assembly has the path of its file in `component`, relative to the file, or its place in the same file. `configuration` names the version of that part which the assembly shows, one of the `rows` of its `configurations`. Without it, the part shows the version that is `active` in its file. See [links to other files](#links-to-other-files) for `componentContent`. A solid from a sketch can have `areas`: the closed areas of the sketch that it uses, each with a point `inside` and the numbers of the curves around it in `border`. Without them it uses the whole sketch.
- `parameters` are the global parameters with their formulas.
- `boundaryGroups`, `configurations`, `rules`, `records` and `animation` belong to the features with the same names in the user manual. The `records` are texts or JSON by name. `project` has the part number, revision, title, description and comments, and `browser` the names and colors of bodies, the folders, and which sketches are shared, shown or show their sizes. Leaving them out changes no shape.
- `properties` are settings by name. `material` is the name of the material, and `materialData` is a CSV table with all values of each material that the document uses, so that the document keeps the numbers it was designed with.

Lengths are in millimeters and angles in degrees, unless the name of the value says otherwise.

## Machining

The record `machining` has the setups of the CAM tab. It changes no shape, and a program that does not know it can keep it as it is. A key that is missing has its usual value. Numbers stand for choices, counted from 0 in the order given here.

- `mill` is a list of milling setups. `body` is the body, `side` where the tool comes from (top, bottom, front, back, left, right), and `margin`, `marginAbove` and `marginBelow` how much larger the block is. `depth` is 0 for the whole part. `zeroX` and `zeroY` are low, middle or high, `zeroOnTop` says whether Z is 0 on top of the block, and `zeroPoint` is 54 to 59 for G54 to G59. `goesOn` is true when the setup uses the block that the one before it left. `tools` and `operations` are lists.
- `flat` is a list of setups for sheets, with `items` (`body`, `quantity`, `canTurn`), `sheet`, and `process` with its `tool`.
- `machine` belongs to every setup. `kind` is mill, laser or plasma, and `controller` is GRBL, LinuxCNC, Mach3 or another one. A travel or speed of 0 is not known.
- A tool has `shape` (flat, ball, bull nose), and an operation has `kind` (roughing, waterline, raster) and the number of its `tool`.

Feeds are in millimeters per minute, spindle speeds in turns per minute, and `pierceTime` in seconds. The programs themselves are not in the file, because they are made again from the setups.

## Links to other files

`component` can name a file that also belongs to other assemblies. `componentContent` then stands for what that part was like when the assembly took it over: a SHA-256 checksum of its content, which does not change when the part is only saved again, looked at in another way or released.

The file can keep a copy of the linked part in `linked/`, named by that checksum: `linked/<componentContent>.SPARK`. The copy is a whole file of this format, with everything that the part uses. SPARK3D shows the copy when the linked file is missing or has another content, until the user takes over the changed part. Without a copy, it shows the file as it is. A program that cannot tell whether the linked file is still the same can always use the copy.

## Revisions

Each part and assembly has a revision of its own, in `revision` of its record `project`. A drawing has the revision of the part or assembly that it shows first.

`released.json` is there once a document was released. `revision` is what was released last, `content` stands for what the document was like, and `earlier` lists the revisions before. While the document has another content, its revision is the one after `revision`; otherwise it is `revision`. The content of an assembly includes its parts from the same file, and that of every item includes its drawings, but not settings of the view. So one released change gives the part, its drawing and every assembly around it one new revision, and leaves all other parts alone.

A program that changes documents and does not work with revisions can leave `released.json` as it is. SPARK3D corrects the revisions when it saves the file.

## The finished bodies

The features are what counts. The finished bodies only save the time to build them again, and let other programs show the model without knowing the features. A program that changes `features` can leave out the `shapes` folder.

`shapes/shapes.json`:

- `version` is 2, or 3 for [bodies that are only for showing the model](#bodies-for-showing-the-model). A program that does not know the version ignores the folder.
- `history` stands for the features that the bodies were made from: the 64-bit FNV-1a hash, as 16 hexadecimal digits, of the array `features` written without spaces and with sorted keys, the way JSON for Modern C++ writes it. When it does not fit, SPARK3D builds the bodies again.
- `threads` is 2 when a thread is cut into a body. SPARK3D builds the bodies again when such a thread comes without this number, because earlier versions made threads that could not always be drawn right.
- `bodies` has an `id`, a `name` and the `file` of each body. `faces` and `edges` list the names of its faces and edges. `from` is the feature that made or last changed the item, `role` is `generated`, `modified` or `split`, and `parent` is the item that a piece was split from. `lostIds` are names that no longer exist and must not be used again.
- `mapIndex` is the place of the face or edge in the order in which `TopExp::MapShapes` finds them, from 0. `sig` says what it looks like: `surf`, `area`, `centroid` and `normal` of a face, and `curve`, `length`, `midpoint` and `direction` of an edge. When the item at `mapIndex` does not fit, because another version of Open CASCADE counts in another order, look for the only one that does. Sizes may differ by 1%, places by 0.001 mm, and directions by a cosine of 0.99; an edge can also run the other way. Without a clear answer, build the bodies again. Version 1 has neither, and there the order of the list counts.

SPARK3D does not store finished bodies in these cases, and builds them when it opens the document:

- Assemblies without features of their own whose parts all show the version that is active in their files. Those files have the finished bodies.
- Assemblies with a part whose file has changed since the assembly took it over, or cannot be read, and that has no copy in `linked/`.
- Models that are only imported, because the features have the shapes already.

### Bodies for showing the model

Patterns, mirrors and cuts that are made in an assembly are in no part. A part with a `configuration` is not in its file either, because the file has only the bodies of the active version. Sheet metal that was unfolded and not folded back, and molded parts, need more than their shape to go on with them. SPARK3D builds all of these again when it opens the document, and stores the bodies for other programs. Then `version` is 3 and `displayOnly` is true. `history`, `bodies`, `faces` and `edges` are as above, and `faces`, `edges` and `lostIds` can be missing.

For sheet metal and molded parts, `bodies` has all bodies of the part. For an assembly there is more:

- `bodies` has only the bodies that the assembly made or changed, and the parts with a `configuration`, in their place in the assembly. Imported bodies of the assembly itself are among them.
- `removed` lists the bodies that a part or an import brought in and that the assembly used up, for example by joining them to another one. It is missing when there are none.
- `parts` has each `component` of the features that count, exactly as the feature writes it, with the checksum of the content that the bodies were made from. It is made like `componentContent`. Standard parts are left out, because their name says all.
- A body can have `copyOf` and `place` instead of a `file`: an assembly can hold hundreds of copies of a large part. `copyOf` is the `id` of a body as it stands in the assembly: that of a part, or an earlier one in `bodies` with a `file`. `place` says where the origin of the model (`origin`), its Z axis (`normal`) and its X axis (`xDir`) go when that body moves to where the copy is.

To show the assembly, take the bodies of all parts in their places, leave out those in `removed`, and put those in `bodies` in the place of the ones with the same `id`, or beside them.

The bodies count only when `history` fits and every part that the program is about to show has the content in `parts`. `history` alone is not enough, because it does not change when a part in the same file does. The content of an assembly covers the assemblies and parts of the same file in it, but only names the linked ones. So look at each linked part inside a part as well: its content must be the `componentContent` in the assembly that uses it, which the copies in `linked/` always fulfill. Otherwise do not show these bodies, and say that they are missing. The same goes for a part with a `configuration` that is not in `bodies`, for example in an assembly that was saved by an earlier version.

When documents are renamed or put into another file, their links change, and `history` no longer fits. The next save in SPARK3D writes the bodies again.

## Presentations

A presentation shows a part or an assembly, in the same file or in another one. Its entry is `presentation.json`: UTF-8 JSON, where `format` is `"SPARK3D presentation"`. `version` is 3 when a step has [instructions](#instructions-in-the-steps) or a value that the writing program does not know, and 2 otherwise. An older program would drop them without a word when it saves, so it must refuse the file.

- `model` is the place of the model in the same file, such as `#` for the main document, or the path of its file, relative to this one.
- `views` is a list with at least one view. `shown` is the `id` of the view that it opens with.
- `properties` are settings by name, with the same meaning as in `document.json`: `drawing`, `render` and `view`.

A view has these values:

- `id` is a number from 1 that no other view has, and `name` is what the user sees.
- `spacing` is the gap between the parts, in percent of the usual one. 0 keeps the parts together.
- `moved` has the bodies that were moved by hand, with the way in X, Y and Z from where the spacing puts them.
- `trails` is true when lines lead from the place of a part to where it is drawn.
- `hidden` lists the bodies that are not drawn.
- `camera` is where the view looks from: `position`, `focalPoint`, `viewUp`, `parallelScale` (half the height of the picture, when `parallelProjection` is true) and `viewAngle`. Without a camera, the whole model is shown.
- `animation` is a list of actions like the one in `document.json`.
- `steps` are those of the assembly manual, in order. Each one has the `bodies` that go on in it, and a `title` that can be empty. Without it, a program can propose steps of its own.

The names of the bodies are those of the model. A program must keep the ones that the model does not have, because they can come back.

A program must also keep every value that it does not know, whatever its type is, and write it back unchanged: in the presentation itself, in `properties`, in a view, its `camera`, a step, and a fastener, tool, note or attachment of a step. Such a value belongs to its object. It moves with it, goes when it is deleted, and is copied with it. All values of an object are in the order of their names. Files beside `presentation.json` that a program does not know are kept too.

### Instructions in the steps

SPARK3D keeps these values and does not show them yet. The program Instructor writes and shows them. Texts are plain UTF-8 without formatting, and their lines end with `\n`. Lists keep their order.

- `id` is a text that names the step, so that it is found again after steps were moved. No two steps of a view have the same one, so a copied step gets a new one.
- `text` says what to do.
- `fasteners` are the screws, nuts and the like that are put in, each with `name`, `size`, `torque` with its unit, and `count`.
- `tools` are what the work needs, each with `name`, `setting` with its unit, and `count`. `picture` can name a file in `media`.
- `notes` have a `kind` and a `text`. The kind is `info`, `caution` when something can be damaged, `warning` when someone can be hurt, or `check` for what has to be checked before going on. Show a note of another kind like `info`.
- `attachments` have a `kind`, which is `picture`, `video`, `audio` or `drawing`, the name of their file in `media`, and a `caption`. `page` is the page that a drawing begins with, counted from 1. Without it, that is the first one. Leave out an attachment of another kind, or one whose file is missing, when showing the step, and keep it in the file.

A missing value is an empty text or an empty list, and 1 for `count`. In a note and an attachment `kind` must be there, and in an attachment also `media`. An empty value of a step is not written, except for `title` and `bodies`. Inside a fastener, tool, note or attachment all values are written, except for `picture` and `page` when there is none.

The media are in the folder `media` beside `presentation.json`, such as `media/seal.png` or `presentations/Pump/media/seal.png`, in the order of their names. A name has only the letters A to Z and a to z, digits, `-`, `_` and `.`, and does not start with a dot. No two differ only in capital and small letters. Several steps can use one file. A file that no step of any view uses is left out when the presentation is saved, unless a text in a value that the program does not know is exactly its name. The first bytes of a file say what it is, not its ending. Videos can be large, so read them when they are played.

## Drawings

A drawing shows one or more parts, assemblies and presentations, of the same file or of others. Its entry is `drawing.json`: UTF-8 JSON, where `format` is `"SPARK3D drawing"` and `version` is 2. The rules for the version are those of `document.json`.

- `models` is a list with the `id` and the `file` of each model. `id` is a number from 0 that no other model has, and `file` is a place in the same file or a path relative to this file.
- `records` are texts by name, with the same meaning as in `document.json`. A drawing has `lengthUnit`, the unit of its dimensions.
- `properties` are settings by name. `drawing` has the sheets, as in `document.json`.

In `drawing`, a view can have `whole`, a list of the bodies that its section and break-outs do not cut. A program that leaves it out cuts them too.

A view that starts from a model has its `id` in `source`. Without it, the view shows model 0. A view that is made from another view shows the model of that view. Names of bodies have `@`, the `id` and `:` in front, such as `@2:body_1`, except for model 0, whose names stay as they are.
