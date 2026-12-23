set(SPARK3D_ASM_OCCT_LIBS
    TKernel
    TKMath
    TKG3d
    TKGeomBase
    TKBRep
    TKTopAlgo
    TKMesh
    TKCAF
    TKLCAF
    TKCDF
    TKXCAF
)

add_library(spark3d_assembly STATIC
    src/assembly_engine.cpp
    src/constraint_solver.cpp
    src/contact.cpp
    src/datum.cpp
    src/link_motion.hpp
    src/line_through.cpp
    src/outline.cpp
    src/explode.cpp
)
add_library(spark3d::assembly ALIAS spark3d_assembly)

target_include_directories(spark3d_assembly
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(spark3d_assembly SYSTEM
    PRIVATE
        ${OpenCASCADE_INCLUDE_DIR}
)

target_link_directories(spark3d_assembly
    PRIVATE
        ${OpenCASCADE_LIBRARY_DIR}
)

target_link_libraries(spark3d_assembly
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
    PRIVATE
        ${SPARK3D_ASM_OCCT_LIBS}
)

target_compile_features(spark3d_assembly PUBLIC cxx_std_20)
