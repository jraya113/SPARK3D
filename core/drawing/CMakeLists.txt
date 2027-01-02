find_package(nlohmann_json CONFIG REQUIRED)

set(SPARK3D_DRAWING_OCCT_LIBS
    TKernel
    TKMath
    TKG2d
    TKG3d
    TKGeomBase
    TKGeomAlgo
    TKBRep
    TKTopAlgo
    TKMesh
    TKPrim
    TKBO
    TKHLR
    TKMesh
)

add_library(spark3d_drawing STATIC
    src/arrange.cpp
    include/spark3d/drawing/building_view.hpp
    src/building_view.cpp
    src/bent_section.cpp
    src/bent_section.hpp
    src/thread_lines.cpp
    src/thread_lines.hpp
    src/cut_views.cpp
    src/draft_view.cpp
    src/draft_view.hpp
    src/cut_views.hpp
    src/dimension_sets.cpp
    src/dimension_text.cpp
    src/dimensions.cpp
    src/drawing.cpp
    src/drawing_editor.cpp
    src/drawing_file.cpp
    src/drawing_json.hpp
    src/view_json.cpp
    src/item_json.cpp
    src/sign_json.cpp
    src/style_json.cpp
    src/dwg_export.cpp
    src/dxf_export.cpp
    src/feature_notes.cpp
    src/first_drawing.cpp
    src/first_drawing_room.cpp
    src/first_drawing_room.hpp
    src/first_drawing_sizes.cpp
    src/first_drawing_sizes.hpp
    src/glyphs.cpp
    src/glyphs.hpp
    src/harness.cpp
    src/hidden_lines.cpp
    src/hidden_lines.hpp
    src/magnetic_lines.cpp
    src/model.cpp
    src/model_annotations.cpp
    src/model_sizes.cpp
    src/model_sizes.hpp
    src/own_symbols.cpp
    src/painter.hpp
    src/shading.cpp
    src/shading.hpp
    src/sheet_graphics.cpp
    src/draw_views.cpp
    src/draw_dimensions.cpp
    src/line_gaps.cpp
    src/view_placing.cpp
    src/sheet_parts.hpp
    src/sheet_items.cpp
    src/styles.cpp
    src/symbols.cpp
    src/tables.cpp
    src/template.cpp
    src/title_block.cpp
    src/title_block_dxf.cpp
    src/vec.hpp
    src/view_compute.cpp
    src/view_compute.hpp
    src/view_cuts.cpp
    src/view_edges.cpp
    src/view_holes.cpp
    src/view_lines.cpp
    src/view_parts.hpp
    src/view_geometry.cpp
    src/view_print.cpp
    src/view_print.hpp
    src/view_store.cpp
    src/worker.cpp
    src/worker.hpp
)
add_library(spark3d::drawing ALIAS spark3d_drawing)

target_include_directories(spark3d_drawing
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(spark3d_drawing SYSTEM
    PRIVATE
        ${OpenCASCADE_INCLUDE_DIR}
)

target_link_directories(spark3d_drawing
    PRIVATE
        ${OpenCASCADE_LIBRARY_DIR}
)

find_package(Threads REQUIRED)

target_link_libraries(spark3d_drawing
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
    PRIVATE
        spark3d::package
        spark3d::process
        nlohmann_json::nlohmann_json
        Threads::Threads
        ${SPARK3D_DRAWING_OCCT_LIBS}
)

target_compile_features(spark3d_drawing PUBLIC cxx_std_20)

# The program that writes and reads DWG files. It is separate from the app: see dwg_program.cpp.
if(NOT SPARK3D_MOBILE)
    find_package(unofficial-libredwg CONFIG QUIET)
    # The name of the target depends on the compiler.
    set(_spark3d_libredwg "")
    foreach(_target IN ITEMS unofficial::libredwg::libredwg unofficial::libredwg::redwg)
        if(TARGET ${_target})
            set(_spark3d_libredwg ${_target})
        endif()
    endforeach()
    if(_spark3d_libredwg)
        add_executable(spark3d_dwg_program program/dwg_program.cpp program/dwg_reading.cpp program/dwg_reading.hpp)
        # The app looks for it in its own folder.
        set_target_properties(spark3d_dwg_program PROPERTIES
            OUTPUT_NAME "spark3d-dwg"
            RUNTIME_OUTPUT_DIRECTORY "${SPARK3D_BINARY_DIR}/ui/shell"
        )
        target_link_libraries(spark3d_dwg_program PRIVATE spark3d_compile_options ${_spark3d_libredwg})
        target_compile_features(spark3d_dwg_program PRIVATE cxx_std_20)
    elseif(SPARK3D_REQUIRE_DEPS)
        message(FATAL_ERROR "SPARK3D_REQUIRE_DEPS is ON, but not found: libredwg")
    else()
        message(WARNING "LibreDWG was not found, so drawings cannot be saved as DWG files")
    endif()
endif()
