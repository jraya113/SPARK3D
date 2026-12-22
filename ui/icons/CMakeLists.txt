find_package(Qt6 COMPONENTS Core Gui Svg REQUIRED)

add_library(spark3d_ui_icons STATIC
    include/spark3d/ui/icons/icon_library.hpp
    src/icon_library.cpp
    spark3d_icons.qrc
)
add_library(spark3d::ui_icons ALIAS spark3d_ui_icons)

set_target_properties(spark3d_ui_icons PROPERTIES AUTORCC ON)

target_include_directories(spark3d_ui_icons
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_ui_icons
    PUBLIC
        spark3d_compile_options
        Qt6::Core
        Qt6::Gui
    PRIVATE
        Qt6::Svg
)

target_compile_features(spark3d_ui_icons PUBLIC cxx_std_20)
