# Puts what simulates the chip of a Raspberry Pi Pico beside the circuit program: rp2040js, which
# comes from tools-manifest.json, and SPARK3D's link to it. Node.js runs both, and the user installs that.

set(SPARK3D_PICO_FOLDER "")
find_path(SPARK3D_RP2040JS_DIR dist/esm/index.js
    PATHS "${SPARK3D_SOURCE_DIR}/toolchains/rp2040js/1.4.4/package" NO_DEFAULT_PATH
    DOC "Folder of rp2040js, with its package.json")
if(SPARK3D_RP2040JS_DIR)
    set(SPARK3D_PICO_FOLDER "${SPARK3D_BINARY_DIR}/ui/shell/pico")
    set(_link "${CMAKE_CURRENT_LIST_DIR}/program/pico_chip.mjs")
    add_custom_command(OUTPUT "${SPARK3D_PICO_FOLDER}/pico_chip.mjs"
        COMMAND ${CMAKE_COMMAND} -E copy_directory "${SPARK3D_RP2040JS_DIR}/dist/esm" "${SPARK3D_PICO_FOLDER}/rp2040js/dist/esm"
        COMMAND ${CMAKE_COMMAND} -E copy "${SPARK3D_RP2040JS_DIR}/package.json" "${SPARK3D_RP2040JS_DIR}/LICENSE" "${SPARK3D_PICO_FOLDER}/rp2040js"
        COMMAND ${CMAKE_COMMAND} -E copy "${_link}" "${SPARK3D_PICO_FOLDER}"
        DEPENDS "${_link}" "${SPARK3D_RP2040JS_DIR}/package.json"
        VERBATIM)
    add_custom_target(spark3d_pico_files DEPENDS "${SPARK3D_PICO_FOLDER}/pico_chip.mjs")
    add_dependencies(spark3d_circuit_program spark3d_pico_files)
elseif(SPARK3D_REQUIRE_DEPS)
    message(FATAL_ERROR "rp2040js was not found (SPARK3D_REQUIRE_DEPS). Run scripts/setup_tools with the tool \"rp2040js\".")
else()
    message(STATUS "rp2040js was not found: programs of a Raspberry Pi Pico cannot be simulated")
endif()

# For the installation of the app.
set_property(GLOBAL PROPERTY SPARK3D_PICO_FOLDER "${SPARK3D_PICO_FOLDER}")
