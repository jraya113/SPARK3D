add_library(spark3d_solvers STATIC
    src/solver_backend.cpp
    src/solver_runner.cpp
)
add_library(spark3d::solvers ALIAS spark3d_solvers)

target_include_directories(spark3d_solvers
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_solvers
    PUBLIC
        spark3d_compile_options
    PRIVATE
        spark3d::process
)

target_compile_features(spark3d_solvers PUBLIC cxx_std_20)
