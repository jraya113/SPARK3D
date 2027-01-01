set(SPARK3D_CONNECT_OCCT_LIBS
    TKernel
    TKMath
    TKG2d
    TKG3d
    TKGeomBase
    TKGeomAlgo
    TKBRep
    TKTopAlgo
    TKPrim
    TKBO
    TKBool
    TKFillet
    TKOffset
    TKShHealing
)

add_library(spark3d_connect_faces STATIC
    src/arms.cpp
    src/connect_faces.cpp
    src/connect_plan.cpp
    src/connect_solids.cpp
    src/connect_checks.cpp
    src/course.cpp
    src/convex_hull.cpp
    src/free_space.cpp
    src/lattice.cpp
    src/terminals.cpp
)
add_library(spark3d::connect_faces ALIAS spark3d_connect_faces)

target_include_directories(spark3d_connect_faces PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_include_directories(spark3d_connect_faces SYSTEM PRIVATE ${OpenCASCADE_INCLUDE_DIR})

target_link_directories(spark3d_connect_faces PRIVATE ${OpenCASCADE_LIBRARY_DIR})

target_link_libraries(spark3d_connect_faces
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
    PRIVATE
        spark3d::meshedit
        ${SPARK3D_CONNECT_OCCT_LIBS}
)

target_compile_features(spark3d_connect_faces PUBLIC cxx_std_20)
