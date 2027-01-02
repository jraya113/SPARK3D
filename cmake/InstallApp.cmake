# Installs a self-contained copy of the app: `cmake --install <build folder> --prefix <folder>`.
#
#   Linux:   bin/SparkDesigner, lib/*.so*, <Qt plugins and QML at the same relative path as in Qt>
#   Windows: SparkDesigner.exe and its DLLs side by side, plus the Qt plugins and QML
#
# Libraries are found from the app and the Qt plugins, so a dependency that cannot be resolved
# stops the install instead of producing an archive that does not start.
#
# Microsoft's Visual C++ runtime is left out on purpose, because the GPL may not allow shipping it
# with the program. The README says where to get it.

set(SPARK3D_QT_PREFIX "${QT6_INSTALL_PREFIX}")
set(SPARK3D_QT_PLUGINS "${QT6_INSTALL_PLUGINS}")
set(SPARK3D_QT_QML "${QT6_INSTALL_QML}")

if(WIN32)
    set(SPARK3D_APP_DIR ".")
    set(SPARK3D_LIB_DIR ".")
    set(_spark3d_qt_conf_prefix ".")
else()
    set(SPARK3D_APP_DIR "bin")
    set(SPARK3D_LIB_DIR "lib")
    set(_spark3d_qt_conf_prefix "..")
    set_target_properties(spark3d_app PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
endif()

install(TARGETS spark3d_app RUNTIME DESTINATION "${SPARK3D_APP_DIR}")

# The program that simulates circuits, which the app starts from its own folder.
set(SPARK3D_CIRCUIT_PROGRAM "")
if(TARGET spark3d_circuit_program)
    if(NOT WIN32)
        set_target_properties(spark3d_circuit_program PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
    endif()
    install(TARGETS spark3d_circuit_program RUNTIME DESTINATION "${SPARK3D_APP_DIR}")
    set(SPARK3D_CIRCUIT_PROGRAM "$<TARGET_FILE:spark3d_circuit_program>")
    # The library with simavr, which that program loads from its own folder.
    get_property(_avr_library GLOBAL PROPERTY SPARK3D_AVR_LIBRARY)
    if(_avr_library)
        install(PROGRAMS "${_avr_library}" DESTINATION "${SPARK3D_APP_DIR}")
        install(FILES "${SPARK3D_SOURCE_DIR}/external/simavr/COPYING"
            DESTINATION "licenses" RENAME "simavr.txt")
    endif()
    # What simulates the chip of a Raspberry Pi Pico
    get_property(_pico_folder GLOBAL PROPERTY SPARK3D_PICO_FOLDER)
    if(_pico_folder)
        install(DIRECTORY "${_pico_folder}" DESTINATION "${SPARK3D_APP_DIR}")
        install(FILES "${_pico_folder}/rp2040js/LICENSE"
            DESTINATION "licenses" RENAME "rp2040js.txt")
    endif()
    # What runs Python programs of a Raspberry Pi in step with a circuit
    get_property(_pi_folder GLOBAL PROPERTY SPARK3D_PI_FOLDER)
    if(_pi_folder)
        install(DIRECTORY "${_pi_folder}" DESTINATION "${SPARK3D_APP_DIR}" FILES_MATCHING PATTERN "*.py")
    endif()
    # What simulates ESP32 chips: a library, and the start programs of the chips
    get_property(_esp32_folder GLOBAL PROPERTY SPARK3D_ESP32_FOLDER)
    if(_esp32_folder)
        install(DIRECTORY "${_esp32_folder}" DESTINATION "${SPARK3D_APP_DIR}")
        get_property(_esp32_license GLOBAL PROPERTY SPARK3D_ESP32SIM_LICENSE)
        install(FILES "${_esp32_license}" DESTINATION "licenses" RENAME "esp32sim.txt")
        install(FILES "${SPARK3D_SOURCE_DIR}/core/electronics/esp32/esp-rom-elfs-license.txt" DESTINATION "licenses" RENAME "esp-rom-elfs.txt")
    endif()
endif()

# The extension that connects the Claude desktop app.
get_property(_claude_extension GLOBAL PROPERTY SPARK3D_CLAUDE_EXTENSION)
if(_claude_extension)
    install(FILES "${_claude_extension}" DESTINATION "${SPARK3D_APP_DIR}")
endif()

# The model that voice control recognizes speech with. It comes from tools-manifest.json.
find_file(SPARK3D_SPEECH_MODEL NAMES ggml-small.en-q5_1.bin
    PATHS "${SPARK3D_SOURCE_DIR}/toolchains/speech" NO_DEFAULT_PATH
    DOC "Whisper speech model for voice control")
if(NOT SPARK3D_SPEECH_MODEL)
    if(SPARK3D_REQUIRE_DEPS)
        message(FATAL_ERROR "SPARK3D_REQUIRE_DEPS is ON, but the speech model is missing. Run scripts/setup_tools with the tool \"speech\".")
    endif()
else()
    add_custom_command(TARGET spark3d_app POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:spark3d_app>/speech"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SPARK3D_SPEECH_MODEL}" "$<TARGET_FILE_DIR:spark3d_app>/speech"
        VERBATIM)
    install(FILES "${SPARK3D_SPEECH_MODEL}" DESTINATION "${SPARK3D_APP_DIR}/speech")
endif()

# CalculiX, which calculates most studies. The app looks for it in the folder "toolchains" beside itself.
if(WIN32)
    set(_calculix "win-x64")
else()
    set(_calculix "linux-x64")
endif()
set(_calculix "${SPARK3D_SOURCE_DIR}/toolchains/calculix/2.24.0-spark3d.1/CalculiX-2.24.0-spark3d.1-${_calculix}")
if(EXISTS "${_calculix}/bin/ccx${CMAKE_EXECUTABLE_SUFFIX}")
    install(PROGRAMS "${_calculix}/bin/ccx${CMAKE_EXECUTABLE_SUFFIX}" DESTINATION "${SPARK3D_APP_DIR}/toolchains/calculix")
    install(DIRECTORY "${_calculix}/doc/licenses/" DESTINATION "licenses/calculix")
    install(FILES "${_calculix}/doc/THIRD_PARTY_NOTICES.md" DESTINATION "licenses/calculix")
elseif(SPARK3D_REQUIRE_DEPS)
    message(FATAL_ERROR "SPARK3D_REQUIRE_DEPS is ON, but CalculiX is missing. Run scripts/setup_tools with the tool \"calculix\".")
endif()

# The program that writes crash reports, which the app starts from its own folder.
if(SPARK3D_CRASH_HANDLER)
    install(PROGRAMS "${SPARK3D_CRASH_HANDLER}" DESTINATION "${SPARK3D_APP_DIR}")
endif()

# cadmpeg, which reads parts of SolidWorks and Inventor. The app starts it from its own folder.
set(_cadmpeg "${SPARK3D_SOURCE_DIR}/toolchains/cadmpeg/0.7.15")
if(NOT WIN32)
    string(APPEND _cadmpeg "/cadmpeg-x86_64-unknown-linux-gnu")
endif()
find_program(SPARK3D_CADMPEG_EXECUTABLE NAMES cadmpeg PATHS "${_cadmpeg}" NO_DEFAULT_PATH
    DOC "Reads parts of SolidWorks and Inventor")
if(SPARK3D_CADMPEG_EXECUTABLE)
    get_filename_component(_cadmpeg "${SPARK3D_CADMPEG_EXECUTABLE}" DIRECTORY)
    add_custom_command(TARGET spark3d_app POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SPARK3D_CADMPEG_EXECUTABLE}" "$<TARGET_FILE_DIR:spark3d_app>"
        VERBATIM)
    install(PROGRAMS "${SPARK3D_CADMPEG_EXECUTABLE}" DESTINATION "${SPARK3D_APP_DIR}")
    install(FILES "${_cadmpeg}/LICENSE" DESTINATION "licenses" RENAME "cadmpeg.txt")
    install(FILES "${SPARK3D_SOURCE_DIR}/packaging/cadmpeg/THIRD_PARTY_LICENSES.txt" DESTINATION "licenses" RENAME "cadmpeg-parts.txt")
elseif(SPARK3D_REQUIRE_DEPS)
    message(FATAL_ERROR "SPARK3D_REQUIRE_DEPS is ON, but cadmpeg is missing. Run scripts/setup_tools with the tool \"cadmpeg\".")
endif()

# KiCad, which draws circuits and boards. The app looks for it in the folder "toolchains" beside itself.
set(_kicad "${SPARK3D_SOURCE_DIR}/toolchains/kicad/10.0.9")
if(WIN32 AND EXISTS "${_kicad}/bin/kicad-cli.exe")
    # Without Microsoft's runtime, as said above. The setup gets it from Microsoft, and Windows has the rest.
    # KiCad's numpy has a copy under a name of its own, such as msvcp140-a4c2.dll, and does not work without it.
    install(DIRECTORY "${_kicad}/" DESTINATION "${SPARK3D_APP_DIR}/toolchains/kicad"
        REGEX "/(api-ms-win-|concrt|msvcp|ucrtbase|vcruntime)[^/]*\\.dll$" EXCLUDE)
    set(_has_kicad ON)
elseif(NOT WIN32 AND EXISTS "${_kicad}/kicad-10.0.9-x86_64.AppImage")
    install(PROGRAMS "${_kicad}/kicad-10.0.9-x86_64.AppImage" DESTINATION "${SPARK3D_APP_DIR}/toolchains/kicad")
    set(_has_kicad ON)
elseif(SPARK3D_REQUIRE_DEPS)
    message(FATAL_ERROR "SPARK3D_REQUIRE_DEPS is ON, but KiCad is missing. Run scripts/setup_tools with the tool \"kicad\".")
endif()
if(_has_kicad)
    install(DIRECTORY "${SPARK3D_SOURCE_DIR}/packaging/kicad/" DESTINATION "licenses/kicad")
    # Libraries of other makers, which SPARK3D adds to KiCad's list
    foreach(_maker sparkfun espressif)
        set(_libraries "${SPARK3D_SOURCE_DIR}/toolchains/kicad-libraries/${_maker}")
        if(EXISTS "${_libraries}/version.txt")
            install(DIRECTORY "${_libraries}" DESTINATION "${SPARK3D_APP_DIR}/toolchains/kicad-libraries")
        elseif(SPARK3D_REQUIRE_DEPS)
            message(FATAL_ERROR "SPARK3D_REQUIRE_DEPS is ON, but libraries for KiCad are missing. Run scripts/setup_tools with the tool \"kicad-libraries\".")
        endif()
    endforeach()
endif()

# The program that writes DWG files, which the app starts from its own folder.
set(SPARK3D_DWG_PROGRAM "")
if(TARGET spark3d_dwg_program)
    if(NOT WIN32)
        set_target_properties(spark3d_dwg_program PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
    endif()
    install(TARGETS spark3d_dwg_program RUNTIME DESTINATION "${SPARK3D_APP_DIR}")
    set(SPARK3D_DWG_PROGRAM "$<TARGET_FILE:spark3d_dwg_program>")
endif()

# The program that opens, checks and converts buildings from the command line.
set(SPARK3D_BIM_PROGRAM "")
if(TARGET spark3d_bim_program)
    if(NOT WIN32)
        set_target_properties(spark3d_bim_program PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
    endif()
    install(TARGETS spark3d_bim_program RUNTIME DESTINATION "${SPARK3D_APP_DIR}")
    set(SPARK3D_BIM_PROGRAM "$<TARGET_FILE:spark3d_bim_program>")
endif()

# The program that calculates the airflow around an airplane, which the app starts from its own folder.
set(SPARK3D_AERODYNAMICS_PROGRAM "")
if(TARGET spark3d_aerodynamics_program)
    if(NOT WIN32)
        set_target_properties(spark3d_aerodynamics_program PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
    endif()
    install(TARGETS spark3d_aerodynamics_program RUNTIME DESTINATION "${SPARK3D_APP_DIR}")
    set(SPARK3D_AERODYNAMICS_PROGRAM "$<TARGET_FILE:spark3d_aerodynamics_program>")
endif()

# The server of the PDM tab, which the app starts from its own folder. It also runs by itself on
# another computer.
set(SPARK3D_PDM_SERVER_PROGRAM "")
if(TARGET spark3d_pdm_server)
    if(NOT WIN32)
        set_target_properties(spark3d_pdm_server PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
    endif()
    install(TARGETS spark3d_pdm_server RUNTIME DESTINATION "${SPARK3D_APP_DIR}")
    set(SPARK3D_PDM_SERVER_PROGRAM "$<TARGET_FILE:spark3d_pdm_server>")
endif()

# Open Image Denoise loads the part for the processor by itself, so nothing else names that file.
set(SPARK3D_DENOISER_PART "")
if(TARGET OpenImageDenoise)
    file(GLOB SPARK3D_DENOISER_PART
        "${SPARK3D_DENOISER_DIR}/OpenImageDenoise_device_cpu.dll"
        "${SPARK3D_DENOISER_DIR}/libOpenImageDenoise_device_cpu.so.*")
    if(NOT SPARK3D_DENOISER_PART)
        message(FATAL_ERROR "Open Image Denoise has no part for the processor in ${SPARK3D_DENOISER_DIR}")
    endif()
    install(FILES ${SPARK3D_DENOISER_PART} DESTINATION "${SPARK3D_LIB_DIR}")
    get_filename_component(_denoiser_doc "${SPARK3D_DENOISER_DIR}/../doc" ABSOLUTE)
    install(FILES "${_denoiser_doc}/LICENSE.txt" DESTINATION "licenses" RENAME "oidn.txt")
    install(FILES "${_denoiser_doc}/third-party-programs.txt" DESTINATION "licenses" RENAME "oidn-parts.txt")
    install(FILES "${_denoiser_doc}/third-party-programs-oneTBB.txt" DESTINATION "licenses" RENAME "oidn-onetbb.txt")
endif()

# In a folder of its own, because Qt would also use it for the programs in the build folder, where
# it leads nowhere.
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/install/qt.conf" CONTENT
"[Paths]
Prefix = @_spark3d_qt_conf_prefix@
Plugins = @SPARK3D_QT_PLUGINS@
QmlImports = @SPARK3D_QT_QML@
" @ONLY)
install(FILES
    "${SPARK3D_SOURCE_DIR}/LICENSE"
    "${SPARK3D_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
    DESTINATION ".")
install(DIRECTORY "${SPARK3D_SOURCE_DIR}/designs" DESTINATION "." PATTERN ".gitattributes" EXCLUDE)
install(DIRECTORY "${SPARK3D_SOURCE_DIR}/addon-kit" DESTINATION "." PATTERN "__pycache__" EXCLUDE)
install(FILES "${SPARK3D_SOURCE_DIR}/external/libslvs/COPYING.txt"
    DESTINATION "licenses" RENAME "libslvs.txt")
install(FILES "${SPARK3D_SOURCE_DIR}/ui/desktop/data/LICENSE-rocket-parts.txt"
    DESTINATION "licenses" RENAME "rocket-parts.txt")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/install/qt.conf" DESTINATION "${SPARK3D_APP_DIR}")

set(SPARK3D_INSTALL_PROGRAMS "\"$<TARGET_FILE:spark3d_app>\" ${SPARK3D_CIRCUIT_PROGRAM} ${SPARK3D_AERODYNAMICS_PROGRAM} ${SPARK3D_DWG_PROGRAM} ${SPARK3D_BIM_PROGRAM} ${SPARK3D_PDM_SERVER_PROGRAM}")
set(SPARK3D_INSTALL_FOLDER "$<TARGET_FILE_DIR:spark3d_app>")
set(SPARK3D_INSTALL_PLUGINS "platforms platforminputcontexts platformthemes xcbglintegrations egldeviceintegrations imageformats iconengines styles tls networkinformation multimedia printsupport")
set(SPARK3D_INSTALL_QML ON)
configure_file("${SPARK3D_SOURCE_DIR}/cmake/InstallRuntime.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/InstallRuntime.cmake.in" @ONLY)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/InstallRuntime-$<CONFIG>.cmake"
    INPUT "${CMAKE_CURRENT_BINARY_DIR}/InstallRuntime.cmake.in")
install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/InstallRuntime-$<CONFIG>.cmake")
