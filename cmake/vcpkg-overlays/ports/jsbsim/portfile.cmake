# JSBSim is not in vcpkg. This port downloads the pinned release and builds it without patches.
# Always static: on Windows its DLL exports only part of the classes.
vcpkg_check_linkage(ONLY_STATIC_LIBRARY)

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO JSBSim-Team/jsbsim
    REF "v${VERSION}"
    SHA512 9d3c38c19178e580ede7224fd5840321a9e07220e261182c8853e4d96cba1504aa892b70022e8781adb7076400790107da7ee58c0a9f692ca8fe59d480745f0f
    HEAD_REF master
)

vcpkg_cmake_configure(
    SOURCE_PATH "${SOURCE_PATH}"
    OPTIONS
        -DSYSTEM_EXPAT=ON
        -DBUILD_DOCS=OFF
        -DBUILD_PYTHON_MODULE=OFF
        -DCMAKE_DISABLE_FIND_PACKAGE_CxxTest=ON
        -DCMAKE_DISABLE_FIND_PACKAGE_PkgConfig=ON
)
vcpkg_cmake_install()
vcpkg_cmake_config_fixup(CONFIG_PATH lib/cmake/JSBSim)

# Only the library is needed, not the command line program.
file(REMOVE_RECURSE
    "${CURRENT_PACKAGES_DIR}/bin"
    "${CURRENT_PACKAGES_DIR}/debug/bin"
    "${CURRENT_PACKAGES_DIR}/debug/include"
)

vcpkg_install_copyright(FILE_LIST
    "${SOURCE_PATH}/COPYING"
    "${SOURCE_PATH}/src/GeographicLib/LICENSE.txt"
)
