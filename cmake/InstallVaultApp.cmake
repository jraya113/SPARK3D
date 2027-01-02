# Installs a self-contained copy of Spark Vault, the program of its own:
# `cmake --install <build folder> --prefix <folder> --component SparkVault`. An install without that
# component is SPARK3D alone. The folders are as in InstallApp.cmake, which says more about the rules.

set(SPARK3D_QT_PREFIX "${QT6_INSTALL_PREFIX}")
set(SPARK3D_QT_PLUGINS "${QT6_INSTALL_PLUGINS}")
set(SPARK3D_QT_QML "${QT6_INSTALL_QML}")
set(_vault_component COMPONENT SparkVault EXCLUDE_FROM_ALL)
if(WIN32)
    set(SPARK3D_LIB_DIR ".")
    set(_vault_programs_folder ".")
    set(_vault_qt_conf_prefix ".")
else()
    set(SPARK3D_LIB_DIR "lib")
    set(_vault_programs_folder "bin")
    set(_vault_qt_conf_prefix "..")
endif()

# The server runs a vault on this computer. The program starts it from its own folder.
set(_vault_programs spark3d_vault_program)
if(TARGET spark3d_pdm_server)
    list(APPEND _vault_programs spark3d_pdm_server)
endif()
set(SPARK3D_INSTALL_PROGRAMS "")
foreach(_program IN LISTS _vault_programs)
    if(NOT WIN32)
        set_target_properties(${_program} PROPERTIES INSTALL_RPATH "$ORIGIN/../lib")
    endif()
    install(TARGETS ${_program} RUNTIME DESTINATION "${_vault_programs_folder}" ${_vault_component})
    string(APPEND SPARK3D_INSTALL_PROGRAMS " \"$<TARGET_FILE:${_program}>\"")
endforeach()

# In a folder of its own, because Qt would also use it for the programs in the build folder.
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/install/qt.conf" CONTENT
"[Paths]
Prefix = @_vault_qt_conf_prefix@
Plugins = @SPARK3D_QT_PLUGINS@
" @ONLY)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/install/qt.conf" DESTINATION "${_vault_programs_folder}" ${_vault_component})
install(FILES "${SPARK3D_SOURCE_DIR}/LICENSE" "${SPARK3D_SOURCE_DIR}/THIRD_PARTY_NOTICES.md"
    DESTINATION "." ${_vault_component})
install(FILES "${SPARK3D_SOURCE_DIR}/external/libslvs/COPYING.txt"
    DESTINATION "licenses" RENAME "libslvs.txt" ${_vault_component})

set(SPARK3D_INSTALL_FOLDER "$<TARGET_FILE_DIR:spark3d_vault_program>")
set(SPARK3D_INSTALL_PLUGINS "platforms platforminputcontexts platformthemes xcbglintegrations egldeviceintegrations imageformats iconengines styles tls networkinformation")
set(SPARK3D_INSTALL_QML OFF)
configure_file("${SPARK3D_SOURCE_DIR}/cmake/InstallRuntime.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/InstallRuntime.cmake.in" @ONLY)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/InstallRuntime-$<CONFIG>.cmake"
    INPUT "${CMAKE_CURRENT_BINARY_DIR}/InstallRuntime.cmake.in")
install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/InstallRuntime-$<CONFIG>.cmake" ${_vault_component})
