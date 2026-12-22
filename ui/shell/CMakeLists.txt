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
        # The QML files belong to the tablet library, but Qt only looks in this folder for imports.
        QT_QML_ROOT_PATH "${CMAKE_SOURCE_DIR}/ui/tablet/qml"
    )
    # The Android tools always add debug data, which would make the app a gigabyte.
    target_link_options(spark3d_app PRIVATE $<$<CONFIG:Release>:-Wl,--strip-debug,--gc-sections>)
    if(TARGET spark3d::sketch)
        get_target_property(_spark3d_libslvs spark3d_libslvs_imported IMPORTED_LOCATION)
        set_target_properties(spark3d_app PROPERTIES QT_ANDROID_EXTRA_LIBS "${_spark3d_libslvs}")
    endif()
endif()

if(TARGET spark3d::cloud)
    target_compile_definitions(spark3d_app PRIVATE SPARK3D_HAS_CLOUD=1)
    target_link_libraries(spark3d_app PRIVATE spark3d::cloud)
endif()

if(ANDROID OR SPARK3D_DEFAULT_TABLET_MODE)
    target_compile_definitions(spark3d_app PRIVATE SPARK3D_DEFAULT_TABLET_MODE=1)
endif()

if(NOT ANDROID)
    include(${CMAKE_SOURCE_DIR}/cmake/InstallApp.cmake)
endif()
