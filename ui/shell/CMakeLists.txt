find_package(Qt6 COMPONENTS Core Gui Widgets REQUIRED)

add_executable(spark3d_app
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
        spark3d::document
        spark3d::viewport
        spark3d::ui_desktop
        spark3d::ui_tablet
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_compile_features(spark3d_app PRIVATE cxx_std_20)

if(ANDROID OR SPARK3D_DEFAULT_TABLET_MODE)
    target_compile_definitions(spark3d_app PRIVATE SPARK3D_DEFAULT_TABLET_MODE=1)
endif()
