**Early review version. It is for trying out and can have bugs, so keep copies of your work.**

## Before you update

- **Update all your computers, tablets and phones together.** Older versions can't read everything that this version saves. SPARK3D, Spark Vault and a vault server must all have the same version, because older ones don't find parts that were renamed in a vault.
- **If you use a vault**: once this version has changed something in a vault in Google Drive, older versions refuse that vault, and this can't be undone. If you have your own vault server, make a backup of its vault, then update the server too.
- **If you make work instructions with Instructor**: mirrored and patterned parts have new names in STEP and 3MF files, such as `Coupler:2` instead of `Mirror1`. When a new export is taken over into an existing guide, Instructor Trial 9 and older lose these parts from its steps. Keep a copy of the guide first. `.SPARK` files are not affected.
- **If you come from v0.8.0-review.12 or older**: all files now end in `.SPARK`, and older versions can't open any of them. Your old files still open. Keep a copy of them if you may want to go back.

## Which file do I need?

| Program | For | Processor | Kind of file | File |
| --- | --- | --- | --- | --- |
| SPARK3D | Windows 10 or 11 | Intel or AMD, 64-bit (x64) | Setup (.exe) | `SPARK3D-{TAG}-windows-x64-setup.exe` |
| SPARK3D | Windows 10 or 11 | Intel or AMD, 64-bit (x64) | Without installing (.zip) | `SPARK3D-{TAG}-windows-x64.zip` |
| SPARK3D | Ubuntu 24.04, Debian 13, Linux Mint 22, or newer | Intel or AMD, 64-bit (x64) | Package (.deb) | `SPARK3D-{TAG}-linux-x64.deb` |
| SPARK3D | Fedora 44 or newer, openSUSE Leap 16 or Tumbleweed, Red Hat 10 and its relatives | Intel or AMD, 64-bit (x64) | Package (.rpm) | `SPARK3D-{TAG}-linux-x64.rpm` |
| SPARK3D | Arch Linux and its relatives, such as Manjaro | Intel or AMD, 64-bit (x64) | Package (.pkg.tar.zst) | `SPARK3D-{TAG}-linux-x64.pkg.tar.zst` |
| SPARK3D | other Linux systems, at least as new as Ubuntu 24.04 | Intel or AMD, 64-bit (x64) | One file, without installing (.AppImage) | `SPARK3D-{TAG}-linux-x64.AppImage` |
| SPARK3D | other Linux systems, at least as new as Ubuntu 24.04 | Intel or AMD, 64-bit (x64) | Without installing (.tar.gz) | `SPARK3D-{TAG}-linux-x64.tar.gz` |
| SPARK3D | Android 9 or newer, tablets and phones | ARM, 64-bit (arm64) | App (.apk) | `SPARK3D-{TAG}-android-arm64.apk` |
| Spark Vault | Windows 10 or 11 | Intel or AMD, 64-bit (x64) | Setup (.exe) | `Spark-Vault-{TAG}-windows-x64-setup.exe` |
| Spark Vault | Ubuntu 24.04, Debian 13, Linux Mint 22, or newer | Intel or AMD, 64-bit (x64) | Package (.deb) | `Spark-Vault-{TAG}-linux-x64.deb` |
| Spark Vault | Fedora 44 or newer, openSUSE Leap 16 or Tumbleweed, Red Hat 10 and its relatives | Intel or AMD, 64-bit (x64) | Package (.rpm) | `Spark-Vault-{TAG}-linux-x64.rpm` |
| Spark Vault | Arch Linux and its relatives, such as Manjaro | Intel or AMD, 64-bit (x64) | Package (.pkg.tar.zst) | `Spark-Vault-{TAG}-linux-x64.pkg.tar.zst` |
| Spark Vault | other Linux systems, at least as new as Ubuntu 24.04 | Intel or AMD, 64-bit (x64) | One file, without installing (.AppImage) | `Spark-Vault-{TAG}-linux-x64.AppImage` |
| Spark Vault | Android 9 or newer, tablets and phones | ARM, 64-bit (arm64) | App (.apk) | `Spark-Vault-{TAG}-android-arm64.apk` |
| Source code of CalculiX | programmers | Not needed to use SPARK3D | Archive (.tar) | `SPARK3D-{TAG}-calculix-source.tar` |
| Source code of KiCad | programmers | Not needed to use SPARK3D | Archive (.tar) | `SPARK3D-{TAG}-kicad-source.tar` |

- **Most Windows and Linux computers have an Intel or AMD processor.** On Windows, look at **Settings > System > About > System type**: "x64-based processor" is the right one.
- **Windows on ARM** (such as computers with a Snapdragon processor): there is no version for it yet. Windows 11 on ARM can run programs for x64, but SPARK3D was never tried there. Windows 10 on ARM can't.
- There is no version for 32-bit Windows, for Linux on ARM (such as a Raspberry Pi), or for Mac and iPad.

## Install

- **Windows 10 or 11 (Intel or AMD, 64-bit)**: Start `SPARK3D-{TAG}-windows-x64-setup.exe` and follow its steps.
  - The setup is not signed, so Windows may show "Windows protected your PC". Choose **More info**, then **Run anyway**.
  - If Microsoft's Visual C++ runtime is missing, the setup downloads it from Microsoft. If that fails, install the free [Visual C++ Redistributable](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist) (the X64 file) yourself.
  - To remove SPARK3D, use **Installed apps** in the Windows settings.
  - Without installing: extract `SPARK3D-{TAG}-windows-x64.zip` to a folder of your own and start `SPARK3D.exe`.
- **Linux (Intel or AMD, 64-bit)**: Run the line for your system in the folder of the file.
  - Ubuntu, Debian, Linux Mint: `sudo apt install ./SPARK3D-{TAG}-linux-x64.deb`
  - Fedora, Red Hat 10 and its relatives: `sudo dnf install --nogpgcheck ./SPARK3D-{TAG}-linux-x64.rpm`
  - openSUSE: `sudo zypper install --allow-unsigned-rpm ./SPARK3D-{TAG}-linux-x64.rpm`
  - Arch Linux, Manjaro: `sudo pacman -U ./SPARK3D-{TAG}-linux-x64.pkg.tar.zst`
  - Other systems: allow `SPARK3D-{TAG}-linux-x64.AppImage` to run as a program (`chmod +x`), then start it. Or extract the `.tar.gz` file and start `bin/SPARK3D`.
  - The packages are not signed yet, so your system may warn you.
- **Android 9 or newer (tablets and phones with ARM, 64-bit)**: Open `SPARK3D-{TAG}-android-arm64.apk` on the device and allow the installation.
  - Remove an older SPARK3D app first, because Android does not install this one over it. **That deletes everything that is only inside the app**: models, recovery copies, settings, the connection to your vault, and copies of vault files that you changed. So export your models or check them in to your vault first, and connect to the vault again afterwards.
  - On phones, SPARK3D only shows models and drawings.
- **Checking a download**: GitHub shows the SHA-256 checksum of each file in the list below. On Linux, `sha256sum` and the name of the file shows the one of your download.
- **Spark Vault as a program of its own**: you only need it to work with a vault without opening SPARK3D first. Its files start with `Spark-Vault-{TAG}` and are installed in the same way.

## New since v0.8.0-review.14

- **AI Chat**: say what to build or change, and it happens in the window. It works with your own key for Claude, OpenAI, Gemini and others, or with models on your own computer.
- **Motion and Free Mode**: move an assembly under gravity, motors and springs, or let it go and pull its parts with the mouse.
- **More studies**: fatigue, tightened bolts, and Refine, which solves a study again until its highest stress stays the same. A guide shows what to do next, and says in words what the results mean.
- **Solid welds**: fillets, grooves and other welds between parts, with their weight, symbols and ripples. Weld All Joints finds the places. Studies say how much of its strength each weld uses, and how long it lasts.
- **KiCad 10** comes with SPARK3D and opens from the Electronics tab, with its parts libraries and those of SparkFun and Espressif.
- **Add-ons that come with SPARK3D**: cabinets and kitchens, Gridfinity bins, building bricks, fan guards and steel plates.
- **Spark Vault**: reviews with comments, items and manufacturing lists, rights for each folder, archives, a view in the web browser, e-mail notices, and What Changed between two versions. It has a manual of its own.
- **Parameters across an assembly**: change the sizes of placed parts from the assembly, and let one part follow another.
- **Recovery after a crash**: unsaved changes are copied every minute, and the window shows a picture of each document.
- **Shell, Fillet and Chamfer**: Shell works on more bodies. What would damage a body is refused with a reason.
- **Typing values**: a click into a field selects the whole value, so typing replaces it.
- **More Linux systems**: packages for Fedora, openSUSE, Red Hat 10 and Arch Linux, and a file that runs without installing.
- **Check for Updates**: SPARK3D says when there is a new version and opens its download page.

## Good to know

- The manual and the About window are in the app.
- The videos of the examples in the manual are not on the internet yet. On Windows and Linux, a click on one asks for a folder with the videos. On Android, it only shows a message.
- **Check every G-code program before you cut with it**, first without material. The CAM tab was tested with its own simulator only, not on a real machine.
- The Building tab's results for structure, energy, ducts and electricity are first estimates and no proof for a building permit.
- The strength and life of welds are an aid for the design and no proof. Enter loads that have their safety factors in them. For plug, spot, seam, flare, back, edge and surfacing welds, SPARK3D gives only the force.
- The new vault commands were tried with test vaults only. Make a backup or keep copies of your files before you use them with a vault that matters.
- Older versions can't open files with solid welds, drawings with views of a building, or presentations with instructions from Instructor.
- The Android app was tried on simulated devices only. CAM isn't offered there, and studies can't be made there.
- Some pictures in the manual still show the old name PDM, the old ribbon and the old Home page.
- Some damaged IGES files can still keep SPARK3D busy without an end.
- [CHANGELOG.md](https://github.com/jraya113/SPARK3D/blob/{COMMIT}/CHANGELOG.md) lists what changed.
- Most simulations use CalculiX. It is in every download for Windows and Linux. `SPARK3D-{TAG}-calculix-source.tar` holds its source code, and that of the small program that starts the AppImage. You don't need it to use SPARK3D.
- KiCad 10 with its parts libraries is in every download of SPARK3D for Windows and Linux, which makes them larger: the Windows setup by about 0.6 GB, the Linux ones by about 0.5 GB. The libraries of SparkFun and Espressif add another 0.07 GB. `SPARK3D-{TAG}-kicad-source.tar` holds its source code. On Linux it needs the package `fuse3`, which the `.deb`, `.rpm` and Arch packages install. On Windows, add-ons of KiCad that need the Python package numpy do not run in it. Install KiCad from [kicad.org](https://www.kicad.org) for them.
- Air and water flow needs OpenFOAM, which is not in the download.

## License

SPARK3D is free software under the GNU General Public License, version 3. The license texts of SPARK3D and of the open source software it uses are in the download. The source code of this version is [here](https://github.com/jraya113/SPARK3D/tree/{COMMIT}).
