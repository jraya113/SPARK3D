set(SPARK3D_FREEFORM_OCCT_LIBS
    TKernel
    TKMath
    TKG2d
    TKG3d
    TKGeomBase
    TKBRep
    TKTopAlgo
)

add_library(spark3d_freeform STATIC
    src/cage.cpp
    src/cage_edit.cpp
    src/cage_fit.cpp
    src/cage_fit.hpp
    src/cage_join.cpp
    src/cage_join.hpp
    src/cage_sections.cpp
    src/cage_shape.cpp
    src/cage_symmetry.cpp
    src/cage_symmetry.hpp
    src/measured_line.cpp
    src/measured_line.hpp
    src/subdivision.cpp
    src/subdivision.hpp
)
add_library(spark3d::freeform ALIAS spark3d_freeform)

target_include_directories(spark3d_freeform
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(spark3d_freeform SYSTEM
    PRIVATE
        ${OpenCASCADE_INCLUDE_DIR}
)

target_link_directories(spark3d_freeform
    PRIVATE
        ${OpenCASCADE_LIBRARY_DIR}
)

target_link_libraries(spark3d_freeform
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
    PRIVATE
        ${SPARK3D_FREEFORM_OCCT_LIBS}
)

target_compile_features(spark3d_freeform PUBLIC cxx_std_20)
