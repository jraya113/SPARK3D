# SPARK3D Android arm64-v8a overlay triplet (API 24+, OpenGL ES, Qt Quick VTK).
# Consumed automatically via VCPKG_OVERLAY_TRIPLETS in CMakePresets.json.
# Passes GLES2 / VTK QtQuick options directly into unaltered vcpkg port builds.

set(VCPKG_TARGET_ARCHITECTURE arm64)
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)

set(VCPKG_CMAKE_SYSTEM_NAME Android)
set(VCPKG_CMAKE_SYSTEM_VERSION 24)
set(VCPKG_MAKE_BUILD_TRIPLET "--host=aarch64-linux-android")

set(VCPKG_CMAKE_CONFIGURE_OPTIONS -DANDROID_ABI=arm64-v8a)

if(PORT STREQUAL "opencascade")
    list(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS
        -DUSE_GLES2=ON
        -DUSE_VTK=ON
    )
elseif(PORT STREQUAL "vtk")
    list(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS
        -DVTK_OPENGL_USE_GLES=ON
        -DVTK_MODULE_ENABLE_VTK_GUISupportQtQuick=YES
        -DVTK_MODULE_ENABLE_VTK_InteractionStyle=YES
    )
endif()
