# Programs for milling machines, routers, laser and plasma cutters, and the simulator that checks them.
# Zero Qt and zero Open CASCADE: a part comes as triangles or outlines.
find_package(Threads REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

add_library(spark3d_machining STATIC
    src/cut_grid.cpp
    src/drop_cutter.cpp
    src/flat_check.cpp
    src/flat_paths.cpp
    src/flat_program.cpp
    src/flat_job.cpp
    src/free_region.cpp
    src/holder_room.cpp
    src/job_json.cpp
    src/known_machines.cpp
    src/level_operations.cpp
    src/machine.cpp
    src/mill_check.cpp
    src/mill_job.cpp
    src/mill_paths.cpp
    src/mill_programs.cpp
    src/nesting.cpp
    src/path_maker.cpp
    src/polyline.cpp
    src/program_reader.cpp
    src/program_text.cpp
    src/program_words.cpp
    src/raster_operation.cpp
    src/replay.cpp
    src/router_heights.cpp
    src/swept_tool.cpp
)
add_library(spark3d::machining ALIAS spark3d_machining)

target_include_directories(spark3d_machining
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_machining
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
    PRIVATE
        nlohmann_json::nlohmann_json
        spark3d::package
        Threads::Threads
)

target_compile_features(spark3d_machining PUBLIC cxx_std_20)
