# Lists and other areas that a finger scrolls
add_library(spark3d_ui_touch STATIC
    include/spark3d/ui/touch/finger_lists.hpp
    src/finger_lists.cpp
)
add_library(spark3d::ui_touch ALIAS spark3d_ui_touch)

target_include_directories(spark3d_ui_touch
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_ui_touch
    PUBLIC
        spark3d_compile_options
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

target_compile_features(spark3d_ui_touch PUBLIC cxx_std_20)
