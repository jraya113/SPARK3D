# Thin vcpkg overlay wrapper for Gmsh: delegates directly to vcpkg's stock portfile
# (zero copied upstream source, zero copied patches) while enabling Gmsh's built-in
# 2D/3D mesher (-DENABLE_MESH=ON) and C++17 compatibility with OCCT 8.0.1.

list(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS
    -DENABLE_MESH=ON
    -DENABLE_EIGEN=ON
    "-DCMAKE_PROJECT_gmsh_INCLUDE=${CMAKE_CURRENT_LIST_DIR}/cxx17_for_occt8.cmake"
)

# Delegate to stock vcpkg portfile so upstream archive, SHA512, and patches stay canonical.
set(CURRENT_PORT_DIR "${VCPKG_ROOT_DIR}/ports/gmsh")
include("${VCPKG_ROOT_DIR}/ports/gmsh/portfile.cmake")
