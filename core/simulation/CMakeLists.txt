find_package(nlohmann_json CONFIG REQUIRED)

# The studies of a document. Every build needs them, so that saving keeps them.
add_library(spark3d_simulation STATIC
    src/study.cpp
)
add_library(spark3d::simulation ALIAS spark3d_simulation)

target_include_directories(spark3d_simulation
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_simulation
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
    PRIVATE
        nlohmann_json::nlohmann_json
)

target_compile_features(spark3d_simulation PUBLIC cxx_std_20)

# Solving them, where Gmsh and the solvers can run.
if(TARGET spark3d::meshing AND TARGET spark3d::solvers)
    add_library(spark3d_simulation_run STATIC
        src/deck.cpp
        src/integrate.hpp
        src/report.cpp
        src/results.cpp
        src/run_study.cpp
        src/vec.hpp
    )
    add_library(spark3d::simulation_run ALIAS spark3d_simulation_run)

    target_link_libraries(spark3d_simulation_run
        PUBLIC
            spark3d_compile_options
            spark3d::simulation
            spark3d::meshing
        PRIVATE
            spark3d::solvers
    )

    target_compile_features(spark3d_simulation_run PUBLIC cxx_std_20)
endif()
