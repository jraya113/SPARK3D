# Example files for programs that read SPARK3D files

Made with SPARK3D's own code at commit 2e4ab8ee, from made-up parts only. This branch is for testing and is not meant to be merged. The format is described in `core/package/FILE_FORMAT.md` of that commit.

Keep all files in one folder, because the assemblies name their parts by relative paths. Both assemblies also hold copies of their parts in `linked/`, so they can be shown without them.

The `.expected.json` files say what a program should show: for each body its `id`, `name`, `volume` in mm³, the corners `min` and `max` of the box around it in mm, and where its shape comes from (`stored`). A test showed each assembly from its parts and `shapes.json` alone and compared volumes and boxes with what SPARK3D builds. Allow about 0.001 mm for the corners. `roundFaces` has the axes of the holes and screws along Z, by X and Y, with their diameter and where they begin and end.

In a hole of the features, `offsetU` and `offsetV` count from the center of the face along its own directions. On a face that looks up, U runs along -Y and V along X. In general, U is the cross product of Z and the normal, or of X and the normal when the normal is within about 26 degrees of Z, and V is the cross product of the normal and U.

## cover_instructions.SPARK: a presentation with instructions

It shows `cover_assembly.SPARK`: housing, gasket, cover, each with four holes 10 mm from the edges, and four standard screws ISO 4017 M6 x 16, which have no file (`library:iso-4017?size=M6&length=16`). `presentation.json` has version 3. One view, parts apart by 100 percent, three steps:

1. **Prepare the housing** (`body_1`): two lines of text, one tool without setting and picture, a `warning` and a `check`, and the drawing `cover_drawing.pdf`, which must open on page 2 ("Housing").
2. **Place gasket and cover** (`body_2`, `body_3`): text, a `caution` and an `info`, the picture `holes.png` and the video `lower_cover.mp4` (3 seconds, H.264, no sound).
3. **Tighten the screws** (`body_4` to `body_7`): text, four screws with 9 Nm, two tools, one with the picture `wrench.png`, a `check`, the picture `order.png`, the sound `click.wav` (1 second) and the same drawing without `page`, so from its first page. The step also has the value `exampleOfAnUnknownValue`, which a program must keep when it saves.

The six files in `media/` have the sizes in `cover_instructions.expected.json`, which also lists all steps.

## assembly_features.SPARK: bodies that the assembly makes

It shows 23 bodies, which come from parts, patterns and mirrors; `shapes.json` has version 3.

- `base 1` (`body_1`): a plate with a hole through it at X 140, Y 75 and a round pocket at X 180, Y 20, both cut in the assembly. Volume 297675.221. The file of the part has neither.
- `post 1` (`body_2`): as its file is, and seven copies in a pattern of 4 x 2, spacing 30 and 25 mm. The copies have `copyOf` and `place`.
- `post 2` (`body_3`): turned by 30 degrees and drilled in the assembly, with a shape of its own. Its two copies are `copyOf` `body_3`, not of the part.
- `post 3` (`body_4`): turned by 15 degrees, and its mirror image `feat_10_copy1` on the other side of the XZ plane, with a shape of its own. The hole is beside the middle, so a turned copy instead of a mirrored one would look wrong.
- `post 4` (`body_5`): joined with `post 5` (`body_6`), which is in `removed` and must not be shown. Volume 12497.345.
- Six standard screws in a circle around the Z axis: `body_7` and five copies.
- `bracket_folded` (`body_8`) and `bracket_unfolded` (`body_9`): the same sheet, 2 mm thick, folded and flat. `bracket_unfolded.SPARK` is a part that stores its flat body in `shapes.json` version 3 itself. It lies 2 mm high in Y and is 86.283 mm long. Both have the same volume, 6902.655.

## Making them again

`tools/media.py` makes the media, and `tools/examples.cpp` the rest. The latter is a GoogleTest program that needs the include folders and libraries of `spark3d_core_tests`, and the folders in `EXAMPLES_OUT` and `EXAMPLES_MEDIA`.
