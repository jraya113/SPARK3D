**Early review version. It is for trying out and can have bugs, so keep copies of your work.**

## Install

- **Windows 10 or 11 (64-bit)**: Start `SPARK3D-{TAG}-windows-x64-setup.exe` and follow its steps.
  - The setup is not signed, so Windows may show "Windows protected your PC". Choose **More info**, then **Run anyway**.
  - If Microsoft's Visual C++ runtime is missing, the setup downloads it from Microsoft. If that fails, install the free [Visual C++ Redistributable](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist) (the X64 file) yourself.
  - To remove SPARK3D, use **Installed apps** in the Windows settings.
  - Without installing: extract `SPARK3D-{TAG}-windows-x64.zip` to a folder of your own and start `SPARK3D.exe`.
- **Linux (x64)**: On Ubuntu 24.04 or newer, run `sudo apt install ./SPARK3D-{TAG}-linux-x64.deb` in the folder of the file. On other systems, extract the `.tar.gz` file and start `bin/SPARK3D`.

## Good to know

- The manual and the About window are in the app.
- [CHANGELOG.md](https://github.com/jraya113/SPARK3D/blob/{COMMIT}/CHANGELOG.md) lists what changed.
- Most simulations need CalculiX, and air and water flow needs OpenFOAM. Neither is in the download. Cooling with air and impacts work without them.

## License

SPARK3D is free software under the GNU General Public License, version 3. The license texts of SPARK3D and of the open source software it uses are in the download. The source code of this version is [here](https://github.com/jraya113/SPARK3D/tree/{COMMIT}).
