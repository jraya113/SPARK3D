**Early review version. It is for trying out and can have bugs, so keep copies of your work.**

## Install

- **Windows 10 or 11 (64-bit)**: Start `SPARK3D-{TAG}-windows-x64-setup.exe` and follow its steps.
  - The setup is not signed, so Windows may show "Windows protected your PC". Choose **More info**, then **Run anyway**.
  - If Microsoft's Visual C++ runtime is missing, the setup downloads it from Microsoft. If that fails, install the free [Visual C++ Redistributable](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist) (the X64 file) yourself.
  - To remove SPARK3D, use **Installed apps** in the Windows settings.
  - Without installing: extract `SPARK3D-{TAG}-windows-x64.zip` to a folder of your own and start `SPARK3D.exe`.
- **Android tablet or phone (64-bit)**: Open `SPARK3D-{TAG}-android-arm64.apk` on the device, and allow the app you open it with to install apps when Android asks.
- **iPad (iPadOS 17 or later)**: `SPARK3D-{TAG}-ipad-unsigned.ipa` has to be signed while it is installed. From a Windows PC, [these steps](https://github.com/jraya113/SPARK3D/blob/{COMMIT}/ios/README.md) do that with a free Apple account. The app then runs for 7 days and must be installed again. This file can appear later than the others.
- **Linux (x64)**: On Ubuntu 24.04 or newer, run `sudo apt install ./SPARK3D-{TAG}-linux-x64.deb` in the folder of the file. On other systems, extract the `.tar.gz` file and start `bin/SPARK3D`.

## Good to know

- The manual and the About window are in the app.
- [CHANGELOG.md](https://github.com/jraya113/SPARK3D/blob/{COMMIT}/CHANGELOG.md) lists what changed.
- Simulations need CalculiX, which is not in the download. The iPad app has no meshing or simulation.

## License

SPARK3D is free software under the GNU General Public License, version 3. The license texts of SPARK3D and of the open source software it uses are in the download. The source code of this version is [here](https://github.com/jraya113/SPARK3D/tree/{COMMIT}).
