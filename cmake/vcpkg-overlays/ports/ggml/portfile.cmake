# Thin vcpkg overlay wrapper for ggml, the math library of whisper.cpp: delegates directly to vcpkg's
# stock portfile (zero copied upstream source, zero copied patches). The stock port leaves out every
# fast instruction of x64 processors, and speech recognition then takes about ten times as long. The
# program checks for AVX2, which processors have since 2013, before it uses whisper.cpp.
if(VCPKG_TARGET_ARCHITECTURE STREQUAL "x64")
    list(APPEND VCPKG_CMAKE_CONFIGURE_OPTIONS
        -DGGML_SSE42=ON -DGGML_AVX=ON -DGGML_AVX2=ON -DGGML_BMI2=ON -DGGML_FMA=ON -DGGML_F16C=ON)
endif()

if(NOT EXISTS "${VCPKG_ROOT_DIR}/ports/ggml/portfile.cmake")
    message(FATAL_ERROR
        "This overlay needs a full vcpkg checkout, but ${VCPKG_ROOT_DIR} has no ports folder. "
        "Point VCPKG_ROOT at a clone of https://github.com/microsoft/vcpkg at the builtin-baseline in vcpkg.json.")
endif()
set(CURRENT_PORT_DIR "${VCPKG_ROOT_DIR}/ports/ggml")
include("${VCPKG_ROOT_DIR}/ports/ggml/portfile.cmake")
