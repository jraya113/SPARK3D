# ui/icons

The command icons of the desktop and the tablet. They were drawn for SPARK3D and have the same license as the rest of it. Do not add icons from other programs.

- **Boundary**: Qt 6 Gui and Svg only. `/ui/desktop` and `/ui/tablet` depend on it.
- **One drawing per command**: `svg/<name>.svg`, on a 32 px grid. It shows what the command does, and two commands never share one.
- **Small version**: `svg/small/<name>.svg`, on a 16 px grid, for drawings whose details blur at 16 px. It is used up to 20 px.
- **Adding one**: Save the file, list it in `spark3d_icons.qrc`, and run `spark3d_icon_tests`.

## Logo

`logo.svg` is the name SPARK3D in gold on royal blue: the word SPARK, and a symbol in which two bursts of sparks form a 3 inside a D. Both share the round edge, which is made of fine sparks and small bursts. `AppIcon()` is the symbol alone, and `VaultIcon()` is the door of a safe for the program Spark Vault. `scripts/make_logo.py` draws them, and the icons in `/packaging` and `/android`. They keep their colors in every theme, so the rules below are not for them.

## Colors

Use only these colors. Each theme replaces them, and the table in `src/icon_library.cpp` says with what.

| Color | Meaning |
| --- | --- |
| `#1f2a37` | Outline |
| `#eaf3fc`, `#bcd7f0`, `#8db6dd` | Existing solid: top, front, side |
| `#8cc2fa`, `#4a94ea`, `#2a72c8` | What the command makes: top, front, side |
| `#1565d8`, `#cfe4fb` | What the command makes: line, flat area |
| `#d32f2f`, `#f7b9b4` | What the command removes: line, area |
| `#b86e00`, `#ffd77a` | Planes, axes, sketches and folders: line, area |
| `#23863a` | Accepted |
| `#8593a3` | Helper line |
| `#16202b` | Depth of a hole |
| `#ffffff` | Paper, and gaps between lines |

## Use

- Desktop: `MakeCadIcon("extrude")`. Call `SetDesktopIconTheme` and make the icons again to change the theme.
- Tablet: `Image { source: "image://spark-icons/tablet-light/extrude"; sourceSize: Qt.size(24, 24) }`, or `tablet-dark`.
