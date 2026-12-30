# Programs for milling machines, routers, laser and plasma cutters, and the simulator that checks them.
# Zero Qt and zero Open CASCADE: a part comes as triangles or outlines.
find_package(Threads REQUIRED)

add_library(spark3d_machining STATIC
    src/cut_grid.cpp
    src/machine.cpp
    src/mill_check.cpp
    src/program_reader.cpp
    src/program_words.cpp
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
        Threads::Threads
)

target_compile_features(spark3d_machining PUBLIC cxx_std_20)
