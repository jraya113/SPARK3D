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

if(ANDROID)
    set_target_properties(spark3d_app PROPERTIES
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

if(TARGET spark3d::cloud)
    target_compile_definitions(spark3d_app PRIVATE SPARK3D_HAS_CLOUD=1)
    target_link_libraries(spark3d_app PRIVATE spark3d::cloud)
endif()

if(ANDROID OR SPARK3D_DEFAULT_TABLET_MODE)
    target_compile_definitions(spark3d_app PRIVATE SPARK3D_DEFAULT_TABLET_MODE=1)
endif()
