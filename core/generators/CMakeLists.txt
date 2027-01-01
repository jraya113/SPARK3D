# Standard machine parts from a few numbers: gears, shafts, springs, bearings, bolted joints
# and frames. Programs that only need the library of standard parts take this module, the kernel, and the tables of hobby parts.
# All geometry goes through the kernel, so nothing here includes Open CASCADE.
add_library(spark3d_generators STATIC
    src/bar_nesting.cpp
    src/bearing_shapes.cpp
    src/bearings.cpp
    src/bolts.cpp
    src/cams.cpp
    src/connectors.cpp
    src/drive_outlines.cpp
    src/drives.cpp
    src/frames.cpp
    src/gears.cpp
    src/harness_layout.cpp
    src/harness_plan.cpp
    src/hoses.cpp
    src/keyways.cpp
    src/extrusion_parts.cpp
    src/library.cpp
    src/library_bearings.cpp
    src/library_extrusion_hardware.cpp
    src/library_hobby.cpp
    src/library_keys_and_seals.cpp
    src/library_linear.cpp
    src/library_lumber.cpp
    src/library_materials.cpp
    src/library_other_bearings.cpp
    src/library_pins_and_rings.cpp
    src/library_tables.cpp
    src/hobby_shapes.cpp
    src/hole_sizes.cpp
    src/modeled_threads.cpp
    src/mold_base.cpp
    src/part_shapes.cpp
    src/pipe_tables.cpp
    src/pipes.cpp
    src/port_routes.cpp
    src/profile_tables.cpp
    src/profiles.cpp
    src/route_network.cpp
    src/routes.cpp
    src/shafts.cpp
    src/slot_profiles.cpp
    src/seals.cpp
    src/sloped_lines.cpp
    src/splines.cpp
    src/springs.cpp
    src/tracks.cpp
)
add_library(spark3d::generators ALIAS spark3d_generators)

target_include_directories(spark3d_generators
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_generators
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
    PRIVATE
        spark3d::hobby
)

target_compile_features(spark3d_generators PUBLIC cxx_std_20)
