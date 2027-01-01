find_package(Qt6 COMPONENTS Core Gui Widgets Qml Quick QuickControls2 QuickWidgets REQUIRED)
find_package(VTK COMPONENTS GUISupportQtQuick RenderingCore QUIET)

add_library(spark3d_ui_tablet STATIC
    include/spark3d/ui/tablet/context_release.hpp
    include/spark3d/ui/tablet/icon_provider.hpp
    include/spark3d/ui/tablet/tablet_workspace.hpp
    include/spark3d/ui/tablet/live_edit.hpp
    include/spark3d/ui/tablet/page_view.hpp
    include/spark3d/ui/tablet/tablet_bridge.hpp
    include/spark3d/ui/tablet/text_input_pause.hpp
    include/spark3d/ui/tablet/touch_sizes.hpp
    src/building_menu.cpp
    src/building_menu.hpp
    src/command_menu.cpp
    src/command_menu.hpp
    src/context_actions.cpp
    src/context_actions.hpp
    src/context_release.cpp
    src/feature_labels.cpp
    src/feature_labels.hpp
    src/form_arrows.cpp
    src/form_arrows.hpp
    src/icon_provider.cpp
    src/keyboard_calls.cpp
    src/keyboard_calls.hpp
    src/last_pointer.cpp
    src/last_pointer.hpp
    src/live_edit.cpp
    src/page_view.cpp
    src/surface_turn.cpp
    src/surface_turn.hpp
    src/tablet_bridge.cpp
    src/tablet_bridge_parts.hpp
    src/tablet_handles.cpp
    src/tablet_render.cpp
    src/tablet_selection.cpp
    src/tablet_steps.cpp
    src/tablet_tools.cpp
    src/tablet_touch.cpp
    src/tablet_view.cpp
    src/tablet_workspace.cpp
    src/text_input_pause.cpp
    tablet_resources.qrc
)
add_library(spark3d::ui_tablet ALIAS spark3d_ui_tablet)

set_target_properties(spark3d_ui_tablet PROPERTIES
    AUTOMOC ON
    AUTORCC ON
)

target_include_directories(spark3d_ui_tablet
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_ui_tablet
    PUBLIC
        spark3d_compile_options
        spark3d::ui_help
        spark3d::ui_icons
        spark3d::ui_registry
        spark3d::viewport
        spark3d::document
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Qml
        Qt6::Quick
        Qt6::QuickControls2
        Qt6::QuickWidgets
)

if(ANDROID)
    # keyboard_calls.cpp asks for the lock that Qt shares with Android's keyboard.
    find_package(Qt6 COMPONENTS CorePrivate GuiPrivate REQUIRED)
    target_link_libraries(spark3d_ui_tablet PRIVATE Qt6::CorePrivate Qt6::GuiPrivate)
endif()

if(VTK_GUISupportQtQuick_FOUND)
    target_sources(spark3d_ui_tablet PRIVATE
        include/spark3d/ui/tablet/quick_vtk_viewport.hpp
        src/quick_vtk_viewport.cpp
    )
    target_compile_definitions(spark3d_ui_tablet PUBLIC SPARK3D_HAS_QUICK_VTK=1)
    target_link_libraries(spark3d_ui_tablet PUBLIC VTK::GUISupportQtQuick)
endif()

target_compile_features(spark3d_ui_tablet PUBLIC cxx_std_20)
