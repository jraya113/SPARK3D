# Shows models on phones. Draws them through Qt Quick only, so it needs VTK's Qt Quick module.
if(NOT TARGET VTK::GUISupportQtQuick OR NOT TARGET spark3d::io)
    return()
endif()

add_library(spark3d_ui_phone STATIC
    include/spark3d/ui/phone/model_loader.hpp
    include/spark3d/ui/phone/model_shelf.hpp
    include/spark3d/ui/phone/phone_model.hpp
    include/spark3d/ui/phone/phone_window.hpp
    include/spark3d/ui/phone/sheet_view.hpp
    src/model_loader.cpp
    src/model_shelf.cpp
    src/phone_model.cpp
    src/phone_window.cpp
    src/sheet_view.cpp
    phone_resources.qrc
)
add_library(spark3d::ui_phone ALIAS spark3d_ui_phone)

set_target_properties(spark3d_ui_phone PROPERTIES
    AUTOMOC ON
    AUTORCC ON
)

target_include_directories(spark3d_ui_phone
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_ui_phone
    PUBLIC
        spark3d_compile_options
        spark3d::ui_sheets
        spark3d::ui_tablet
        spark3d::viewport
        spark3d::document
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
        Qt6::Quick
        Qt6::QuickWidgets
    PRIVATE
        spark3d::ui_files
        spark3d::generators
        spark3d::io
        spark3d::materials
)

if(TARGET spark3d::sketch)
    target_link_libraries(spark3d_ui_phone PRIVATE spark3d::sketch)
    target_compile_definitions(spark3d_ui_phone PRIVATE SPARK3D_HAS_SKETCH=1)
endif()

target_compile_features(spark3d_ui_phone PUBLIC cxx_std_20)
