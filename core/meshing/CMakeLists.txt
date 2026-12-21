find_package(gmsh CONFIG REQUIRED)

add_library(spark3d_meshing STATIC
    src/gmsh_mesher.cpp
)
add_library(spark3d::meshing ALIAS spark3d_meshing)

target_include_directories(spark3d_meshing
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(spark3d_meshing SYSTEM
    PRIVATE
        ${OpenCASCADE_INCLUDE_DIR}
)

target_link_directories(spark3d_meshing
    PRIVATE
        ${OpenCASCADE_LIBRARY_DIR}
)

target_link_libraries(spark3d_meshing
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
    PRIVATE
        TKernel
        TKMath
        TKBRep
        TKTopAlgo
        TKMesh
        $<IF:$<TARGET_EXISTS:gmsh::shared>,gmsh::shared,gmsh::lib>
)

target_compile_features(spark3d_meshing PUBLIC cxx_std_20)
