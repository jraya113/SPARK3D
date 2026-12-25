**Early review version. It is for trying out and can have bugs, so keep copies of your work.**

## Before you update

- **Update all your computers, tablets and phones together.** SPARK3D up to v0.8.0-review.10 can't open files that this version saves, and neither can the Android apps from before.
- **Files have new endings**: `.SPARK` for parts, `.SPARKS` for assemblies, `.SPARKD` for drawings and `.SPARKP` for presentations. Your old files still open. SPARK3D then renames them to the new ending, and assemblies and drawings that use them still find them. Files in a PDM vault and read-only files keep their names.
- **Keep a copy of your old files** if you may want to go back to an older version.

## Install

- **Windows 10 or 11 (64-bit)**: Start `SPARK3D-{TAG}-windows-x64-setup.exe` and follow its steps.
  - The setup is not signed, so Windows may show "Windows protected your PC". Choose **More info**, then **Run anyway**.
  - If Microsoft's Visual C++ runtime is missing, the setup downloads it from Microsoft. If that fails, install the free [Visual C++ Redistributable](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist) (the X64 file) yourself.
  - To remove SPARK3D, use **Installed apps** in the Windows settings.
  - Without installing: extract `SPARK3D-{TAG}-windows-x64.zip` to a folder of your own and start `SPARK3D.exe`.
- **Linux (x64)**: On Ubuntu 24.04 or newer, or Linux Mint 22 or newer, run `sudo apt install ./SPARK3D-{TAG}-linux-x64.deb` in the folder of the file. On other systems, extract the `.tar.gz` file and start `bin/SPARK3D`.
- **Android 9 or newer (64-bit tablets and phones)**: Open `SPARK3D-{TAG}-android-arm64.apk` on the device and allow the installation.
  - Remove an older SPARK3D app first, because Android does not install this one over it. **That deletes the models that are only inside the app**, so save them to another place first: export them or check them in to your PDM vault.
  - On phones, SPARK3D only shows models and drawings.

## Good to know

- The manual and the About window are in the app.
- The videos of the examples in the manual are not on the internet yet. On Windows and Linux, a click on one asks for a folder with the videos. On Android, it only shows a message.
- The newest corrections to frames, welds and bolts passed the automatic tests, but nobody has tried them by hand yet.
- [CHANGELOG.md](https://github.com/jraya113/SPARK3D/blob/{COMMIT}/CHANGELOG.md) lists what changed.
- Most simulations use CalculiX. It is in the Windows download, and the `.deb` file installs it on Ubuntu. With the `.tar.gz` file, install the package `calculix-ccx` or the program `ccx` yourself. `SPARK3D-{TAG}-calculix-source.tar` holds the source code of the CalculiX for Windows. You don't need it to use SPARK3D.
- Air and water flow needs OpenFOAM, which is not in the download.

## License

SPARK3D is free software under the GNU General Public License, version 3. The license texts of SPARK3D and of the open source software it uses are in the download. The source code of this version is [here](https://github.com/jraya113/SPARK3D/tree/{COMMIT}).
