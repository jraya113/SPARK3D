# The SPARK3D document format

A `.spark3d` file is an ordinary ZIP file. Rename a copy to `.zip`, or open it with any ZIP program, to look inside. Anyone may read and write this format.

| Entry | What it is |
| --- | --- |
| `document.json` | The document: features, sketches, parameters, material, drawing, annotations, studies and settings. This is the only entry that must be there. |
| `shapes/shapes.json` | Which finished bodies the document has, and the names of their faces and edges. |
| `shapes/1.brep`, `shapes/2.brep`, ... | One finished body each, in the BREP text format of Open CASCADE. FreeCAD and other programs based on Open CASCADE open these files. |

Entries are stored or packed with deflate. Encryption and ZIP64 are not used, so a file holds at most 4 GB. The dates in the ZIP file are always 1 January 1980: saving the same document again gives the same bytes.

## Older documents

SPARK3D documents used to be the text of `document.json` alone, without a ZIP file around it. SPARK3D still opens those, also when another program made them. The next save writes a ZIP file. Versions of SPARK3D from before this change cannot open the ZIP file, but they open the unpacked `document.json`.

## document.json

UTF-8 JSON. `format` is `"SPARK3D document"`, and `version` is 1. The version goes up when an older program could misread a new file, and a program must refuse a version that it does not know. A new key that an older program can leave out does not change the version.

- `features` is the history of the model, in order. Each one has a `type`, `parameters`, and the bodies, faces and edges that it works on. An imported body has its shape in `brep`, and a part of an assembly has the path of its file in `component`, relative to this document. A solid from a sketch can have `areas`: the closed areas of the sketch that it uses, each with a point `inside` and the numbers of the curves around it in `border`. Without them it uses the whole sketch.
- `parameters` are the global parameters with their formulas.
- `boundaryGroups`, `configurations`, `rules`, `records` and `animation` belong to the features with the same names in the user manual.
- `properties` are settings by name. `material` is the name of the material, and `materialData` is a CSV table with all values of each material that the document uses, so that the document keeps the numbers it was designed with.

Lengths are in millimeters and angles in degrees, unless the name of the value says otherwise.

## The finished bodies

The features are what counts. The finished bodies only save the time to build them again, and let other programs show the model without knowing the features. A program that changes `features` can leave out the `shapes` folder.

`shapes/shapes.json`:

- `version` is 1. A program that does not know the version ignores the folder.
- `history` stands for the features that the bodies were made from: the 64-bit FNV-1a hash, as 16 hexadecimal digits, of the array `features` written without spaces and with sorted keys, the way JSON for Modern C++ writes it. When it does not fit, SPARK3D builds the bodies again.
- `bodies` has an `id`, a `name` and the `file` of each body. `faces` and `edges` list the names of its faces and edges, in the order in which `TopExp::MapShapes` finds them. `from` is the feature that made or last changed the item, `role` is `generated`, `modified` or `split`, and `parent` is the item that a piece was split from. `lostIds` are names that no longer exist and must not be used again.

SPARK3D does not store finished bodies in these cases, and builds them when it opens the document:

- Assemblies, because their parts have files of their own that can change. The files of the parts have their finished bodies.
- Models that are only imported, because the features have the shapes already.
- Sheet metal that was unfolded and not folded back.
