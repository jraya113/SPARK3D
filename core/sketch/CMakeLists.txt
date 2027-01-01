add_library(spark3d_sketch STATIC
    src/sketch_solver.cpp
    src/datum_projection.cpp
    src/parametric_sketch.cpp
    src/profile_check.cpp
    src/sketch_auto_dimension.cpp
    src/sketch_conflict.cpp
    src/sketch_editor.cpp
    src/sketch_editor_insert.cpp
    src/sketch_editor_constraints.cpp
    src/sketch_editor_dimensions.cpp
    src/sketch_editor_trim.cpp
    src/sketch_editor_copies.cpp
    src/sketch_editor_parts.hpp
    src/sketch_geometry.cpp
    src/sketch_edit_shapes.cpp
    src/sketch_relations.cpp
    src/sketch_relations.hpp
    src/sketch_shapes.cpp
    src/sketch_slots_polygons.cpp
    src/sketch_shape_sizes.cpp
    src/sketch_geometry.hpp
    src/sketch_solve.cpp
    src/sketch_first_size.cpp
    src/sketch_freedom.cpp
    src/sketch_solve.hpp
    src/sketch_steps.cpp
    src/space_editor.cpp
    src/space_solver.cpp
)
add_library(spark3d::sketch ALIAS spark3d_sketch)

target_include_directories(spark3d_sketch
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(spark3d_sketch SYSTEM
    PRIVATE
        ${SPARK3D_LIBSLVS_INCLUDE_DIR}
)

target_link_libraries(spark3d_sketch
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
        spark3d::document
    PRIVATE
        spark3d_libslvs_imported
)

target_compile_features(spark3d_sketch PUBLIC cxx_std_20)
