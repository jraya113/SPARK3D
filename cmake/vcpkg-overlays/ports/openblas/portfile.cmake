# Thin vcpkg overlay wrapper for OpenBLAS: delegates directly to vcpkg's stock portfile (zero copied
# upstream source, zero copied patches). By default OpenBLAS is tuned to the computer that builds it,
# and a release built on GitHub could then stop with an illegal instruction on an older processor.
# On Linux, flow5 asks for the feature dynamic-arch instead, which picks the code at run time. Visual
# C++ can't build that.
if(VCPKG_TARGET_IS_WINDOWS AND NOT VCPKG_TARGET_IS_MINGW)
    list(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS -DTARGET=GENERIC)
endif()

if(NOT EXISTS "${VCPKG_ROOT_DIR}/ports/openblas/portfile.cmake")
    message(FATAL_ERROR
        "This overlay needs a full vcpkg checkout, but ${VCPKG_ROOT_DIR} has no ports folder. "
        "Point VCPKG_ROOT at a clone of https://github.com/microsoft/vcpkg at the builtin-baseline in vcpkg.json.")
endif()
set(CURRENT_PORT_DIR "${VCPKG_ROOT_DIR}/ports/openblas")
include("${VCPKG_ROOT_DIR}/ports/openblas/portfile.cmake")
