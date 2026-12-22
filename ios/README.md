# SPARK3D on iPad

The iPad app is the tablet interface (`/ui/tablet`) on the same C++ core as the desktop. It needs an iPad with iPadOS 17 or later. It is built with Qt 6.11, because Qt 6.12 needs iPadOS 18, which older iPads such as the 6th generation do not get.

This folder holds what only the iPad needs: `Info.plist.in`, the app icon, and `app-icon.svg`, from which the icon was made.

## Get the app

Download `SPARK3D-<version>-ipad-unsigned.ipa` from the [releases page](https://github.com/jraya113/SPARK3D/releases). Builds of other commits are under Actions > iPad app, as `package-ipad`.

An iPad only runs apps that are signed with an Apple account, so the file must be signed while it is installed.

## Install it from a Windows PC

[Sideloadly](https://sideloadly.io) signs and installs the file with a free Apple account. It is not made by Apple or by the SPARK3D project.

1. Install the versions of iTunes and iCloud that Sideloadly asks for. The ones from the Microsoft Store do not work.
2. Connect the iPad by USB, and choose Trust on it.
3. Drop the `.ipa` file on Sideloadly, enter an Apple account, and press Start.
4. On the iPad, switch on Settings > Privacy & Security > Developer Mode, and trust the account under Settings > General > VPN & Device Management.

With a free account the app runs for 7 days and must then be installed again. Sideloadly can do that by itself while the PC sees the iPad. With a paid Apple Developer account it lasts up to a year.

## Build it on a Mac

Install Xcode 26, and Qt for iOS and for macOS in the version that `tools-manifest.json` pins for `ios`. Set `QT_IOS_DIR`, `QT_HOST_PATH` and `VCPKG_ROOT`, then run:

```sh
cmake --preset ios-device -DSPARK3D_IOS_TEAM_ID=<your Apple team>
cmake --build build/ios-device --config Release --target spark3d_ext_libslvs
cmake --preset ios-device
cmake --build build/ios-device --config Release --target spark3d_app
```

The preset `ios-simulator` builds for a simulated iPad, and `scripts/run_ipad_simulator.sh` starts the app there.

## What is different on iPad

- Meshing and simulation are left out: Gmsh is not available for iPad, and iPad apps may not start other programs such as CalculiX.
- Files that the user picks may only be opened through Qt, so `ui/desktop/src/picked_file.hpp` gives the core a temporary copy.
- SPARK3D's GPL licence is widely seen as incompatible with the App Store's terms. The sketch solver, libslvs, is also GPL and belongs to other people, so SPARK3D's authors cannot allow the App Store for it.
