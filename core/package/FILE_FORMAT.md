# The SPARK3D document format

| Ending | File |
| --- | --- |
| `.SPARK` | A part |
| `.SPARKS` | An assembly |
| `.SPARKD` | A [drawing](#drawings) |
| `.SPARKP` | A [presentation](#presentations) |

Capital and small letters are the same. Older versions of SPARK3D used `.spark3d` for parts and assemblies, `.spark3ddraw` for drawings and `.spark3dshow` for presentations. SPARK3D still opens those and then renames them to the new endings, without changing what is inside. So a file can still name another one with its old ending. When there is no such file, look for the same name with the new ending.

A part or an assembly is an ordinary ZIP file. Rename a copy to `.zip`, or open it with any ZIP program, to look inside. Anyone may read and write this format.

| Entry | What it is |
| --- | --- |
| `document.json` | The document: features, sketches, parameters, material, drawing, annotations, studies and settings. This is the only entry that must be there. |
| `shapes/shapes.json` | Which finished bodies the document has, and the names of their faces and edges. |
| `shapes/1.brep`, `shapes/2.brep`, ... | One finished body each, in the BREP text format of Open CASCADE. FreeCAD and other programs based on Open CASCADE open these files. |

Entries are stored or packed with deflate. Encryption and ZIP64 are not used, so a file holds at most 4 GB. The dates in the ZIP file are always 1 January 1980: saving the same document again gives the same bytes.

## Older documents

SPARK3D documents used to be the text of `document.json` alone, without a ZIP file around it. SPARK3D still opens those, also when another program made them. The next save writes a ZIP file. Versions of SPARK3D from before this change cannot open the ZIP file, but they open the unpacked `document.json`.

## document.json

UTF-8 JSON. `format` is `"SPARK3D document"`, and `version` is 2. The version goes up when an older program could misread a new file, and a program must refuse a version that it does not know. A new key that an older program can leave out does not change the version.

In version 2, `offsetU` and `offsetV` count from the center of what the outer border of the face encloses. In version 1 they counted from the center of the area that earlier holes had left. A feature with `placedFromArea` still does. SPARK3D sets it when it opens a document of version 1, so that nothing moves.

- `features` is the history of the model, in order. Each one has a `type`, `parameters`, and the bodies, faces and edges that it works on. An imported body has its shape in `brep`, and a part of an assembly has the path of its file in `component`, relative to this document. A solid from a sketch can have `areas`: the closed areas of the sketch that it uses, each with a point `inside` and the numbers of the curves around it in `border`. Without them it uses the whole sketch.
- `parameters` are the global parameters with their formulas.
- `boundaryGroups`, `configurations`, `rules`, `records` and `animation` belong to the features with the same names in the user manual. Each of the `records` is a text by name. `project` has the part number, revision, title, description and comments, and `browser` the names and colors of bodies, the folders, and which sketches are shared, shown or show their sizes. Both are JSON, and leaving them out changes no shape.
- `properties` are settings by name. `material` is the name of the material, and `materialData` is a CSV table with all values of each material that the document uses, so that the document keeps the numbers it was designed with.

Lengths are in millimeters and angles in degrees, unless the name of the value says otherwise.

## The finished bodies

The features are what counts. The finished bodies only save the time to build them again, and let other programs show the model without knowing the features. A program that changes `features` can leave out the `shapes` folder.

`shapes/shapes.json`:

- `version` is 1. A program that does not know the version ignores the folder.
- `history` stands for the features that the bodies were made from: the 64-bit FNV-1a hash, as 16 hexadecimal digits, of the array `features` written without spaces and with sorted keys, the way JSON for Modern C++ writes it. When it does not fit, SPARK3D builds the bodies again.
- `threads` is 2 when a thread is cut into a body. SPARK3D builds the bodies again when such a thread comes without this number, because earlier versions made threads that could not always be drawn right.
- `bodies` has an `id`, a `name` and the `file` of each body. `faces` and `edges` list the names of its faces and edges, in the order in which `TopExp::MapShapes` finds them. `from` is the feature that made or last changed the item, `role` is `generated`, `modified` or `split`, and `parent` is the item that a piece was split from. `lostIds` are names that no longer exist and must not be used again.

SPARK3D does not store finished bodies in these cases, and builds them when it opens the document:

- Assemblies, because their parts have files of their own that can change. The files of the parts have their finished bodies.
- Models that are only imported, because the features have the shapes already.
- Sheet metal that was unfolded and not folded back.

## Presentations

A `.SPARKP` file shows a part or an assembly that stays in its own file. It is a ZIP file of the same kind, with one entry, `presentation.json`: UTF-8 JSON, where `format` is `"SPARK3D presentation"` and `version` is 1. The rules for the version are those of `document.json`.

- `model` is the path of the model, relative to the presentation.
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

## Drawings

A `.SPARKD` file is a drawing of one or more parts, assemblies and presentations that stay in their own files. It is a ZIP file of the same kind, with one entry, `drawing.json`: UTF-8 JSON, where `format` is `"SPARK3D drawing"` and `version` is 1. The rules for the version are those of `document.json`.

- `models` is a list with the `id` and the `file` of each model. `id` is a number from 0 that no other model has, and `file` is a path relative to the drawing.
- `records` are texts by name, with the same meaning as in `document.json`. A drawing has `lengthUnit`, the unit of its dimensions.
- `properties` are settings by name. `drawing` has the sheets, as in `document.json`.

In `drawing`, a view can have `whole`, a list of the bodies that its section and break-outs do not cut. A program that leaves it out cuts them too.

A view that starts from a model has its `id` in `source`. Without it, the view shows model 0. A view that is made from another view shows the model of that view. Names of bodies have `@`, the `id` and `:` in front, such as `@2:body_1`, except for model 0, whose names stay as they are.
