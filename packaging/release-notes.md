**Early review version. It is for trying out and can have bugs, so keep copies of your work.**

## Before you update

- **Update all your computers, tablets and phones together.** Older versions of SPARK3D can't open any file that this version saves.
- **If you use a vault (now called Spark Vault, before PDM)**: once this version has changed something in a vault in Google Drive, older versions refuse that vault, and this can't be undone. If you have your own vault server, make a backup of its vault, then update the server too.
- **All files now end in `.SPARK`**: parts, assemblies, drawings and presentations. Your old files still open. SPARK3D gives them the new ending when it can, and assemblies and drawings that use them still find them. If two files would get the same name, the kind is added, such as `Bracket Drawing.SPARK`. Files in a Spark Vault and read-only files keep their names.
- **Keep a copy of your old files** if you may want to go back to an older version.
- On Windows, a stored password whose name has letters outside English, such as ä, must be typed once more.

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

## New since v0.8.0-review.12

- **One file for a whole project**: an assembly, its parts, drawings and presentations can be in one `.SPARK` file. Every part in it stays editable and has its own revision. Assemblies keep copies of the parts that they link, and take over changes when you click Update Parts.
- **CAM**: a new tab makes G-code for mills, routers, laser cutters and plasma tables, and simulates it.
- **Building**: a new tab plans buildings, reads and writes IFC files, reads the walls of DXF plans, and makes sheets, schedules and checks.
- **Addons**: a new tab for add-ons, made of scripts or programs of their own. The download of the source code has a kit with samples in C++ and Python.
- **Content Center**: extrusions, many more bearings and pins, seals and lumber, a material for every standard part, and your own parts.
- **Modeling**: Press Pull, ten commands for 3D-printed parts, threads shown in the 3D view, and double-click for whole edge loops.
- **Sketches**: the first size scales the sketch, Fix Conflict and Check Profile find what is wrong, and Undo works edit by edit after Finish Sketch.
- **Units**: when you change between millimeters and inches, the numbers change everywhere and the model keeps its size.
- **Finding commands**: a ribbon that fits your work, and a search that knows other words for a command.
- **Frames and assemblies**: a saw plan for the bars that you buy, and an assembly manual as PDF with a picture for each step.
- **Spark Vault**: parts lists, Where Used, part versions, change orders, branches, and a check that repairs damaged files.
- **AI programs**: you see and stop what they do, one Undo takes back a whole job, and they can only write into folders that you allow.
- **Android**: saving into Downloads works, DXF files can be inserted, long lists scroll with a finger, taps set the points of walls and 3D sketches, and several crashes are corrected.
- **Damaged files**: many damaged files that ended SPARK3D or filled the memory now only give a message.

## Good to know

- The manual and the About window are in the app.
- The videos of the examples in the manual are not on the internet yet. On Windows and Linux, a click on one asks for a folder with the videos. On Android, it only shows a message.
- **Check every G-code program before you cut with it**, first without material. The CAM tab was tested with its own simulator only, not on a real machine.
- The Building tab's stress and rule checks are first estimates and no proof for a building permit.
- New kinds of steps, such as those for 3D printing, and standard parts with cut threads or a chosen material can't be read by older versions.
- The new vault commands were tried with test vaults only. Make a backup or keep copies of your files before you use them with a vault that matters.
- Spark Vault, the program of its own, opens every file in a new SPARK3D window. After you save a file in SPARK3D, Spark Vault still says "Up to date" until you click Refresh. On Android, its list is only filtered once the keyboard closes.
- On a tablet, a new part that you start after a building looks empty at first, because the view keeps the building's scale. Tap Fit once there is something to see.
- Drawings with views of a building can't be opened by older versions.
- The Android app was tried on simulated devices only. CAM isn't offered there, and studies can't be made there.
- Some pictures in the manual still show the old name PDM, the old ribbon and the old Home page.
- Some damaged IGES files can still keep SPARK3D busy without an end.
- [CHANGELOG.md](https://github.com/jraya113/SPARK3D/blob/{COMMIT}/CHANGELOG.md) lists what changed.
- Most simulations use CalculiX. It is in the Windows download, and the `.deb` file installs it on Ubuntu. With the `.tar.gz` file, install the package `calculix-ccx` or the program `ccx` yourself. `SPARK3D-{TAG}-calculix-source.tar` holds the source code of the CalculiX for Windows. You don't need it to use SPARK3D.
- Air and water flow needs OpenFOAM, which is not in the download.

## License

SPARK3D is free software under the GNU General Public License, version 3. The license texts of SPARK3D and of the open source software it uses are in the download. The source code of this version is [here](https://github.com/jraya113/SPARK3D/tree/{COMMIT}).
