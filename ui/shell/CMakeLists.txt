find_package(Qt6 COMPONENTS Core Gui Widgets Quick REQUIRED)

# The main window, for SPARK3D and for programs of other repositories, such as Spark Build.
add_library(spark3d_ui_shell STATIC
    include/spark3d/ui/shell/running_window.hpp
    include/spark3d/ui/shell/spark_shell_window.hpp
    src/running_window.cpp
    src/spark_shell_window.cpp
)
add_library(spark3d::ui_shell ALIAS spark3d_ui_shell)
set_target_properties(spark3d_ui_shell PROPERTIES AUTOMOC ON)
target_include_directories(spark3d_ui_shell PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(spark3d_ui_shell
    PUBLIC
        spark3d_compile_options
        spark3d::ui_registry
        spark3d::document
        spark3d::viewport
        spark3d::ui_desktop
        spark3d::ui_tablet
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)
target_compile_features(spark3d_ui_shell PUBLIC cxx_std_20)
if(SPARK3D_MOBILE OR SPARK3D_DEFAULT_TABLET_MODE)
    target_compile_definitions(spark3d_ui_shell PRIVATE SPARK3D_DEFAULT_TABLET_MODE=1)
endif()

qt_add_executable(spark3d_app
    src/main.cpp
)

set_target_properties(spark3d_app PROPERTIES
    AUTOMOC ON
    OUTPUT_NAME "SparkDesigner"
    WIN32_EXECUTABLE ON # Otherwise Windows opens a black text window beside the app.
)

target_link_libraries(spark3d_app
    PRIVATE
        spark3d_compile_options
        spark3d::ui_shell
        spark3d::drawing
        spark3d::ui_icons
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Quick
)

target_compile_features(spark3d_app PRIVATE cxx_std_20)
string(REGEX REPLACE "^v" "" _shown_version "${SPARK3D_RELEASE}")
if(_shown_version STREQUAL "")
    set(_shown_version "${PROJECT_VERSION}")
endif()
target_compile_definitions(spark3d_app PRIVATE SPARK3D_VERSION="${_shown_version}")

if(WIN32)
    set(SPARK3D_ICON "${SPARK3D_SOURCE_DIR}/packaging/app-icon.ico")
    set(SPARK3D_PROGRAM_NAME "Spark Designer")
    set(SPARK3D_PROGRAM_FILE "SparkDesigner.exe")
    configure_file("${SPARK3D_SOURCE_DIR}/packaging/windows/program.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/SPARK3D.rc" @ONLY)
    target_sources(spark3d_app PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/SPARK3D.rc")
    # Without this, a build in an existing folder keeps the old icon in the program.
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/SPARK3D.rc" PROPERTIES OBJECT_DEPENDS "${SPARK3D_ICON}")
endif()

# Watches the app from a process of its own, and writes the report when it crashes.
if(TARGET sentry::sentry)
    find_program(SPARK3D_CRASH_HANDLER NAMES crashpad_handler
        HINTS "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/tools/sentry-native" "${sentry_DIR}/../../../bin"
        NO_DEFAULT_PATH)
    if(SPARK3D_CRASH_HANDLER)
        add_custom_command(TARGET spark3d_app POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different "${SPARK3D_CRASH_HANDLER}" "$<TARGET_FILE_DIR:spark3d_app>"
            VERBATIM)
    elseif(SPARK3D_REQUIRE_DEPS)
        message(FATAL_ERROR "SPARK3D_REQUIRE_DEPS is ON, but crashpad_handler of sentry-native is missing.")
    endif()
endif()

if(TARGET spark3d::ui_phone)
    target_compile_definitions(spark3d_app PRIVATE SPARK3D_HAS_PHONE=1)
    target_link_libraries(spark3d_app PRIVATE spark3d::ui_phone)
    if(TARGET spark3d::ui_vault)
        target_compile_definitions(spark3d_app PRIVATE SPARK3D_HAS_VAULT=1)
        target_link_libraries(spark3d_app PRIVATE spark3d::ui_vault)
    endif()
endif()

if(ANDROID)
    # What the app Spark Vault (ui/vault_app) needs from Android as well
    add_library(spark3d_ui_android STATIC
        src/android_back_button.cpp src/android_back_button.hpp
        src/android_device.cpp src/android_device.hpp
        src/android_screen_size.cpp src/android_screen_size.hpp
        src/android_surface_guard.cpp src/android_surface_guard.hpp
    )
    add_library(spark3d::ui_android ALIAS spark3d_ui_android)
    target_include_directories(spark3d_ui_android PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    target_link_libraries(spark3d_ui_android PUBLIC spark3d_compile_options spark3d::ui_widgets Qt6::Core Qt6::Gui Qt6::Widgets)
    target_compile_features(spark3d_ui_android PUBLIC cxx_std_20)
    target_link_libraries(spark3d_app PRIVATE spark3d::ui_android)

    include(${SPARK3D_SOURCE_DIR}/cmake/AndroidApp.cmake)
    spark3d_android_app(spark3d_app "${SPARK3D_SOURCE_DIR}/android")
endif()

if(IOS)
    set(SPARK3D_IOS_TEAM_ID "" CACHE STRING "Apple team that signs the iPad app. Empty leaves it unsigned.")
    set(_spark3d_ios_assets "${SPARK3D_SOURCE_DIR}/ios/Assets.xcassets")
    target_sources(spark3d_app PRIVATE "${_spark3d_ios_assets}")
    set(_spark3d_ios_notices "${SPARK3D_SOURCE_DIR}/LICENSE" "${SPARK3D_SOURCE_DIR}/THIRD_PARTY_NOTICES.md")
    target_sources(spark3d_app PRIVATE ${_spark3d_ios_notices})
    set_source_files_properties("${_spark3d_ios_assets}" ${_spark3d_ios_notices}
        PROPERTIES MACOSX_PACKAGE_LOCATION Resources
    )
    set(QT_NO_SET_DEFAULT_IOS_LAUNCH_SCREEN ON) # Info.plist asks for a plain one, without Qt's text.
    set_target_properties(spark3d_app PROPERTIES
        MACOSX_BUNDLE ON
        MACOSX_BUNDLE_INFO_PLIST "${SPARK3D_SOURCE_DIR}/ios/Info.plist.in"
        MACOSX_BUNDLE_GUI_IDENTIFIER org.spark3d.app
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        # The QML files belong to the tablet library, but Qt only looks in this folder for imports.
        QT_QML_IMPORT_SCANNER_EXTRA_ROOT_PATHS "${SPARK3D_SOURCE_DIR}/ui/tablet/qml"
        XCODE_ATTRIBUTE_PRODUCT_BUNDLE_IDENTIFIER org.spark3d.app
        XCODE_ATTRIBUTE_ASSETCATALOG_COMPILER_APPICON_NAME AppIcon
        XCODE_ATTRIBUTE_TARGETED_DEVICE_FAMILY 2 # iPad only
        XCODE_ATTRIBUTE_DEVELOPMENT_TEAM "${SPARK3D_IOS_TEAM_ID}"
    )
    if(NOT SPARK3D_IOS_TEAM_ID)
        set_target_properties(spark3d_app PROPERTIES XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED NO)
    endif()
endif()

if(TARGET spark3d::cloud)
    target_compile_definitions(spark3d_app PRIVATE SPARK3D_HAS_CLOUD=1)
    target_link_libraries(spark3d_app PRIVATE spark3d::cloud)
endif()

if(NOT SPARK3D_MOBILE)
    include(${SPARK3D_SOURCE_DIR}/cmake/InstallApp.cmake)
endif()
