find_package(nlohmann_json CONFIG REQUIRED)

# The studies of a document. Every build needs them, so that saving keeps them.
add_library(spark3d_simulation STATIC
    src/infill_plan.cpp
    src/printing.cpp
    src/stiffness.hpp
    src/study.cpp
    src/study_checks.cpp
    src/study_file.cpp
    src/study_texts.cpp
    src/vec.hpp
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
        spark3d::materials
    PRIVATE
        spark3d::constants
        spark3d::package
        nlohmann_json::nlohmann_json
)

target_compile_features(spark3d_simulation PUBLIC cxx_std_20)

# Solving them, where Gmsh and the solvers can run.
if(TARGET spark3d::meshing AND TARGET spark3d::solvers)
    add_library(spark3d_simulation_run STATIC
        src/air_solver.cpp
        src/air_solver_heat.cpp
        src/air_solver.hpp
        src/air_system.cpp
        src/air_system.hpp
        src/bolt_cut.cpp
        src/bolt_cut.hpp
        src/cell_body.cpp
        src/cell_body.hpp
        src/cell_solver.cpp
        src/cell_solver.hpp
        src/cooling_grid.cpp
        src/cooling_grid.hpp
        src/cooling_results.cpp
        src/contact_answers.cpp
        src/contact_answers.hpp
        src/contact_forces.cpp
        src/contact_forces.hpp
        src/contact_search.cpp
        src/contact_search.hpp
        src/deck.cpp
        src/deck_writer.hpp
        src/deck_supports.cpp
        src/deck_loads.cpp
        src/deck_model.cpp
        src/deck_steps.cpp
        src/face_frame.cpp
        src/free_movement.cpp
        src/free_movement.hpp
        src/fatigue.cpp
        src/flow_case.cpp
        src/flow_mesh.cpp
        src/flow_results.cpp
        src/flow_sizes.cpp
        src/flow_space.cpp
        src/impact.cpp
        src/impact_contact.cpp
        src/impact_results.cpp
        src/impact.hpp
        src/in_parallel.hpp
        src/integrate.hpp
        src/optimize_print.cpp
        src/compare.cpp
        src/optimize_shape.cpp
        src/print_mesh.cpp
        src/refine.cpp
        src/print_warping.cpp
        src/print_warping_bricks.cpp
        src/print_warping_solving.cpp
        src/print_warping.hpp
        src/rainflow.cpp
        src/recovery.cpp
        src/recovery.hpp
        src/report.cpp
        src/results.cpp
        src/run_cooling.cpp
        src/run_flow.cpp
        src/run_study.cpp
        src/study_answers.cpp
        src/study_steps.cpp
        src/weld_check.cpp
        src/weld_fatigue.cpp
        src/weld_fatigue.hpp
        src/weld_strength.cpp
        src/weld_strength.hpp
        src/vec.hpp
        src/work_folder.hpp
    )
    add_library(spark3d::simulation_run ALIAS spark3d_simulation_run)

    target_link_libraries(spark3d_simulation_run
        PUBLIC
            spark3d_compile_options
            spark3d::simulation
            spark3d::meshing
        PRIVATE
            spark3d::constants
            spark3d::solvers
            TKernel
            TKMath
            TKG3d
            TKGeomBase
            TKBRep
            TKTopAlgo
            TKMesh
            TKPrim
            TKBO
            TKShHealing
    )
    target_include_directories(spark3d_simulation_run SYSTEM
        PRIVATE
            ${OpenCASCADE_INCLUDE_DIR}
    )

    target_compile_features(spark3d_simulation_run PUBLIC cxx_std_20)
endif()
