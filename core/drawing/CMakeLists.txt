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
    src/cut_views.cpp
    src/cut_views.hpp
    src/dimension_sets.cpp
    src/dimension_text.cpp
    src/dimensions.cpp
    src/drawing.cpp
    src/drawing_editor.cpp
    src/drawing_file.cpp
    src/dxf_export.cpp
    src/feature_notes.cpp
    src/glyphs.cpp
    src/glyphs.hpp
    src/harness.cpp
    src/hidden_lines.cpp
    src/hidden_lines.hpp
    src/model.cpp
    src/model_annotations.cpp
    src/painter.hpp
    src/shading.cpp
    src/shading.hpp
    src/sheet_graphics.cpp
    src/sheet_items.cpp
    src/symbols.cpp
    src/tables.cpp
    src/template.cpp
    src/title_block.cpp
    src/title_block_dxf.cpp
    src/vec.hpp
    src/view_geometry.cpp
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
        nlohmann_json::nlohmann_json
        Threads::Threads
        ${SPARK3D_DRAWING_OCCT_LIBS}
)

target_compile_features(spark3d_drawing PUBLIC cxx_std_20)
