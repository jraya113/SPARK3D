set(SPARK3D_SM_OCCT_LIBS
    TKernel
    TKMath
    TKG2d
    TKG3d
    TKGeomBase
    TKGeomAlgo
    TKBRep
    TKMesh
    TKTopAlgo
    TKPrim
    TKBO
    TKBool
    TKShHealing
)

add_library(spark3d_sheetmetal STATIC
    src/bend_roll.cpp
    src/contour_flange.cpp
    src/convert_solid.cpp
    src/edge_folds.cpp
    src/join_edges.cpp
    src/line_fold.cpp
    src/lofted_flange.cpp
    src/openings.cpp
    src/punches.cpp
    src/section_chain.cpp
    src/sheet_check.cpp
    src/sheet_development.cpp
    src/sheet_developer.hpp
    src/sheet_developer.cpp
    src/sheet_outline.cpp
    src/sheet_geometry.cpp
    src/sheet_motion.cpp
    src/sheetmetal_engine.cpp
    src/unfold_refold.cpp
)
add_library(spark3d::sheetmetal ALIAS spark3d_sheetmetal)

target_include_directories(spark3d_sheetmetal
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(spark3d_sheetmetal SYSTEM
    PRIVATE
        ${OpenCASCADE_INCLUDE_DIR}
)

target_link_directories(spark3d_sheetmetal
    PRIVATE
        ${OpenCASCADE_LIBRARY_DIR}
)

target_link_libraries(spark3d_sheetmetal
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
    PRIVATE
        ${SPARK3D_SM_OCCT_LIBS}
)

target_compile_features(spark3d_sheetmetal PUBLIC cxx_std_20)
