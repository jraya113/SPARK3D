add_library(spark3d_meshedit STATIC
    src/combine.cpp
    src/distance_field.cpp
    src/lattice.cpp
    src/lattice_cells.cpp
    src/quads.cpp
    src/quad_press.cpp
    src/remesh.cpp
    src/repair.cpp
    src/section.cpp
    src/texture.cpp
    src/topology.cpp
)
add_library(spark3d::meshedit ALIAS spark3d_meshedit)

target_include_directories(spark3d_meshedit PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_link_libraries(spark3d_meshedit
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
)

if(TARGET manifold::manifold)
    target_sources(spark3d_meshedit PRIVATE src/solids.cpp)
    target_compile_definitions(spark3d_meshedit PRIVATE SPARK3D_HAS_MANIFOLD=1)
    target_link_libraries(spark3d_meshedit PRIVATE manifold::manifold)
endif()

target_compile_features(spark3d_meshedit PUBLIC cxx_std_20)
