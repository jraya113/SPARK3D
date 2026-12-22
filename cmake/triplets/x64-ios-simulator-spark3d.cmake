# SPARK3D iPad overlay triplet (iphonesimulator): iPadOS 17, the oldest version that Qt 6.11 supports.
# Qt's simulator libraries are x86_64 only. Macs with Apple chips run them through Rosetta.
set(VCPKG_TARGET_ARCHITECTURE x64)
include("${CMAKE_CURRENT_LIST_DIR}/common/ios-spark3d.cmake")
set(VCPKG_OSX_SYSROOT iphonesimulator)
