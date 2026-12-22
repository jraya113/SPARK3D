# SPARK3D Android arm64-v8a overlay triplet (API 28+, which Qt needs, and OpenGL ES).
# Consumed automatically via VCPKG_OVERLAY_TRIPLETS in CMakePresets.json.

set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_BUILD_TYPE release)

set(VCPKG_CMAKE_SYSTEM_NAME Android)
set(VCPKG_CMAKE_SYSTEM_VERSION 28)
set(VCPKG_MAKE_BUILD_TRIPLET "--host=aarch64-linux-android")

set(VCPKG_CMAKE_CONFIGURE_OPTIONS -DANDROID_ABI=arm64-v8a)

if(PORT STREQUAL "opencascade")
    list(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS -DUSE_GLES2=ON)
elseif(PORT STREQUAL "vtk")
    # The Android overlay port reads where the ready-made Qt libraries are.
    set(VCPKG_ENV_PASSTHROUGH QT_ANDROID_DIR QT_HOST_PATH)
endif()
