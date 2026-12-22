# SPARK3D Linux x64 overlay triplet: shared libraries, release only.
# Shared because the app relies on Qt plugins and on replaceable LGPL libraries. Debug builds
# of SPARK3D link against the same release libraries, which share one ABI on Linux.

set(VCPKG_TARGET_ARCHITECTURE x64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE dynamic)

set(VCPKG_CMAKE_SYSTEM_NAME Linux)
set(VCPKG_BUILD_TYPE release)
set(VCPKG_FIXUP_ELF_RPATH ON)
