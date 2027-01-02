add_executable(spark3d_bim_tests
    bim_core_tests.cpp
    bim_corrections_tests.cpp
    bim_viewer_tests.cpp
    bim_analysis_tests.cpp
    bim_authoring_tests.cpp
    bim_tablet_contract_tests.cpp
    bim_bridge_tests.cpp
    bim_drawing_tests.cpp
    coordination_tests.cpp
    steel_section_tests.cpp
    frame_solver_tests.cpp
    structure_check_tests.cpp
    part_detail_tests.cpp
    energy_tests.cpp
    site_tests.cpp
    service_tests.cpp
    bim_engineering_tests.cpp
    bim_revit_parity_tests.cpp
    bim_audit_tests.cpp
    bim_report_tests.cpp
    bim_diff_tests.cpp
    bim_mcp_tests.cpp
    bim_constraints_tests.cpp
    bim_worksets_tests.cpp
    bim_final10_tests.cpp
    bim_top20_tests.cpp
    bim_next20_tests.cpp
    bim_final20_tests.cpp
    bim_top50_tests.cpp
    bim_top100_tests.cpp
    bim_batch2_100_tests.cpp
    bim_batch3_tests.cpp
    bim_phase1_tests.cpp
    bim_phase2_tests.cpp
    bim_phase3_tests.cpp
    bim_phase4_tests.cpp
    shared_building_tests.cpp
    bim_phase7_tests.cpp
    bim_phase8_tests.cpp
    bim_phase9_tests.cpp
    bim_phase13_tests.cpp
    bim_priorities_tests.cpp
    bim_detailing_tests.cpp
    bim_ifc_exchange_tests.cpp
    building_edit_tests.cpp
    damaged_forms_tests.cpp
    building_requests_tests.cpp
    building_results_tests.cpp
    building_types_tests.cpp
    building_view_tests.cpp
    schedules_tests.cpp
    part_form_tests.cpp
    building_pictures_tests.cpp
    roofs_and_stairs_tests.cpp
    plan_snap_tests.cpp
    plain_text_tests.cpp
)

target_link_libraries(spark3d_bim_tests
    PRIVATE
        spark3d_compile_options
        spark3d::bim
        GTest::gtest
        GTest::gtest_main
)

include(GoogleTest)
gtest_discover_tests(spark3d_bim_tests DISCOVERY_TIMEOUT 60)

if(TARGET spark3d::bim_engines)
    add_executable(spark3d_bim_engines_tests bim_engines_tests.cpp building_drawing_tests.cpp issue_files_tests.cpp requirements_tests.cpp
        xml_pattern_tests.cpp)
    target_include_directories(spark3d_bim_engines_tests PRIVATE ${PROJECT_SOURCE_DIR}/core/bim_engines/src) # xml_pattern.hpp
    target_link_libraries(spark3d_bim_engines_tests
        PRIVATE
            spark3d_compile_options
            spark3d::bim_engines
            spark3d::io
            spark3d::kernel
            spark3d::package
            spark3d::process
            TKernel
            TKTopAlgo
            TKBRep
            GTest::gtest
            GTest::gtest_main
    )
    target_include_directories(spark3d_bim_engines_tests SYSTEM PRIVATE ${OpenCASCADE_INCLUDE_DIR})
    target_link_directories(spark3d_bim_engines_tests PRIVATE ${OpenCASCADE_LIBRARY_DIR})
    if(TARGET spark3d::simulation_run)
        target_link_libraries(spark3d_bim_engines_tests PRIVATE spark3d::simulation_run)
    else()
        target_link_libraries(spark3d_bim_engines_tests PRIVATE spark3d::simulation)
    endif()
    if(TARGET spark3d_dwg_program)
        add_dependencies(spark3d_bim_engines_tests spark3d_dwg_program)
        target_compile_definitions(spark3d_bim_engines_tests PRIVATE SPARK3D_DWG_PROGRAM="$<TARGET_FILE:spark3d_dwg_program>")
    endif()
    # vcpkg copies its own DLLs, but doesn't know this one. The copy in tests/ is out of reach from here.
    if(WIN32 AND SPARK3D_LIBSLVS_DLL)
        add_custom_command(TARGET spark3d_bim_engines_tests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${SPARK3D_LIBSLVS_DLL}"
                $<TARGET_FILE_DIR:spark3d_bim_engines_tests>
        )
    endif()
    gtest_discover_tests(spark3d_bim_engines_tests DISCOVERY_TIMEOUT 60
        PROPERTIES ENVIRONMENT "SPARK3D_TOOLCHAINS_DIR=${SPARK3D_SOURCE_DIR}/toolchains")
endif()
