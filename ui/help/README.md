# ui/help

The user manual, the help pop-ups that lead to it, and the About window. The desktop and the tablet share both. Nothing here needs the internet.

`manual/manual.md` is the only source. It is compiled into the program, and holds:

- the text of the manual window
- the description in the pop-up of every icon: the first paragraph of its section

## Adding a command

Give it a section, with the names that lead there in braces:

```
#### Fillet {#filletButton model.fillet edit.fillet icon=fillet}

Rounds one or more edges.

1. Select the edges.
```

- The first name after `#` is the section's own name. The others are the object names of buttons and actions, and the ids of commands in the registry, that show the same help.
- The first paragraph is the pop-up. Keep it to 160 characters.
- Leave shortcuts out: they are added from the command registry.
- On the tablet, a button that isn't a registry command takes its section from the `helpId` property of `IconButton`.

`tests/help_tests.cpp` fails when a button or a command has no section, when a link or a picture leads nowhere, or when a description is too long.

## The manual of Spark Vault

The program Spark Vault has a manual of its own, `manual/vault_manual.md`. Chapters that both manuals need are written once, in `manual.md`:

- A line `{include vault-setup vault-daily}` in `vault_manual.md` takes these sections from `manual.md`.
- `{app}` becomes the name of the program that shows the text.
- `{instructor}` becomes the name of the program for work instructions, which stands in `core/package/include/spark3d/package/instruction_program.hpp`.
- `{either:the Spark Vault tab|the window}` shows its first part in Spark Designer and its second in Spark Vault.
- A link to a section that the manual of Spark Vault doesn't have becomes plain text.

A program says which one it is with `help::SetProgram()`, before it opens a window. Without that it is Spark Designer.

## For each new version

Every version gets an updated manual. Versions are numbered by year, month and build: `2027.1.1` is the first build of January 2027. The number stands in the main `CMakeLists.txt`, and the tag on GitHub is `v2027.1.1`. Before the release is built:

1. Change the line "This manual is for Spark Designer 2027.1.1." to the new number. The release warns when it names another one.
2. Rewrite "What is new in this version" from the changes since the last version.
3. Check the first part, the table of tabs, the shortcuts, the list of what is only in Desktop mode, the common problems and the limits.
4. Retake the videos in `manual/videos` when their steps change. They are GIF files of 1200 x 720 pixels that play once, with an entry in `help_resources.qrc`. A link such as `[Play the video: ...](videos/name.gif)` opens one.
   Longer videos are not built in. `manual/videos.csv` lists them by number, and a link such as `[Watch the video: ...](watch/SPK-D-018)` opens one: on the internet once the list has its address, and until then from a folder that the user chooses.
   In a step, write `Extrude {key:extrudeButton}` instead of the keys themselves. The manual puts in those of the command.
5. Retake the pictures of what looks different, without names or folders of a real person.

## How the pop-up works

- **Desktop:** `HelpPopup::Install(window)` replaces the tooltips of the window. The pop-up stays open for a moment after the mouse leaves the icon, and for as long as the mouse is on it, so that its link can be clicked. F1 opens the section of the icon under the mouse.
- **Tablet:** press and hold an icon, or rest a mouse or pen on it. A hold does not run the command.
- A button that is turned off can say why with the `helpNote` property (`kHelpNote`).

## The About window

In Spark Vault it lists only the software that this program uses: the names in the chapter "In Spark Vault" of `THIRD_PARTY_NOTICES.md`. Add a name there when Spark Vault starts to use another library.

Nothing in it is typed in by hand:

- **Version:** `project(Spark Designer VERSION ...)` in the top `CMakeLists.txt`.
- **Date:** the newest commit, read by `about_data.cmake` when the build is configured. Without a Git history it is the day of the build.
- **Open source software:** `THIRD_PARTY_NOTICES.md`. A test fails when a dependency in `vcpkg.json` or `tools-manifest.json` is missing there.
- **All packages:** what vcpkg built, from the `vcpkg.spdx.json` and `copyright` files that it installs. Some recipes name no license, so `about_data.cmake` holds those, and a test fails when one is missing. The Git submodules are named in `about_data.cmake`, and a build without vcpkg lists only those here.

## Startup screen

`StartupScreen` shows the logo, the version and a picture while Spark Designer or Spark Vault starts on a computer. Each start shows the next picture of `StartupPictures()`. To add one, put a JPG file of 1640 x 960 pixels into `startup/`, and name it in `startup_pictures.qrc` and in `StartupPictures()`. Leave the area from 30 to 300 across and 305 to 350 down (in halves of its pixels) plain and dark: the version stands there. The parts were drawn with the renderer of `/viewport/render` and the logo with `scripts/make_logo.py`, so the pictures need no license from others. `scripts/startup_pictures` makes them.
