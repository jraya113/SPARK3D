# Overlay for the chronoengine port of vcpkg: two more options on top of the original portfile (unaltered
# upstream source, zero copied patches). By default Chrono uses every instruction of the computer that builds
# it, and the headers ask for the same ones. A release could then stop with an illegal instruction on an
# older processor.
# Without MPI_CXX_FOUND, the package file that Chrono writes cannot be read.
list(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS -DUSE_SIMD=OFF -DMPI_CXX_FOUND=OFF)

if(NOT EXISTS "${VCPKG_ROOT_DIR}/ports/chronoengine/portfile.cmake")
    message(FATAL_ERROR
        "This overlay needs a full vcpkg checkout, but ${VCPKG_ROOT_DIR} has no ports folder. "
        "Point VCPKG_ROOT at a clone of https://github.com/microsoft/vcpkg at the builtin-baseline in vcpkg.json.")
endif()
set(CURRENT_PORT_DIR "${VCPKG_ROOT_DIR}/ports/chronoengine")
include("${VCPKG_ROOT_DIR}/ports/chronoengine/portfile.cmake")
