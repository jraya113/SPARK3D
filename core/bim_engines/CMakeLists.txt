# Connects the buildings of core/bim with the geometry, drawing and simulation engines.
find_package(unofficial-libharu CONFIG REQUIRED)

add_library(spark3d_bim_engines STATIC
    include/spark3d/bim_engines/bim_engines.hpp
    include/spark3d/bim_engines/building_drawing.hpp
    include/spark3d/bim_engines/building_files.hpp
    include/spark3d/bim_engines/cutting_plan.hpp
    include/spark3d/bim_engines/issue_files.hpp
    include/spark3d/bim_engines/part_shapes.hpp
    include/spark3d/bim_engines/profile_catalog.hpp
    include/spark3d/bim_engines/requirements.hpp
    src/brep_bridge.cpp
    src/building_files.cpp
    src/building_painter.cpp
    src/building_sheets.cpp
    src/cad_bridge.cpp
    src/cutting_plan.cpp
    src/exact_shapes.cpp
    src/exact_shapes.hpp
    src/ids_values.cpp
    src/ids_values.hpp
    src/issue_files.cpp
    src/part_shapes.cpp
    src/plan_reader.cpp
    src/plan_reader.hpp
    src/profile_catalog.cpp
    src/requirements.cpp
    src/svg_pdf.cpp
    src/svg_pdf.hpp
    src/xml_pattern.cpp
    src/xml_pattern.hpp
    src/xml_tree.cpp
    src/xml_tree.hpp
)
add_library(spark3d::bim_engines ALIAS spark3d_bim_engines)

target_include_directories(spark3d_bim_engines
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_bim_engines
    PUBLIC
        spark3d_compile_options
        spark3d::bim
        spark3d::drawing
        spark3d::kernel
    PRIVATE
        spark3d::constants
        spark3d::document
        spark3d::generators
        spark3d::io
        spark3d::package
        spark3d::process
        spark3d::sketch
        unofficial::libharu::hpdf
)

target_compile_features(spark3d_bim_engines PUBLIC cxx_std_20)

# Tablets have no solver.
if(TARGET spark3d::simulation_run)
    target_sources(spark3d_bim_engines PRIVATE src/fea_bridge.cpp)
    target_link_libraries(spark3d_bim_engines PRIVATE spark3d::simulation_run)
else()
    target_sources(spark3d_bim_engines PRIVATE src/no_fea_bridge.cpp)
endif()

if(NOT SPARK3D_MOBILE)
    add_executable(spark3d_bim_program program/bim_program.cpp)
    set_target_properties(spark3d_bim_program PROPERTIES
        OUTPUT_NAME "spark3d-bim"
        RUNTIME_OUTPUT_DIRECTORY "${SPARK3D_BINARY_DIR}/ui/shell"
    )
    target_link_libraries(spark3d_bim_program PRIVATE spark3d::bim_engines)
endif()
