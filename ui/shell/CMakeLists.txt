find_package(Qt6 COMPONENTS Core Gui Widgets Quick REQUIRED)

qt_add_executable(spark3d_app
    include/spark3d/ui/shell/spark_shell_window.hpp
    src/spark_shell_window.cpp
    src/main.cpp
)

set_target_properties(spark3d_app PROPERTIES
    AUTOMOC ON
    OUTPUT_NAME "SPARK3D"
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
        spark3d::viewport
        spark3d::ui_desktop
        spark3d::ui_tablet
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Quick
)

target_compile_features(spark3d_app PRIVATE cxx_std_20)
target_compile_definitions(spark3d_app PRIVATE SPARK3D_VERSION="${PROJECT_VERSION}")

if(ANDROID)
    # The version code must grow with every release: 0.7.5 becomes 705.
    math(EXPR _spark3d_version_code
        "${PROJECT_VERSION_MAJOR} * 10000 + ${PROJECT_VERSION_MINOR} * 100 + ${PROJECT_VERSION_PATCH}")
    set_target_properties(spark3d_app PROPERTIES
        QT_ANDROID_VERSION_NAME "${PROJECT_VERSION}"
        QT_ANDROID_VERSION_CODE "${_spark3d_version_code}"
        QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_SOURCE_DIR}/android"
        QT_ANDROID_ABIS "arm64-v8a"
        QT_ANDROID_MIN_SDK_VERSION 28
        QT_ANDROID_TARGET_SDK_VERSION 36
    )
    if(TARGET spark3d::sketch)
        get_target_property(_spark3d_libslvs spark3d_libslvs_imported IMPORTED_LOCATION)
        set_target_properties(spark3d_app PROPERTIES QT_ANDROID_EXTRA_LIBS "${_spark3d_libslvs}")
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
