# Builds the library that runs programs of ESP32 chips, in the folder "esp32" beside the circuit
# program, and puts the fixed start programs of the chips there. esp32sim is written in Rust, so
# this needs cargo. Its source and the start programs come from tools-manifest.json.

set(SPARK3D_ESP32_FOLDER "")
find_path(SPARK3D_ESP32SIM_DIR esp-soc/Cargo.toml
    PATHS "${SPARK3D_SOURCE_DIR}/toolchains/esp32sim/0.4.0-5f5bc34/esp32sim-5f5bc3414096baccdae23b1a2337aec0b02520e3" NO_DEFAULT_PATH
    DOC "Folder with the source of esp32sim")
find_path(SPARK3D_ESP32_ROM_DIR esp32_rev300_rom.elf
    PATHS "${SPARK3D_SOURCE_DIR}/toolchains/esp-rom-elfs/20241011" NO_DEFAULT_PATH
    DOC "Folder with the start programs of the ESP32 chips")
find_program(SPARK3D_CARGO cargo HINTS "$ENV{CARGO_HOME}/bin" "$ENV{HOME}/.cargo/bin" "$ENV{USERPROFILE}/.cargo/bin")
if(SPARK3D_ESP32SIM_DIR AND SPARK3D_ESP32_ROM_DIR AND SPARK3D_CARGO)
    set(SPARK3D_ESP32_FOLDER "${SPARK3D_BINARY_DIR}/ui/shell/esp32")
    set(SPARK3D_ESP32_SOURCE "${CMAKE_CURRENT_LIST_DIR}/esp32")
    set(_build "${CMAKE_CURRENT_BINARY_DIR}/esp32")
    configure_file("${SPARK3D_ESP32_SOURCE}/Cargo.toml.in" "${_build}/Cargo.toml" @ONLY)
    if(WIN32)
        set(_built "${_build}/target/release/spark3d_esp32.dll")
        set(_library "${SPARK3D_ESP32_FOLDER}/spark3d-esp32.dll")
        set(_flags "'-Ctarget-feature=+crt-static', ")
    else()
        set(_built "${_build}/target/release/libspark3d_esp32.so")
        set(_library "${SPARK3D_ESP32_FOLDER}/spark3d-esp32.so")
        set(_flags "")
    endif()
    # The library must not hold the folders of the computer that built it.
    foreach(_folder IN ITEMS "${SPARK3D_ESP32SIM_DIR}" "${SPARK3D_ESP32_SOURCE}" "${_build}")
        file(TO_NATIVE_PATH "${_folder}" _native)
        string(APPEND _flags "'--remap-path-prefix=${_folder}=esp32', '--remap-path-prefix=${_native}=esp32', ")
    endforeach()
    # On Windows, another program with the name link.exe can come first in the PATH: Git's Bash has one.
    set(_linker "")
    if(MSVC)
        string(REPLACE "\\" "/" _linker "${CMAKE_LINKER}")
        set(_linker "[target.x86_64-pc-windows-msvc]\nlinker = '${_linker}'\n")
    endif()
    file(CONFIGURE OUTPUT "${_build}/.cargo/config.toml" CONTENT "[build]\nrustflags = [@_flags@]\n@_linker@" @ONLY)
    set(_roms "")
    foreach(_rom esp32_rev300 esp32s3_rev0 esp32c3_rev3 esp32c6_rev0)
        list(APPEND _roms "${SPARK3D_ESP32_ROM_DIR}/${_rom}_rom.elf")
    endforeach()
    add_custom_command(OUTPUT "${_library}"
        COMMAND "${SPARK3D_CARGO}" build --release --offline --quiet --target-dir "${_build}/target"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${SPARK3D_ESP32_FOLDER}"
        COMMAND ${CMAKE_COMMAND} -E copy ${_roms} "${SPARK3D_ESP32_FOLDER}"
        COMMAND ${CMAKE_COMMAND} -E copy "${_built}" "${_library}"
        DEPENDS "${SPARK3D_ESP32_SOURCE}/src/lib.rs" "${_build}/Cargo.toml"
        WORKING_DIRECTORY "${_build}"
        VERBATIM)
    add_custom_target(spark3d_esp32_library DEPENDS "${_library}")
    add_dependencies(spark3d_circuit_program spark3d_esp32_library)
elseif(SPARK3D_REQUIRE_DEPS)
    message(FATAL_ERROR "esp32sim, the start programs of the ESP32 or cargo was not found (SPARK3D_REQUIRE_DEPS). "
        "Run scripts/setup_tools with the tool \"esp32sim\", and install Rust from rustup.rs.")
else()
    message(STATUS "esp32sim or cargo was not found: programs of an ESP32 cannot be simulated")
endif()

# For the installation of the app.
set_property(GLOBAL PROPERTY SPARK3D_ESP32_FOLDER "${SPARK3D_ESP32_FOLDER}")
set_property(GLOBAL PROPERTY SPARK3D_ESP32SIM_LICENSE "${SPARK3D_ESP32SIM_DIR}/LICENSE")
