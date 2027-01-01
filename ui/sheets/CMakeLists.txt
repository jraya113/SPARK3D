# Drawing sheets on the screen and on paper, and what they need from the documents that they show.
add_library(spark3d_ui_sheets STATIC
    include/spark3d/ui/sheets/drawing_reader.hpp
    include/spark3d/ui/sheets/drawn_document.hpp
    include/spark3d/ui/sheets/sheet_painter.hpp
    src/drawing_reader.cpp
    src/drawn_document.cpp
    src/harness_sheets.cpp
    src/harness_sheets.hpp
    src/sheet_painter.cpp
)
add_library(spark3d::ui_sheets ALIAS spark3d_ui_sheets)

target_include_directories(spark3d_ui_sheets
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_ui_sheets
    PUBLIC
        spark3d_compile_options
        spark3d::document
        spark3d::drawing
        spark3d::viewport
        Qt6::Core
        Qt6::Gui
    PRIVATE
        spark3d::generators
        spark3d::materials
        spark3d::mbd
)

# The first configuration of a build folder has neither the constraint solver nor what needs it.
if(TARGET spark3d::bim_engines)
    target_link_libraries(spark3d_ui_sheets PRIVATE spark3d::bim_engines)
    target_compile_definitions(spark3d_ui_sheets PRIVATE SPARK3D_HAS_BUILDINGS=1)
endif()

if(TARGET spark3d::sketch)
    target_link_libraries(spark3d_ui_sheets PRIVATE spark3d::sketch)
    target_compile_definitions(spark3d_ui_sheets PRIVATE SPARK3D_HAS_SKETCH=1)
endif()

target_compile_features(spark3d_ui_sheets PUBLIC cxx_std_20)
