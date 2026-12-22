# Checks of the surface of a body that decide whether it can be molded: draft, undercuts and wall
# thickness. They work on triangles and need no Open CASCADE.
add_library(spark3d_inspection STATIC
    src/surface_checks.cpp
)
add_library(spark3d::inspection ALIAS spark3d_inspection)

target_include_directories(spark3d_inspection
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_inspection
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
)

target_compile_features(spark3d_inspection PUBLIC cxx_std_20)
