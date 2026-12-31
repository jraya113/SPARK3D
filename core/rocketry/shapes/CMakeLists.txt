# The solids of model rockets. Apart from the rest of rocketry, which needs no kernel.
add_library(spark3d_rocket_shapes STATIC
    src/rocket_shapes.cpp
)
add_library(spark3d::rocket_shapes ALIAS spark3d_rocket_shapes)

target_include_directories(spark3d_rocket_shapes
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_rocket_shapes
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
        spark3d::rocketry
)

target_compile_features(spark3d_rocket_shapes PUBLIC cxx_std_20)
