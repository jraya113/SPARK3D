# Pictures of the startup screen

These programs make the pictures in `ui/help/startup/`: a part that is half a drawing and half realistic, with the logo of the program on the left. The parts are made by the code here, and the renderer of `/viewport/render` draws them, so the pictures need no license from others.

## What it needs

- The build of Spark Designer, with Open CASCADE. Embree and Open Image Denoise are not needed, but without them the pictures take longer and have more grain.
- Python 3.10 or newer with `numpy`, `scipy`, `Pillow`, and `cairosvg`, which needs the Cairo library
- The font Inter (`Inter-Medium.otf`, SIL Open Font License) for the sizes beside the parts. `--font FILE` takes another one.

## How to run it

```
cmake --build BUILD --target spark3d_startup_part
python3 scripts/startup_pictures/make_pictures.py BUILD/scripts/startup_pictures/spark3d_startup_part ui/help/startup
```

Add names, such as `gearbox safe`, to make only those. Each picture takes one to two minutes on four processor cores. Make all of them again when the logo in `scripts/make_logo.py` changes.

## Files

- `part_shapes` has the simple shapes that the parts are built from, and each part has a file of its own.
- `draw_part.cpp` renders a part. It also writes which face each point shows, how far away it is, and where the edges are.
- `make_pictures.py` makes the drawing from that, and joins both halves with the seam and the logo.
- `pictures.json` lists the pictures.

## Another part

1. Write a file with a function that returns the bodies of the part and their materials, as `turbo_wheel.cpp` does. Z points up, and sizes are in millimeters. The materials are those of `/viewport/render`.
2. Name the function in `part_shapes.hpp`, in `Parts()` of `draw_part.cpp`, and in `CMakeLists.txt`.
3. Add the picture to `pictures.json`. Positions there are for a picture of 820 x 480:
   - `render` is the view. `azimuth` and `elevation` say in degrees where the camera stands, `distance` how far away. `right` and `up` move the part in the picture, and `target_height` is the height that the camera looks at, all in millimeters. `light_turn` turns the surroundings. `lamp` is the strength of one more lamp, with `lamp_azimuth` and `lamp_height`. `exposure` makes the picture brighter, and `passes` less grainy.
   - `seam` is where the seam crosses the middle of the picture, and `spark` the height of the spark on it.
   - `notes` are sizes beside the part. `line` runs from the part to the text, and `at` is the place of the text.
   - `part` is the name of the part, when the picture has another name.
4. Keep the part to the right of 300, where the logo and the version end. Try the view with `"passes": 1` first.
5. Add the JPG file to the program as `ui/help/README.md` says.

## Another logo

`logo` in `pictures.json` is `designer` or `vault`. For another program, give two SVG files beside the list instead: the symbol, which has to be square, and the name below it, 252 wide unless `width` says something else.

```
"logo": {"symbol": "symbol.svg", "name": "name.svg", "width": 252}
```

`--pictures FILE` takes another list, so that another project can keep its own. The version is not part of the picture: the program writes it below the name, as `StartupScreen` in `ui/help` does.
