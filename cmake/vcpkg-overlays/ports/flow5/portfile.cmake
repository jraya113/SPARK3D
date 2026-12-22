# flow5 is not in vcpkg, and its own build files name folders on the author's computer. This port
# downloads a pinned commit (there are no releases) and builds it unchanged with the CMakeLists.txt
# beside this file. The parts that need Qt, which read and write XML files, are left out.
vcpkg_check_linkage(ONLY_STATIC_LIBRARY)

vcpkg_from_github(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO techwinder/flow5
    REF 0b80e7873d06321397df14d063c7049b108d3a12
    SHA512 51f51b500d4b86e63573dc38a92ef2493caa788f2926f2d8064b8360bd7c78202f863ab105563b4340f82df64dd5e342a9ab8decbd2ed82c7be2bbe451398052
    HEAD_REF main
)

file(COPY "${CURRENT_PORT_DIR}/CMakeLists.txt" "${CURRENT_PORT_DIR}/flow5Config.cmake" DESTINATION "${SOURCE_PATH}")
file(COPY "${CURRENT_PORT_DIR}/openblas" DESTINATION "${SOURCE_PATH}/lapack")

vcpkg_cmake_configure(SOURCE_PATH "${SOURCE_PATH}")
vcpkg_cmake_install()
vcpkg_cmake_config_fixup()

file(REMOVE_RECURSE "${CURRENT_PACKAGES_DIR}/debug/include")
vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/LICENSE")
