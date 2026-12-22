# The simulator ends its process on some errors and keeps global state, so SPARK3D loads it only
# in a separate program. Upstream offers this library as a shared one.
set(VCPKG_LIBRARY_LINKAGE dynamic)
set(VCPKG_POLICY_MISMATCHED_NUMBER_OF_BINARIES enabled)

vcpkg_from_sourceforge(
    OUT_SOURCE_PATH SOURCE_PATH
    REPO ngspice/ng-spice-rework
    REF "old-releases/${VERSION}"
    FILENAME "ngspice-${VERSION}.tar.gz"
    SHA512 fb0960cc9fcde1871fad82571cacebb1f5cce09ee3297cc938a24b88173ed102a2cb3f246599cdfbde7275e45e3d551edd0368e3ba6e79c592937c4cc466325e
)

# Release archives hold a ready configure script. Snapshots do not.
set(_autoconfig "")
if(NOT EXISTS "${SOURCE_PATH}/configure")
    set(_autoconfig AUTOCONFIG)
endif()
vcpkg_configure_make(
    SOURCE_PATH "${SOURCE_PATH}"
    ${_autoconfig}
    OPTIONS
        --with-ngshared
        --without-x
        --with-readline=no
        --disable-debug
        --disable-xspice
        --disable-cider
        --disable-openmp
)
vcpkg_install_make()
vcpkg_fixup_pkgconfig()

file(REMOVE_RECURSE
    "${CURRENT_PACKAGES_DIR}/debug/include"
    "${CURRENT_PACKAGES_DIR}/debug/share"
    "${CURRENT_PACKAGES_DIR}/share/man"
)

vcpkg_install_copyright(FILE_LIST "${SOURCE_PATH}/COPYING")
