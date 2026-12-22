# Stock x64-windows without the debug libraries, which halves dependency build time in CI.
# Developer presets keep x64-windows, because MSVC debug builds need debug libraries.

set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)
set(VCPKG_PROVIDED_FORTRAN ON)
set(VCPKG_BUILD_TYPE release)
