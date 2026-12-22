# Builds spark3d-avr, the shared library with simavr. See avr_bridge.h.
#
# This is a project of its own, because on Windows it needs GCC (MinGW) while the rest is built
# with Microsoft's compiler.
cmake_minimum_required(VERSION 3.28)
project(spark3d_avr C)

set(SPARK3D_SIMAVR_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../../external/simavr/simavr" CACHE PATH "Source of simavr")
set(SPARK3D_AVR_OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}" CACHE PATH "Where the library goes")

# simavr's Makefile writes these two headers: which chips there are, and a table of them.
file(GLOB _cores "${SPARK3D_SIMAVR_DIR}/cores/sim_*.c")
if(NOT _cores)
    message(FATAL_ERROR "simavr is missing. Run: git submodule update --init external/simavr")
endif()
set(_config "#pragma once\n#define CONFIG_SIMAVR_VERSION \"1.8\"\n")
set(_declarations "")
set(_table "")
foreach(_core IN LISTS _cores)
    file(STRINGS "${_core}" _kinds REGEX "^avr_kind_t ")
    foreach(_kind IN LISTS _kinds)
        string(REGEX REPLACE "^avr_kind_t +([A-Za-z0-9_]+).*" "\\1" _name "${_kind}")
        string(TOUPPER "${_name}" _upper)
        string(APPEND _config "#define CONFIG_${_upper} 1\n")
        string(APPEND _declarations "extern avr_kind_t ${_name};\n")
        string(APPEND _table "    &${_name},\n")
    endforeach()
endforeach()
set(_generated "${CMAKE_CURRENT_BINARY_DIR}/simavr")
file(CONFIGURE OUTPUT "${_generated}/sim_core_config.h" CONTENT "${_config}")
file(CONFIGURE OUTPUT "${_generated}/sim_core_decl.h" CONTENT
"#pragma once
#include \"sim_core_config.h\"
${_declarations}extern avr_kind_t* avr_kind[];
#ifdef AVR_KIND_DECL
avr_kind_t* avr_kind[] = {
${_table}    NULL
};
#endif
")

file(GLOB _simulator "${SPARK3D_SIMAVR_DIR}/sim/sim_*.c" "${SPARK3D_SIMAVR_DIR}/sim/avr_*.c")
add_library(spark3d_simavr OBJECT ${_cores} ${_simulator})
target_include_directories(spark3d_simavr PUBLIC
    "${SPARK3D_SIMAVR_DIR}/sim" "${SPARK3D_SIMAVR_DIR}/cores" "${_generated}")
set_target_properties(spark3d_simavr PROPERTIES
    C_STANDARD 11 C_EXTENSIONS ON POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
# The source is used as it is, so its warnings are of no use here. The paths of the computer that
# builds it stay out of the library.
target_compile_options(spark3d_simavr PRIVATE -w "-ffile-prefix-map=${SPARK3D_SIMAVR_DIR}=simavr")

add_library(spark3d_avr_bridge SHARED avr_bridge.c $<TARGET_OBJECTS:spark3d_simavr>)
target_include_directories(spark3d_avr_bridge SYSTEM PRIVATE
    "${SPARK3D_SIMAVR_DIR}/sim" "${_generated}")
target_compile_options(spark3d_avr_bridge PRIVATE -Wall -Wextra -Werror)
set_target_properties(spark3d_avr_bridge PROPERTIES
    OUTPUT_NAME "spark3d-avr"
    PREFIX ""
    C_STANDARD 11
    C_EXTENSIONS ON
    C_VISIBILITY_PRESET hidden
    LIBRARY_OUTPUT_DIRECTORY "${SPARK3D_AVR_OUTPUT_DIR}"
    RUNTIME_OUTPUT_DIRECTORY "${SPARK3D_AVR_OUTPUT_DIR}"
)
if(WIN32)
    # No extra DLLs of MinGW beside it.
    target_link_libraries(spark3d_avr_bridge PRIVATE ws2_32)
    target_link_options(spark3d_avr_bridge PRIVATE -static)
else()
    target_link_libraries(spark3d_avr_bridge PRIVATE m)
endif()
