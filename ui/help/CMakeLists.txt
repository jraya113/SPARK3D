find_package(Qt6 COMPONENTS Core Gui Widgets REQUIRED)

add_library(spark3d_ui_help STATIC
    include/spark3d/ui/help/help_popup.hpp
    include/spark3d/ui/help/manual.hpp
    include/spark3d/ui/help/manual_window.hpp
    src/help_popup.cpp
    src/manual.cpp
    src/manual_window.cpp
    help_resources.qrc
)
add_library(spark3d::ui_help ALIAS spark3d_ui_help)

set_target_properties(spark3d_ui_help PROPERTIES
    AUTOMOC ON
    AUTORCC ON
)

target_include_directories(spark3d_ui_help
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_ui_help
    PUBLIC
        spark3d_compile_options
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
    PRIVATE
        spark3d::ui_icons
        spark3d::ui_registry
)

target_compile_features(spark3d_ui_help PUBLIC cxx_std_20)
