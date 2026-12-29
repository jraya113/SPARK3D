**Early review version. It is for trying out and can have bugs, so keep copies of your work.**

## Before you update

- **Update all your computers, tablets and phones together.** Older versions of SPARK3D can't open any file that this version saves.
- **All files now end in `.SPARK`**: parts, assemblies, drawings and presentations. Your old files still open. SPARK3D gives them the new ending when it can, and assemblies and drawings that use them still find them. If two files would get the same name, the kind is added, such as `Bracket Drawing.SPARK`. Files in a Spark Vault and read-only files keep their names.
- **Keep a copy of your old files** if you may want to go back to an older version.

## Install

- **Windows 10 or 11 (64-bit)**: Start `SPARK3D-{TAG}-windows-x64-setup.exe` and follow its steps.
  - The setup is not signed, so Windows may show "Windows protected your PC". Choose **More info**, then **Run anyway**.
  - If Microsoft's Visual C++ runtime is missing, the setup downloads it from Microsoft. If that fails, install the free [Visual C++ Redistributable](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist) (the X64 file) yourself.
  - To remove SPARK3D, use **Installed apps** in the Windows settings.
  - Without installing: extract `SPARK3D-{TAG}-windows-x64.zip` to a folder of your own and start `SPARK3D.exe`.
- **Linux (x64)**: On Ubuntu 24.04 or newer, or Linux Mint 22 or newer, run `sudo apt install ./SPARK3D-{TAG}-linux-x64.deb` in the folder of the file. On other systems, extract the `.tar.gz` file and start `bin/SPARK3D`.
- **Android 9 or newer (64-bit tablets and phones)**: Open `SPARK3D-{TAG}-android-arm64.apk` on the device and allow the installation.
  - Remove an older SPARK3D app first, because Android does not install this one over it. **That deletes the models that are only inside the app**, so save them to another place first: export them or check them in to your vault.
  - On phones, SPARK3D only shows models and drawings.

## New since v0.8.0-review.11

- **One file for a whole project**: an assembly, its parts, drawings and presentations can be in one `.SPARK` file. Every part in it stays editable and has its own revision.
- **Assemblies stay as you saved them**: they keep copies of the parts that they link, and take over changes when you click Update Parts.
- **Sketches**: more places to snap to, each with its own switch. A size can follow another one, lines show by their color whether they can still move, and Project Geometry takes a whole face.
- **Command panels** can lie over the 3D view, dock at its side or be a window of their own, also on another monitor.
- **Drawings** can show only some bodies of a model, so that each piece of a frame gets its own sheet.
- **AI programs** such as Google Antigravity can save, export and make drawings, not only model.
- **Spark Vault**: Save puts new documents straight into the vault, and the Spark Vault tab shows where files are on the computer.
- **Tablets**: sizes can be linked by tapping, panels no longer disappear, the first number after a double-tap counts, and the Spark Vault buttons explain themselves.
- **Logo**: finer sparks, and a new small icon.

## Good to know

- The manual and the About window are in the app.
- The videos of the examples in the manual are not on the internet yet. On Windows and Linux, a click on one asks for a folder with the videos. On Android, it only shows a message.
- The new places of the command panels and the new windows for saving into a vault passed the automatic tests, but nobody has tried them by hand on Windows yet, nor with a second monitor.
- On some phones, the logo may be missing on the start screen.
- [CHANGELOG.md](https://github.com/jraya113/SPARK3D/blob/{COMMIT}/CHANGELOG.md) lists what changed.
- Most simulations use CalculiX. It is in the Windows download, and the `.deb` file installs it on Ubuntu. With the `.tar.gz` file, install the package `calculix-ccx` or the program `ccx` yourself. `SPARK3D-{TAG}-calculix-source.tar` holds the source code of the CalculiX for Windows. You don't need it to use SPARK3D.
- Air and water flow needs OpenFOAM, which is not in the download.

## License

SPARK3D is free software under the GNU General Public License, version 3. The license texts of SPARK3D and of the open source software it uses are in the download. The source code of this version is [here](https://github.com/jraya113/SPARK3D/tree/{COMMIT}).
