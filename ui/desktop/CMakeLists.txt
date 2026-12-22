find_package(Qt6 COMPONENTS Core Gui Widgets REQUIRED)

add_library(spark3d_ui_desktop STATIC
    include/spark3d/ui/desktop/marking_menu_widget.hpp
    include/spark3d/ui/desktop/spacemouse_controller.hpp
    include/spark3d/ui/desktop/view_cube_widget.hpp
    include/spark3d/ui/desktop/desktop_workspace.hpp
    src/marking_menu_widget.cpp
    src/parameter_dialog.cpp
    src/parameter_dialog.hpp
    src/spacemouse_controller.cpp
    src/view_cube_widget.cpp
    src/desktop_workspace.cpp
)
add_library(spark3d::ui_desktop ALIAS spark3d_ui_desktop)

set_target_properties(spark3d_ui_desktop PROPERTIES AUTOMOC ON)

target_include_directories(spark3d_ui_desktop
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_ui_desktop
    PUBLIC
        spark3d_compile_options
        spark3d::ui_registry
        spark3d::viewport
        spark3d::document
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

if(TARGET spark3d::presentation)
    target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_PRESENTATION=1)
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::presentation spark3d::io)
endif()

if(TARGET spark3d::sketch)
    target_compile_definitions(spark3d_ui_desktop PUBLIC SPARK3D_HAS_SKETCH=1)
    target_link_libraries(spark3d_ui_desktop PUBLIC spark3d::sketch)
endif()

if(TARGET spark3d::assembly)
    target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_ASSEMBLY=1)
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::assembly)
endif()

if(TARGET spark3d::sheetmetal)
    target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_SHEETMETAL=1)
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::sheetmetal)
endif()

target_compile_features(spark3d_ui_desktop PUBLIC cxx_std_20)
