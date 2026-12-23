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

# Error messages hold the paths of source files. Without this, the app would carry the home folder of
# whoever builds it.
set(_spark3d_places "")
foreach(_place IN ITEMS VCPKG_ROOT_DIR CURRENT_BUILDTREES_DIR CURRENT_PACKAGES_DIR CURRENT_INSTALLED_DIR)
    if(${_place})
        string(APPEND _spark3d_places " -ffile-prefix-map=${${_place}}=/vcpkg")
    endif()
endforeach()
set(VCPKG_C_FLAGS "${_spark3d_places}")
set(VCPKG_CXX_FLAGS "${_spark3d_places}")

if(PORT STREQUAL "opencascade")
    list(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS -DUSE_GLES2=ON)
endif()
if(PORT MATCHES "^(vtk|opencascade)$")
    # VTK is built with the ready-made Qt libraries, and Open CASCADE looks for all that VTK uses.
    set(VCPKG_ENV_PASSTHROUGH QT_ANDROID_DIR QT_HOST_PATH)
    list(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS
        "-DCMAKE_PREFIX_PATH=$ENV{QT_ANDROID_DIR}"
        "-DCMAKE_FIND_ROOT_PATH=$ENV{QT_ANDROID_DIR}"
        "-DQt6_DIR=$ENV{QT_ANDROID_DIR}/lib/cmake/Qt6"
        "-DQT_HOST_PATH=$ENV{QT_HOST_PATH}"
    )
endif()
