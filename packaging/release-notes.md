**Early review version. It is for trying out and can have bugs, so keep copies of your work.**

## Before you update

- **SPARK3D is now called Spark Designer.** Your files still end in `.SPARK`, and your files, settings, recovery copies and vaults stay as they are.
  - The Windows setup and the `.deb`, `.rpm` and Arch packages replace an installed SPARK3D. "Check for Updates" in older versions does not find this version, so download it from this page.
  - To go back to an older version, remove Spark Designer first. Keep copies of your files from before, because older versions can't read everything that this one saves.
  - If you pinned SPARK3D to the taskbar, pin Spark Designer instead.
- **Update all your computers, tablets and phones together.** Older versions can't read everything that this version saves. Spark Designer, Spark Vault and a vault server must all have the same version, because older ones don't find parts that were renamed in a vault.
- **If you use a vault**: once this version has changed something in a vault in Google Drive, older versions refuse that vault, and this can't be undone. If you have your own vault server, make a backup of its vault, then update the server too.
- **If you make work instructions with Instructor**: mirrored and patterned parts have new names in STEP and 3MF files, such as `Coupler:2` instead of `Mirror1`. When a new export is taken over into an existing guide, Instructor Trial 9 and older lose these parts from its steps. Keep a copy of the guide first. `.SPARK` files are not affected.
- **If you come from v0.8.0-review.12 or older**: all files now end in `.SPARK`, and older versions can't open any of them. Your old files still open. Keep a copy of them if you may want to go back.

## Which file do I need?

| Program | For | Processor | Kind of file | File |
| --- | --- | --- | --- | --- |
| Spark Designer | Windows 10 or 11 | Intel or AMD, 64-bit (x64) | Setup (.exe) | `Spark-Designer-{TAG}-windows-x64-setup.exe` |
| Spark Designer | Windows 10 or 11 | Intel or AMD, 64-bit (x64) | Without installing (.zip) | `Spark-Designer-{TAG}-windows-x64.zip` |
| Spark Designer | Ubuntu 24.04, Debian 13, Linux Mint 22, or newer | Intel or AMD, 64-bit (x64) | Package (.deb) | `Spark-Designer-{TAG}-linux-x64.deb` |
| Spark Designer | Fedora 44 or newer, openSUSE Leap 16 or Tumbleweed, Red Hat 10 and its relatives | Intel or AMD, 64-bit (x64) | Package (.rpm) | `Spark-Designer-{TAG}-linux-x64.rpm` |
| Spark Designer | Arch Linux and its relatives, such as Manjaro | Intel or AMD, 64-bit (x64) | Package (.pkg.tar.zst) | `Spark-Designer-{TAG}-linux-x64.pkg.tar.zst` |
| Spark Designer | other Linux systems, at least as new as Ubuntu 24.04 | Intel or AMD, 64-bit (x64) | One file, without installing (.AppImage) | `Spark-Designer-{TAG}-linux-x64.AppImage` |
| Spark Designer | other Linux systems, at least as new as Ubuntu 24.04 | Intel or AMD, 64-bit (x64) | Without installing (.tar.gz) | `Spark-Designer-{TAG}-linux-x64.tar.gz` |
| Spark Designer | Android 9 or newer, tablets and phones | ARM, 64-bit (arm64) | App (.apk) | `Spark-Designer-{TAG}-android-arm64.apk` |
| Spark Vault | Windows 10 or 11 | Intel or AMD, 64-bit (x64) | Setup (.exe) | `Spark-Vault-{TAG}-windows-x64-setup.exe` |
| Spark Vault | Ubuntu 24.04, Debian 13, Linux Mint 22, or newer | Intel or AMD, 64-bit (x64) | Package (.deb) | `Spark-Vault-{TAG}-linux-x64.deb` |
| Spark Vault | Fedora 44 or newer, openSUSE Leap 16 or Tumbleweed, Red Hat 10 and its relatives | Intel or AMD, 64-bit (x64) | Package (.rpm) | `Spark-Vault-{TAG}-linux-x64.rpm` |
| Spark Vault | Arch Linux and its relatives, such as Manjaro | Intel or AMD, 64-bit (x64) | Package (.pkg.tar.zst) | `Spark-Vault-{TAG}-linux-x64.pkg.tar.zst` |
| Spark Vault | other Linux systems, at least as new as Ubuntu 24.04 | Intel or AMD, 64-bit (x64) | One file, without installing (.AppImage) | `Spark-Vault-{TAG}-linux-x64.AppImage` |
| Spark Vault | Android 9 or newer, tablets and phones | ARM, 64-bit (arm64) | App (.apk) | `Spark-Vault-{TAG}-android-arm64.apk` |
| Source code of CalculiX | programmers | Not needed to use Spark Designer | Archive (.tar) | `Spark-Designer-{TAG}-calculix-source.tar` |
| Source code of KiCad | programmers | Not needed to use Spark Designer | Archive (.tar) | `Spark-Designer-{TAG}-kicad-source.tar` |

- **Most Windows and Linux computers have an Intel or AMD processor.** On Windows, look at **Settings > System > About > System type**: "x64-based processor" is the right one.
- **Windows on ARM** (such as computers with a Snapdragon processor): there is no version for it yet. Windows 11 on ARM can run programs for x64, but Spark Designer was never tried there. Windows 10 on ARM can't.
- There is no version for 32-bit Windows, for Linux on ARM (such as a Raspberry Pi), or for Mac and iPad.

## Install

- **Windows 10 or 11 (Intel or AMD, 64-bit)**: Start `Spark-Designer-{TAG}-windows-x64-setup.exe` and follow its steps.
  - The setup is not signed, so Windows may show "Windows protected your PC". Choose **More info**, then **Run anyway**.
  - If Microsoft's Visual C++ runtime is missing, the setup downloads it from Microsoft. If that fails, install the free [Visual C++ Redistributable](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist) (the X64 file) yourself.
  - To remove Spark Designer, use **Installed apps** in the Windows settings.
  - Without installing: extract `Spark-Designer-{TAG}-windows-x64.zip` to a folder of your own and start `SparkDesigner.exe`.
- **Linux (Intel or AMD, 64-bit)**: Run the line for your system in the folder of the file.
  - Ubuntu, Debian, Linux Mint: `sudo apt install ./Spark-Designer-{TAG}-linux-x64.deb`
  - Fedora, Red Hat 10 and its relatives: `sudo dnf install --nogpgcheck ./Spark-Designer-{TAG}-linux-x64.rpm`
  - openSUSE: `sudo zypper install --allow-unsigned-rpm ./Spark-Designer-{TAG}-linux-x64.rpm`
  - Arch Linux, Manjaro: `sudo pacman -U ./Spark-Designer-{TAG}-linux-x64.pkg.tar.zst`
  - Other systems: allow `Spark-Designer-{TAG}-linux-x64.AppImage` to run as a program (`chmod +x`), then start it. Or extract the `.tar.gz` file and start `bin/SparkDesigner`.
  - The packages are not signed yet, so your system may warn you.
- **Android 9 or newer (tablets and phones with ARM, 64-bit)**: Open `Spark-Designer-{TAG}-android-arm64.apk` on the device and allow the installation.
  - Remove the app of an older version first, because Android does not install this one over it. **That deletes everything that is only inside the app**: models, recovery copies, settings, the connection to your vault, and copies of vault files that you changed. So export your models or check them in to your vault first, and connect to the vault again afterwards.
  - On phones, Spark Designer only shows models and drawings.
- **Checking a download**: GitHub shows the SHA-256 checksum of each file in the list below. On Linux, `sha256sum` and the name of the file shows the one of your download.
- **Spark Vault as a program of its own**: you only need it to work with a vault without opening Spark Designer first. Its files start with `Spark-Vault-{TAG}` and are installed in the same way.

## New since v0.8.0-review.15

- **New name, logo and numbers**: SPARK3D is now called Spark Designer. Versions are numbered by year, month and build, so 2027.1.1 is the first build of January 2027. Spark Vault has the same number.
- **Annotations instead of a drawing**: views that keep the camera, a section and their annotations, a callout for a whole hole, and an inspection list as a table or a QIF file. Web Page saves the model with its annotations as one file for every browser. Open Faces shows what has no size or place yet. STEP files hold much more of it.
- **Find Features on imported parts**: equal holes, posts and spokes come back as patterns, walls as a Shell, threads as a Coil, and sizes that belong together are tied.
- **Holes stay in place**: holes and sketches stay on their face when the size of a part changes. Before, they could jump to another wall, for example after a Shell.
- **Buildings**: a building starts in a document of its own, IFC files open with File > Open, and the workspace Building begins on the Building tab.
- **Blueprint**: a third theme beside Light and Dark.
- **Fasteners in many holes at once**, and motors, servos, batteries and electronics for models in the Content Center.
- **Cut Parts** takes rods, tubes and other parts as tools, without a sketch.
- **Vehicles**: a calculator for wheels and tracks, and a Track made of links.
- **Aircraft and rockets**: pitch and blades of propellers, stall speed, center of gravity, two parachutes, and rail buttons.
- **KiCad** gets the libraries of SparkFun and Espressif, and your own from a folder.
- **PLC programs** can be written and checked in Simulate Circuit.
- **Spark Vault** shows the pages of PDF files, web pages and texts, and the steps of work instructions.
- **Welds** end at the edges of their parts.
- **Android**: long menus and the manual scroll with a finger, and opening a window with a screen reader no longer ends the app.

## Good to know

- The manual and the About window are in the app.
- The videos of the examples in the manual are not on the internet yet. On Windows and Linux, a click on one asks for a folder with the videos. On Android, it only shows a message.
- **Check every G-code program before you cut with it**, first without material. The CAM tab was tested with its own simulator only, not on a real machine.
- The Building tab's results for structure, energy, ducts and electricity are first estimates and no proof for a building permit.
- The strength and life of welds are an aid for the design and no proof. Enter loads that have their safety factors in them. For plug, spot, seam, flare, back, edge and surfacing welds, Spark Designer gives only the force.
- The new vault commands were tried with test vaults only. Make a backup or keep copies of your files before you use them with a vault that matters.
- Older versions can't open files with solid welds, drawings with views of a building, or presentations with instructions from Instructor.
- The Android app was tried on simulated devices only. CAM isn't offered there, and studies can't be made there.
- Some pictures in the manual still show the old name PDM, the old ribbon and the old Home page.
- Some damaged IGES files can still keep Spark Designer busy without an end.
- [CHANGELOG.md](https://github.com/jraya113/SPARK3D/blob/{COMMIT}/CHANGELOG.md) lists what changed.
- Most simulations use CalculiX. It is in every download for Windows and Linux. `Spark-Designer-{TAG}-calculix-source.tar` holds its source code, and that of the small program that starts the AppImage. You don't need it to use Spark Designer.
- KiCad 10 with its parts libraries is in every download of Spark Designer for Windows and Linux, which makes them larger: the Windows setup by about 0.6 GB, the Linux ones by about 0.5 GB. The libraries of SparkFun and Espressif add another 0.07 GB. `Spark-Designer-{TAG}-kicad-source.tar` holds its source code. On Linux it needs the package `fuse3`, which the `.deb`, `.rpm` and Arch packages install. On Windows, add-ons of KiCad that need the Python package numpy do not run in it. Install KiCad from [kicad.org](https://www.kicad.org) for them.
- Air and water flow needs OpenFOAM, which is not in the download.

## License

Spark Designer is free software under the GNU General Public License, version 3. The license texts of Spark Designer and of the open source software it uses are in the download. The source code of this version is [here](https://github.com/jraya113/SPARK3D/tree/{COMMIT}).
