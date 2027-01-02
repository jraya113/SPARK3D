# Spark Designer

<img src="ui/icons/logo.svg" alt="Spark Designer in gold letters on royal blue, with a spark in the A" width="420">

Until v0.8.0-review.15, Spark Designer was called SPARK3D. The code and the addresses still use that name.

Modular C++20 CAD/CAE platform with a headless geometry and simulation engine, unified VTK + Open CASCADE viewport, and a switchable Desktop/Tablet Qt 6 UI.

See [CLAUDE.md](CLAUDE.md) for mandatory engineering, architecture, and dependency governance rules, and [CONTRIBUTING.md](CONTRIBUTING.md) for how to build and test.

## Experimental Parts

These parts are built and tested, but **nothing in the app uses them yet**. Treat them as previews that can change:

- `/core/electronics`: electronic devices made from KiCad circuit boards, and the simulation of their circuits with ngspice and of the programs of their microcontrollers with simavr, with Renode for ARM and RISC-V chips, with rp2040js for the Raspberry Pi Pico, or with esp32sim for the ESP32. Python programs of Raspberry Pi computers run in Python, which the user installs, with stand-ins for its pins and its clock. Spark Designer runs programs of logic controllers (PLCs) in Structured Text itself. esp32sim is written in Rust, so building with it needs cargo. On Windows, simavr is built with MinGW-w64 GCC. Without it, everything else still builds.
- `/core/aircraft`: airplanes and drones. It calculates the airflow around wings with flow5 and flies airplanes and drones in JSBSim. `/designs` holds five aircraft to start from.
- `/services/ai`: client for hosted and local language models.
- `/services/voice`: speech to text with a local `whisper.cpp` model, and the commands that people say (Manage > Voice Control). The Wispr Flow provider is a placeholder that does not work yet.
- `/services/automation`: design rules and trade studies.
- `/services/cloud`: file storage and key storage.
- `/services/pdm`: the Spark Vault that keeps every version of the models, its server `spark3d-pdm-server`, and the connection to it.

## Install

Download the file for your computer from the [Releases](https://github.com/jraya113/SPARK3D/releases) page. Versions with `-review` in the name are for trying out and can have bugs, so keep copies of your work. In the names of the files, `x64` stands for 64-bit processors from Intel and AMD, and `arm64` for those of Android tablets and phones. There is no version for Windows on ARM yet.

- **Windows 10 or 11 (Intel or AMD, 64-bit)**: Start the file that ends in `-setup.exe`. It needs no administrator rights, adds Spark Designer to the Start menu and opens Spark Designer files with a double-click. If Microsoft's free Visual C++ runtime is missing, it offers to download it from Microsoft. The program is not signed, so Windows may show "Windows protected your PC". Choose **More info**, then **Run anyway**. A newer version replaces the installed one. To remove Spark Designer, open **Settings > Apps > Installed apps**.
- **Windows without installing**: Extract the `.zip` file to a folder of your own, for example in Documents, and start `SparkDesigner.exe`. If Windows says that `VCRUNTIME140.dll` or `MSVCP140.dll` was not found, install Microsoft's [Visual C++ Redistributable](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist) (the X64 file) and start Spark Designer again. To remove Spark Designer, delete the folder.
- **Ubuntu 24.04, Debian 13, Linux Mint 22, or newer (Intel or AMD, 64-bit)**: Open the `.deb` file with the software center, or run `sudo apt install ./Spark-Designer-<version>-linux-x64.deb` in its folder. Spark Designer is then in the menu and opens Spark Designer files with a double-click. To remove it, run `sudo apt remove spark-designer`.
- **Spark Vault as a program of its own**: The files that start with `Spark-Vault` install only the vault, which opens its files in Spark Designer or in the program for work instructions. Spark Designer has the vault inside and does not need it.
- **Spark Build**: a program of its own for buildings, made from the modules of this repository. See [its repository](https://github.com/jraya113/Spark-Build).
- **Fedora, Red Hat 10 and its relatives**: Run `sudo dnf install --nogpgcheck ./Spark-Designer-<version>-linux-x64.rpm`. On **openSUSE** Leap 16 or Tumbleweed: `sudo zypper install --allow-unsigned-rpm ./Spark-Designer-<version>-linux-x64.rpm`.
- **Arch Linux and its relatives, such as Manjaro**: Run `sudo pacman -U ./Spark-Designer-<version>-linux-x64.pkg.tar.zst`.
- **Other Linux systems (Intel or AMD, 64-bit)**: Allow the `.AppImage` file to run as a program (`chmod +x`) and start it. Nothing is installed. Or extract the `.tar.gz` file and start `bin/SparkDesigner`. All files are built on Ubuntu 24.04 and need a system at least that new.

## Repository Layout

```text
/core               Headless C++ CAD/CAE engine (zero Qt dependencies)
  /kernel           Open CASCADE (OCCT) adapter
  /sketch           2D/3D constraint solver adapter
  /document         OCAF / parametric feature tree & undo/redo
  /io               STEP, IGES, BREP, STL, OBJ, glTF, 3MF, DXF, SVG, 2D/3D PDF
  /bim              Buildings: levels, walls and ducts, IFC files, collisions, schedules and sheets
  /bim_engines      Connects buildings with plans from DXF and DWG, PDF, Open CASCADE and CalculiX
  /meshedit         Joins, cuts, hollows, smooths and repairs meshes
  /meshing          Gmsh C++ bridge
  /solvers          Out-of-process CalculiX & OpenFOAM runners
  /simulation       Studies: loads, supports, CalculiX and OpenFOAM input, results and report
  /presentation     Assembly work instructions, sequencer, MBOM/BOP
/viewport           Unified VTK + OCCT IVtk rendering & ParaView filters
/ui
  /desktop          Autodesk Inventor-style ribbon, model browser, docks
  /tablet           Shapr3D-style minimalist touch/stylus floating menus
  /shell            Shared Qt 6 host with live Desktop <-> Tablet switch button
/services
  /mcp              Model Context Protocol server, for AI assistants that work on the open part
  /ai               Provider-agnostic LLM client (Cloud + Ollama/llama.cpp) (experimental)
  /voice            Speech to text (whisper.cpp; Wispr Flow is a placeholder) and spoken commands
  /automation       The commands of scripts and AI assistants, and trade studies
  /cloud            S3/MinIO storage and QtKeychain (experimental)
/external           Git submodules ONLY for small unaltered upstream libs not in vcpkg
/packaging          Installers for Windows and Linux, and the app icon
/tests              GoogleTest headless geometry, mesh, and solver regression tests
```

The iPad app is described in [ios/README.md](ios/README.md).

## License

Spark Designer is licensed under the [GNU General Public License, version 3](LICENSE). The files for authors of add-ons in `addon-kit` are under the [MIT license](addon-kit/LICENSE) instead. The libraries and tools it uses keep their own licenses, listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

## Dependency Policy

No raw upstream source code or binaries for Open CASCADE, VTK, Qt, Gmsh, CalculiX, or OpenFOAM are committed to this repository. Dependencies are managed strictly through pinned manifests:

- `vcpkg.json` (with a pinned `builtin-baseline`) for C++ library dependencies.
- `tools-manifest.json` for external solvers, toolchains, and out-of-process tools.
- `/external` strictly for Git submodules of small, unaltered upstream libraries not available in vcpkg.
