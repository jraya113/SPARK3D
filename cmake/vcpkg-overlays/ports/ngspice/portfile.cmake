# Thin overlay of vcpkg's own ngspice port for Windows. SourceForge has moved this version to the
# folder of old releases, where the port does not look. This gets the archive from there first, and
# the port then finds it among the downloads, with the same checksum.

if(NOT EXISTS "${VCPKG_ROOT_DIR}/ports/ngspice/portfile.cmake")
    message(FATAL_ERROR
        "This overlay needs a full vcpkg checkout, but ${VCPKG_ROOT_DIR} has no ports folder. "
        "The copy bundled with Visual Studio does not have one. Point VCPKG_ROOT at a clone of "
        "https://github.com/microsoft/vcpkg at the builtin-baseline in vcpkg.json.")
endif()

vcpkg_download_sourceforge(_archive
    REPO ngspice/ng-spice-rework
    REF "old-releases/${VERSION}"
    FILENAME "ngspice-${VERSION}.tar.gz"
    SHA512 fb0960cc9fcde1871fad82571cacebb1f5cce09ee3297cc938a24b88173ed102a2cb3f246599cdfbde7275e45e3d551edd0368e3ba6e79c592937c4cc466325e
)

set(CURRENT_PORT_DIR "${VCPKG_ROOT_DIR}/ports/ngspice")
include("${VCPKG_ROOT_DIR}/ports/ngspice/portfile.cmake")
