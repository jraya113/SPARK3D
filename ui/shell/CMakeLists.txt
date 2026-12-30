find_package(Qt6 COMPONENTS Core Gui Widgets Quick REQUIRED)

qt_add_executable(spark3d_app
    include/spark3d/ui/shell/spark_shell_window.hpp
    src/spark_shell_window.cpp
    src/main.cpp
)

set_target_properties(spark3d_app PROPERTIES
    AUTOMOC ON
    OUTPUT_NAME "SPARK3D"
    WIN32_EXECUTABLE ON # Otherwise Windows opens a black text window beside the app.
)

target_include_directories(spark3d_app
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_app
    PRIVATE
        spark3d_compile_options
        spark3d::ui_registry
        spark3d::document
        spark3d::drawing
        spark3d::viewport
        spark3d::ui_desktop
        spark3d::ui_icons
        spark3d::ui_tablet
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Quick
)

target_compile_features(spark3d_app PRIVATE cxx_std_20)
target_compile_definitions(spark3d_app PRIVATE SPARK3D_VERSION="${PROJECT_VERSION}")

if(WIN32)
    set(SPARK3D_ICON "${CMAKE_SOURCE_DIR}/packaging/app-icon.ico")
    configure_file("${CMAKE_SOURCE_DIR}/packaging/windows/SPARK3D.rc.in" "${CMAKE_CURRENT_BINARY_DIR}/SPARK3D.rc" @ONLY)
    target_sources(spark3d_app PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/SPARK3D.rc")
    # Without this, a build in an existing folder keeps the old icon in the program.
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/SPARK3D.rc" PROPERTIES OBJECT_DEPENDS "${SPARK3D_ICON}")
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
    # Android only installs an update with a higher version code. The last two digits count the
    # review builds of a version, and the final release has 99: 0.8.0-review.2 is 80002, 0.8.0 is 80099.
    set(SPARK3D_REVIEW_NUMBER "" CACHE STRING "Number of this review build (1-98), or empty for a release")
    set(_spark3d_version_name "${PROJECT_VERSION}")
    set(_spark3d_build 99)
    if(SPARK3D_REVIEW_NUMBER)
        string(APPEND _spark3d_version_name "-review.${SPARK3D_REVIEW_NUMBER}")
        set(_spark3d_build "${SPARK3D_REVIEW_NUMBER}")
    endif()
    math(EXPR _spark3d_version_code
        "(${PROJECT_VERSION_MAJOR} * 10000 + ${PROJECT_VERSION_MINOR} * 100 + ${PROJECT_VERSION_PATCH}) * 100 + ${_spark3d_build}")
    set_target_properties(spark3d_app PROPERTIES
        QT_ANDROID_VERSION_NAME "${_spark3d_version_name}"
        QT_ANDROID_VERSION_CODE "${_spark3d_version_code}"
        QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_SOURCE_DIR}/android"
        QT_ANDROID_ABIS "arm64-v8a"
        QT_ANDROID_MIN_SDK_VERSION 28
        QT_ANDROID_TARGET_SDK_VERSION 36
        # The QML files belong to the tablet library, but Qt only looks in this folder for imports. The
        # phone's files import nothing else.
        QT_QML_ROOT_PATH "${CMAKE_SOURCE_DIR}/ui/tablet/qml"
    )
    # The Android tools always add debug data, which would make the app a gigabyte.
    target_link_options(spark3d_app PRIVATE $<$<CONFIG:Release>:-Wl,--strip-debug,--gc-sections>)
    target_sources(spark3d_app PRIVATE
        src/android_back_button.cpp src/android_back_button.hpp
        src/android_screen_size.cpp src/android_screen_size.hpp
        src/android_surface_guard.cpp src/android_surface_guard.hpp)
    if(TARGET spark3d::sketch)
        get_target_property(_spark3d_libslvs spark3d_libslvs_imported IMPORTED_LOCATION)
        set_property(TARGET spark3d_app APPEND PROPERTY QT_ANDROID_EXTRA_LIBS "${_spark3d_libslvs}")
    endif()
    # Android has no OpenSSL that apps may use, and Qt opens these two by their names.
    file(GLOB _spark3d_openssl "${CMAKE_SOURCE_DIR}/toolchains/android-openssl/3.1.8/*/ssl_3/arm64-v8a/lib*_3.so")
    if(_spark3d_openssl)
        set_property(TARGET spark3d_app APPEND PROPERTY QT_ANDROID_EXTRA_LIBS ${_spark3d_openssl})
    elseif(SPARK3D_REQUIRE_DEPS)
        message(FATAL_ERROR "Run scripts/setup_tools.sh --tools android-openssl first.")
    else()
        message(WARNING "Without scripts/setup_tools.sh --tools android-openssl, the app cannot connect to a PDM server.")
    endif()
endif()

if(IOS)
    set(SPARK3D_IOS_TEAM_ID "" CACHE STRING "Apple team that signs the iPad app. Empty leaves it unsigned.")
    set(_spark3d_ios_assets "${CMAKE_SOURCE_DIR}/ios/Assets.xcassets")
    target_sources(spark3d_app PRIVATE "${_spark3d_ios_assets}")
    set(_spark3d_ios_notices "${CMAKE_SOURCE_DIR}/LICENSE" "${CMAKE_SOURCE_DIR}/THIRD_PARTY_NOTICES.md")
    target_sources(spark3d_app PRIVATE ${_spark3d_ios_notices})
    set_source_files_properties("${_spark3d_ios_assets}" ${_spark3d_ios_notices}
        PROPERTIES MACOSX_PACKAGE_LOCATION Resources
    )
    set(QT_NO_SET_DEFAULT_IOS_LAUNCH_SCREEN ON) # Info.plist asks for a plain one, without Qt's text.
    set_target_properties(spark3d_app PROPERTIES
        MACOSX_BUNDLE ON
        MACOSX_BUNDLE_INFO_PLIST "${CMAKE_SOURCE_DIR}/ios/Info.plist.in"
        MACOSX_BUNDLE_GUI_IDENTIFIER org.spark3d.app
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        # The QML files belong to the tablet library, but Qt only looks in this folder for imports.
        QT_QML_IMPORT_SCANNER_EXTRA_ROOT_PATHS "${CMAKE_SOURCE_DIR}/ui/tablet/qml"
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

if(SPARK3D_MOBILE OR SPARK3D_DEFAULT_TABLET_MODE)
    target_compile_definitions(spark3d_app PRIVATE SPARK3D_DEFAULT_TABLET_MODE=1)
endif()

if(NOT SPARK3D_MOBILE)
    include(${CMAKE_SOURCE_DIR}/cmake/InstallApp.cmake)
endif()
