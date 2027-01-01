# Spark Vault as a program of its own: the page of the Spark Vault tab in SPARK3D without a model beside it. It opens the
# files in SPARK3D or in Instructor.
add_library(spark3d_vault_app STATIC
    src/colors.cpp
    src/colors.hpp
    src/programs.cpp
    src/programs.hpp
    src/vault_host.cpp
    src/vault_host.hpp
    src/vault_window.cpp
    src/vault_window.hpp
)
add_library(spark3d::vault_app ALIAS spark3d_vault_app)
set_target_properties(spark3d_vault_app PROPERTIES AUTOMOC ON)
target_include_directories(spark3d_vault_app
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_SOURCE_DIR}/ui/desktop/src # For the windows that it shares with the tab
)
target_link_libraries(spark3d_vault_app
    PUBLIC
        spark3d::ui_vault_windows
        Qt6::Widgets
    PRIVATE
        spark3d::package
        spark3d::ui_help
        spark3d::ui_icons
)
target_compile_features(spark3d_vault_app PUBLIC cxx_std_20)

# The same for tablets and phones, where other apps get one file at a time
if(TARGET spark3d::ui_vault AND TARGET spark3d::ui_tablet)
    add_library(spark3d_vault_touch STATIC
        src/handed_file.cpp
        src/handed_file.hpp
        src/phone_vault.cpp
        src/phone_vault.hpp
        src/touch_vault.cpp
        src/touch_vault.hpp
        vault_app_resources.qrc
    )
    add_library(spark3d::vault_touch ALIAS spark3d_vault_touch)
    set_target_properties(spark3d_vault_touch PROPERTIES AUTOMOC ON AUTORCC ON)
    target_link_libraries(spark3d_vault_touch
        PUBLIC
            spark3d::vault_app
            spark3d::ui_vault
            Qt6::QuickWidgets
        PRIVATE
            spark3d::document
            spark3d::ui_help
            spark3d::ui_icons
            spark3d::ui_tablet
    )
    target_compile_features(spark3d_vault_touch PUBLIC cxx_std_20)
endif()

if(ANDROID)
    qt_add_executable(spark3d_vault_program src/android_main.cpp)
    target_link_libraries(spark3d_vault_program PRIVATE spark3d::vault_touch spark3d::ui_android spark3d::ui_help spark3d::ui_icons spark3d::ui_tablet)
    target_compile_definitions(spark3d_vault_program PRIVATE SPARK3D_VERSION="${PROJECT_VERSION}")
    target_compile_features(spark3d_vault_program PRIVATE cxx_std_20)
    # Qt takes the Java code, the pictures and the manifest from one folder. Most of them are those of SPARK3D.
    set(_vault_package "${CMAKE_CURRENT_BINARY_DIR}/android-package")
    file(REMOVE_RECURSE "${_vault_package}")
    file(COPY "${CMAKE_SOURCE_DIR}/android/src" "${CMAKE_SOURCE_DIR}/android/res" DESTINATION "${_vault_package}")
    file(COPY "${CMAKE_SOURCE_DIR}/android/vault/" DESTINATION "${_vault_package}")
    file(GLOB_RECURSE _vault_package_files CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/android/*")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${_vault_package_files})
    include(${CMAKE_SOURCE_DIR}/cmake/AndroidApp.cmake)
    spark3d_android_app(spark3d_vault_program "${_vault_package}")
    return()
endif()

qt_add_executable(spark3d_vault_program src/main.cpp)
set_target_properties(spark3d_vault_program PROPERTIES
    OUTPUT_NAME "SparkVault"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/ui/shell" # Beside the server that it starts
    WIN32_EXECUTABLE ON
)
target_link_libraries(spark3d_vault_program PRIVATE spark3d::vault_app spark3d::ui_help spark3d::ui_icons)
string(REGEX REPLACE "^v" "" _shown_version "${SPARK3D_RELEASE}") # With the name of a review version
if(_shown_version STREQUAL "")
    set(_shown_version "${PROJECT_VERSION}")
endif()
target_compile_definitions(spark3d_vault_program PRIVATE SPARK3D_VERSION="${_shown_version}")
target_compile_features(spark3d_vault_program PRIVATE cxx_std_20)

if(WIN32)
    set(SPARK3D_ICON "${CMAKE_SOURCE_DIR}/packaging/vault-icon.ico")
    set(SPARK3D_PROGRAM_NAME "Spark Vault")
    set(SPARK3D_PROGRAM_FILE "SparkVault.exe")
    configure_file("${CMAKE_SOURCE_DIR}/packaging/windows/program.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/SparkVault.rc" @ONLY)
    target_sources(spark3d_vault_program PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/SparkVault.rc")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/SparkVault.rc" PROPERTIES OBJECT_DEPENDS "${SPARK3D_ICON}")
endif()

include(${CMAKE_SOURCE_DIR}/cmake/InstallVaultApp.cmake)
