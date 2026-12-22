# Settings that the iPad and iPad simulator triplets share.
set(VCPKG_CRT_LINKAGE dynamic)
set(VCPKG_LIBRARY_LINKAGE static)
set(VCPKG_BUILD_TYPE release)

set(VCPKG_CMAKE_SYSTEM_NAME iOS)
set(VCPKG_OSX_DEPLOYMENT_TARGET 18.0)

if(PORT MATCHES "^(vtk|opencascade)$")
    # VTK is built with the ready-made Qt libraries, and Open CASCADE looks for all that VTK uses.
    set(VCPKG_ENV_PASSTHROUGH QT_IOS_DIR QT_HOST_PATH)
    set(VCPKG_CMAKE_CONFIGURE_OPTIONS
        "-DCMAKE_FIND_ROOT_PATH=$ENV{QT_IOS_DIR}"
        "-DQt6_DIR=$ENV{QT_IOS_DIR}/lib/cmake/Qt6"
        "-DQT_HOST_PATH=$ENV{QT_HOST_PATH}"
    )
endif()
