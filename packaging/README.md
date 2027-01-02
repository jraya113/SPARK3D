# Installers

`scripts/make_installer.py` turns the folder that `cmake --install` fills into an installer. GitHub does this for every version, and also installs, starts and removes the app each time.

| System | Installer | Made with | Where it puts the app |
| --- | --- | --- | --- |
| Windows | `Spark-Designer-<version>-windows-x64-setup.exe` | NSIS, pinned in `tools-manifest.json` | `%LOCALAPPDATA%\Programs\Spark Designer`, for the current user, without administrator rights |
| Debian, Ubuntu | `Spark-Designer-<version>-linux-x64.deb` | `dpkg-deb` | `/opt/spark-designer`, for everyone |
| Fedora, openSUSE, Red Hat | `Spark-Designer-<version>-linux-x64.rpm` | `rpmbuild` | as above |
| Arch | `Spark-Designer-<version>-linux-x64.pkg.tar.zst` | `bsdtar` and `zstd` | as above |
| Other Linux systems | `Spark-Designer-<version>-linux-x64.AppImage` | `mksquashfs`, and the start program that `tools-manifest.json` pins | nowhere, it runs from its file |
| Windows, Spark Vault | `Spark-Vault-<version>-windows-x64-setup.exe` | as above | `%LOCALAPPDATA%\Programs\Spark Vault` |
| Linux, Spark Vault | `Spark-Vault-<version>-linux-x64` with the same four endings | as above | `/opt/spark-vault` |

Spark Vault, the program of its own, is a component that a normal install leaves out:

```
cmake --install <build folder> --prefix package/SparkVault --component SparkVault
python scripts/make_installer.py windows package/SparkVault Spark-Vault-setup.exe --app spark-vault --tag v1.2.3 --runtime 14.50
python scripts/make_installer.py linux package/SparkVault Spark-Vault.deb --app spark-vault --tag v1.2.3
```

`scripts/make_linux_packages.sh` makes all Linux files of a version at once, on Ubuntu 24.04:

```
scripts/make_linux_packages.sh v1.2.3 package/SparkDesigner package/SparkVault release
```

Its Android app is the target `spark3d_vault_program_make_apk`. Sign it with the same key as Spark Designer.

- `windows/setup.nsi` is the Windows installer of Spark Designer and `windows/vault-setup.nsi` the one of Spark Vault. `windows/common.nsh` holds what both do. `windows/program.rc.in` gives the programs their icons.
- `linux` holds the menu entries and the file types for Linux, and the licenses of the start program of the AppImages. `scripts/linux_packages.py` makes the packages.
- `scripts/test_linux_package.sh` installs, starts, updates and removes a package in a container of any of these systems. The packages ask for libraries by the version of glibc that they were built with, so build them on Ubuntu 24.04 and nothing newer.
- `release-notes.md` is the text of every GitHub release. The release workflow fills in the version and the commit. Its table says which system and processor each file is for. `scripts/release_files.py` makes the names from it that GitHub shows in the list of files, so a new kind of file needs a row there first. To upload one by hand: `gh release upload v1.2.3 "$(python3 scripts/release_files.py v1.2.3 FILE)"`.
- `scripts/make_logo.py` draws the logo, the app icons and the side picture as SVG files. Change the script, not the files, and then make the pictures below again.
- `app-icon.ico` is made from `app-icon-small.svg` in the sizes 16, 20, 24, 32, 40 and 48, and from `app-icon.svg` in 64, 128 and 256. The iPad still has the icon of the first logo. `vault-icon.ico`, the icon of Spark Vault, is made in the same way from `vault-icon-small.svg` and `vault-icon.svg`. Android's `ic_launcher_foreground.png` (432 pixels) is made from `android-icon.svg`, and `windows/setup-side.bmp` from `windows/setup-side.svg` with 256 colors. The same goes for `vault-android-icon.svg` (`/android/vault`) and `windows/vault-setup-side.svg`.
- `scripts/test_installer.ps1` tests the Windows installer, and with `-Product "Spark Vault"` the one of Spark Vault. It installs into the account that runs it, so use a test computer.

CalculiX is in the packages for Windows and Linux, in `toolchains/calculix`, with its license texts in `licenses/calculix`. The GPL asks for its source code beside every download that has it, so `scripts/make_calculix_source.py` packs that from the addresses in `tools-manifest.json`. The start program of the AppImages holds libfuse under the LGPL, so its sources are packed there too. `scripts/check_solver.py` bends, shakes, buckles and heats a beam with the CalculiX of a finished package. With `--large`, it checks a study of almost a million nodes instead.

KiCad is in the packages of Spark Designer for Windows and Linux, in `toolchains/kicad`, unchanged but without Microsoft's runtime DLLs, with its licenses and credits in `licenses/kicad`. `scripts/make_kicad_source.py` packs its source code, which the GPL asks for beside every download that has it. The Windows setup packs its files one by one when KiCad is there, because NSIS cannot keep more than 2 GB together, and lets people leave KiCad out. On Linux, KiCad is an AppImage, so the packages need `fuse3`.

The libraries of SparkFun and Espressif for KiCad are in `toolchains/kicad-libraries` and belong to the same choice in the Windows setup. `scripts/setup_kicad_libraries.py` gets them, which `scripts/setup_tools` calls for the tool `kicad-libraries`. Before you add a library there, check that its license allows it, and add it to `kMakers` in `core/electronics/src/kicad_libraries.cpp`, to `cmake/InstallApp.cmake` and to the credits in `kicad/README.txt`. A new version of KiCad needs a new list of names in `core/electronics/src/kicad_library_names.cpp`.

`scripts/build_calculix.py` builds that `ccx.exe`, and with `--system linux` the `ccx` for Linux, on Ubuntu 24.04, with the recipe in `calculix`. It uses arpack-ng instead of the old ARPACK, whose license is not clear, and it stops if one of the Cephes math functions of MinGW-w64 gets into the program, for the same reason. The sources and the compiler are in `tools-manifest.json` under `windowsBuild` and `linuxBuild`. The same compiler always gives the same file. After a change, raise the number at the end of `archiveName` there, store the new zip file and its source code as a release with that name, and put its checksum into `platforms`.

`cadmpeg`, which reads parts of SolidWorks and Inventor, is in both packages beside the app. `scripts/make_cadmpeg_notices.py` collects the license texts of its libraries into `cadmpeg/THIRD_PARTY_LICENSES.txt`. Run it again when the version in `tools-manifest.json` changes, and correct the folder in `cmake/InstallApp.cmake`.

## Updates

Spark Designer looks for new versions among the published releases on GitHub. It cannot see drafts.

- Configure the build of a release with its tag, `cmake -DSPARK3D_RELEASE=v2027.1.1 <build folder>`. The program then knows which version it is. `make_installer.py --tag` refuses a program that was built with another tag.
- Put all files of the release into one folder and sign them there:

  ```
  python scripts/sign_release.py <folder> --tag v1.2.3 --key <file with the private key>
  ```

  Upload `SHA256SUMS` and `SHA256SUMS.minisig` with the other files. Without them, Spark Designer only shows the page of the release.
- `python scripts/sign_release.py --new-key <file>` makes the key, once, before the first release that can update itself. The private key stays outside of the repository and off GitHub. Keep a second copy of it: without it, installed copies accept no further updates.
- `setup.exe /S /UPDATE` is how Spark Designer starts the setup. It waits until Spark Designer has ended, and starts the new one.

Microsoft's Visual C++ runtime is not in the Windows installer, because the GPL may not allow shipping it with the program. The installer downloads it from Microsoft when it is missing.

When you build a package yourself, keep vcpkg, this repository and the build folder outside of your
home folder. The libraries note the folders they were built in, and those often hold your user name.
`python3 scripts/check_personal_info.py package PATH` finds such places in a finished package.
