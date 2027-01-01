set(SPARK3D_ASM_OCCT_LIBS
    TKernel
    TKMath
    TKG3d
    TKGeomBase
    TKBRep
    TKTopAlgo
    TKMesh
    TKBO
    TKPrim
    TKCAF
    TKLCAF
    TKCDF
    TKXCAF
)

add_library(spark3d_assembly STATIC
    src/assembly_engine.cpp
    src/assembly_mates.cpp
    src/assembly_clearance.cpp
    src/constraint_solver.cpp
    src/constraint_equations.cpp
    src/constraint_equations.hpp
    src/constraint_terms.cpp
    src/constraint_terms.hpp
    src/free_motions.cpp
    src/free_motions.hpp
    src/small_matrix.cpp
    src/small_matrix.hpp
    src/solver_math.hpp
    src/clearance.cpp
    src/contact.cpp
    src/removal_path.cpp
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
