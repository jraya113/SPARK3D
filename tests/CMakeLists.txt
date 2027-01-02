add_executable(spark3d_core_tests
    core_tests.cpp
    core_tests_main.cpp
    datum_tests.cpp
    face_pattern_tests.cpp
    work_feature_tests.cpp
    animation_tests.cpp
    component_tests.cpp
    bom_totals_tests.cpp
    body_to_part_tests.cpp
    linked_copies_tests.cpp
    linked_parts_tests.cpp
    assembly_reuse_tests.cpp
    body_cut_tests.cpp
    part_parameters_tests.cpp
    document_changes_tests.cpp
    saved_feature_tests.cpp
    derive_tests.cpp
    fastener_stack_tests.cpp
    large_assembly_tests.cpp
    constraint_solver_tests.cpp
    document_file_tests.cpp
    old_files_tests.cpp
    document_schema_tests.cpp
    file_contents_tests.cpp
    presentation_file_tests.cpp
    shown_bodies_tests.cpp
    sheet_file_tests.cpp
    file_names_tests.cpp
    feature_history_tests.cpp
    rebuild_checkpoints_tests.cpp
    freeform_tests.cpp
    freeform_tools_tests.cpp
    modeling_features_tests.cpp
    noted_threads_tests.cpp
    decal_tests.cpp
    sheet_metal_feature_tests.cpp
    sketch_solids_tests.cpp
    surface_blend_tests.cpp
    surface_heal_tests.cpp
    bridge_curve_tests.cpp
    surface_points_tests.cpp
    section_match_tests.cpp
    sweep_law_tests.cpp
    surface_features_tests.cpp
    small_holes_tests.cpp
    surface_samples_tests.cpp
    surface_history_tests.cpp
    body_features_tests.cpp
    random_editing_tests.cpp
    steady_order_tests.cpp
    face_origins_tests.cpp
    wall_names_tests.cpp
    plastic_features_tests.cpp
    flat_outline_tests.cpp
    print_features_tests.cpp
    part_from_views_tests.cpp
    composite_tests.cpp
    part_command_tests.cpp
    smooth_fillet_tests.cpp
    library_fault_tests.cpp
    shell_details_tests.cpp
    shell_walls_tests.cpp
    seam_tests.cpp
    side_work_tests.cpp
    rounds_and_bridges_tests.cpp
    bend_part_tests.cpp
    unwrap_tests.cpp
    space_sketch_tests.cpp
    compare_tests.cpp
    measure_tests.cpp
    related_items_tests.cpp
    delete_faces_tests.cpp
    edit_faces_tests.cpp
    press_pull_tests.cpp
    goal_seek_tests.cpp
    model_review_tests.cpp
    fastener_fill_tests.cpp
    fastener_places_tests.cpp
    part_fit_tests.cpp
    motion_solver_tests.cpp
    configuration_tests.cpp
    design_rules_tests.cpp
    parameter_sheet_tests.cpp
    table_file_tests.cpp
    length_unit_tests.cpp
    body_materials_tests.cpp
    browser_notes_tests.cpp
    properties_and_forms_tests.cpp
    annotation_rule_tests.cpp
    annotation_view_tests.cpp
    definition_check_tests.cpp
    hole_callout_tests.cpp
    mbd_tests.cpp
    model_sizes_tests.cpp
    stack_up_tests.cpp
    stack_up_angle_tests.cpp
    weld_bead_tests.cpp
    weld_groove_tests.cpp
    weld_other_tests.cpp
    weld_feature_tests.cpp
    weld_symbol_tests.cpp
    weld_base_tests.cpp
    weld_document_fixture.hpp
    weld_test_shapes.hpp
    weld_tests.cpp
)

if(TARGET OpenXLSX::OpenXLSX)
    target_compile_definitions(spark3d_core_tests PRIVATE SPARK3D_HAS_EXCEL=1)
    target_link_libraries(spark3d_core_tests PRIVATE OpenXLSX::OpenXLSX)
endif()

target_include_directories(spark3d_core_tests PRIVATE ${PROJECT_SOURCE_DIR}/core/kernel/src) # For side_work.hpp alone
target_link_libraries(spark3d_core_tests
    PRIVATE
        spark3d_compile_options
        spark3d::kernel
        spark3d::assembly
        spark3d::freeform
        spark3d::document
        spark3d::mbd
        spark3d::package
        GTest::gtest
)

if(TARGET spark3d::sketch)
    target_compile_definitions(spark3d_core_tests PRIVATE SPARK3D_HAS_SKETCH=1)
    target_link_libraries(spark3d_core_tests PRIVATE spark3d::sketch)
    target_sources(spark3d_core_tests PRIVATE sketch_tests.cpp sketch_shape_tests.cpp sketch_link_tests.cpp
        sketch_datum_tests.cpp sketch_repair_tests.cpp sketch_steps_tests.cpp)
endif()
if(TARGET spark3d::recognition)
    target_link_libraries(spark3d_core_tests PRIVATE spark3d::recognition TKernel TKTopAlgo TKBRep)
    target_include_directories(spark3d_core_tests SYSTEM PRIVATE ${OpenCASCADE_INCLUDE_DIR})
    target_link_directories(spark3d_core_tests PRIVATE ${OpenCASCADE_LIBRARY_DIR})
    target_sources(spark3d_core_tests PRIVATE placed_copy_tests.cpp recognition_tests.cpp recognition_forms_tests.cpp recognition_limits_tests.cpp recognition_details_tests.cpp recognition_sizes_tests.cpp design_history_tests.cpp
        sheet_metal_history_tests.cpp)
    target_link_libraries(spark3d_core_tests PRIVATE nlohmann_json::nlohmann_json)
endif()

# Copy runtime DLLs on Windows so ctest runs cleanly out of the box.
if(WIN32)
    if(DEFINED SPARK3D_LIBSLVS_DLL AND EXISTS "${SPARK3D_LIBSLVS_DLL}")
        add_custom_command(TARGET spark3d_core_tests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${SPARK3D_LIBSLVS_DLL}"
                $<TARGET_FILE_DIR:spark3d_core_tests>
        )
    endif()
    # vcpkg already copies OCCT's DLLs, one program at a time. A second copy here would overwrite
    # DLLs that a test running in the same parallel build has loaded ("Permission denied").
    if(NOT VCPKG_APPLOCAL_DEPS)
        if(DEFINED OpenCASCADE_BINARY_DIR AND EXISTS "${OpenCASCADE_BINARY_DIR}")
            set(_spark3d_occt_bin "${OpenCASCADE_BINARY_DIR}")
        elseif(DEFINED OpenCASCADE_LIBRARY_DIR AND EXISTS "${OpenCASCADE_LIBRARY_DIR}/../bin")
            set(_spark3d_occt_bin "${OpenCASCADE_LIBRARY_DIR}/../bin")
        endif()
        if(DEFINED _spark3d_occt_bin)
            add_custom_command(TARGET spark3d_core_tests POST_BUILD
                COMMAND ${CMAKE_COMMAND} -E copy_directory_if_different
                    "${_spark3d_occt_bin}"
                    $<TARGET_FILE_DIR:spark3d_core_tests>
            )
        endif()
    endif()
endif()

include(GoogleTest)

# The files of SPARK3D themselves, without Open CASCADE
find_package(nlohmann_json CONFIG REQUIRED)
add_executable(spark3d_package_tests
    documents_in_file_tests.cpp
    package_tests.cpp
    property_texts_tests.cpp
    revisions_tests.cpp
)
target_link_libraries(spark3d_package_tests
    PRIVATE
        spark3d_compile_options
        spark3d::package
        nlohmann_json::nlohmann_json
        GTest::gtest
        GTest::gtest_main
)
gtest_discover_tests(spark3d_package_tests DISCOVERY_TIMEOUT 60)

# vcpkg copies only the DLLs a program links to. Qt's QML plugins load more of them at run time,
# so tests that show QML also search vcpkg's own folder.
set(_spark3d_qml_test_properties)
if(WIN32 AND VCPKG_APPLOCAL_DEPS)
    set(_spark3d_vcpkg_bin "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/bin")
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        set(_spark3d_vcpkg_bin "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/debug/bin")
    endif()
    set(_spark3d_qml_test_properties
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${_spark3d_vcpkg_bin}")
endif()

# The build starts each test program to list its tests. On a busy computer that can take longer
# than CMake's limit of 5 seconds.
target_compile_definitions(spark3d_core_tests PRIVATE SPARK3D_OLD_FILES="${CMAKE_CURRENT_SOURCE_DIR}/data/old_files")
gtest_discover_tests(spark3d_core_tests DISCOVERY_TIMEOUT 60)

add_executable(spark3d_generator_tests
    bar_nesting_tests.cpp
    content_center_tests.cpp
    hobby_parts_tests.cpp
    custom_parts_tests.cpp
    frame_tests.cpp
    generator_tests.cpp
    calculator_tests.cpp
    drive_tests.cpp
    track_tests.cpp
    library_tests.cpp
    mold_base_tests.cpp
    mold_parts_tests.cpp
    mold_slides_tests.cpp
    mold_split_tests.cpp
    harness_plan_tests.cpp
    pipe_fitting_tests.cpp
    route_tests.cpp
)
target_link_libraries(spark3d_generator_tests
    PRIVATE
        spark3d_compile_options
        spark3d::kernel
        spark3d::document
        spark3d::generators
        spark3d::hobby
        spark3d::calculators
        spark3d::materials
        GTest::gtest
        GTest::gtest_main
)
gtest_discover_tests(spark3d_generator_tests DISCOVERY_TIMEOUT 60)

if(TARGET spark3d::trade)
    add_executable(spark3d_trade_tests trade_tests.cpp)
    target_link_libraries(spark3d_trade_tests
        PRIVATE
            spark3d_compile_options
            spark3d::kernel
            spark3d::document
            spark3d::trade
            nlohmann_json::nlohmann_json
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_trade_tests DISCOVERY_TIMEOUT 60)
endif()

add_executable(spark3d_aircraft_tests
    aerodynamics_tests.cpp
    aircraft_tests.cpp
)
target_link_libraries(spark3d_aircraft_tests
    PRIVATE
        spark3d_compile_options
        spark3d::kernel
        spark3d::aircraft
        GTest::gtest
        GTest::gtest_main
)
if(TARGET spark3d_aerodynamics_program)
    add_dependencies(spark3d_aircraft_tests spark3d_aerodynamics_program)
    target_compile_definitions(spark3d_aircraft_tests
        PRIVATE SPARK3D_AERODYNAMICS_PROGRAM="$<TARGET_FILE:spark3d_aerodynamics_program>")
endif()
gtest_discover_tests(spark3d_aircraft_tests DISCOVERY_TIMEOUT 60)

if(TARGET spark3d::motion)
    add_executable(spark3d_motion_tests
        motion_engine_tests.cpp
        motion_study_tests.cpp
    )
    target_link_libraries(spark3d_motion_tests
        PRIVATE
            spark3d_compile_options
            spark3d::motion
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_motion_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::flight)
    add_executable(spark3d_flight_tests
        flight_tests.cpp
    )
    target_link_libraries(spark3d_flight_tests
        PRIVATE
            spark3d_compile_options
            spark3d::flight
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_flight_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::aircraft_flight)
    add_executable(spark3d_airplane_flight_tests
        airplane_flight_tests.cpp
        multirotor_flight_tests.cpp
    )
    target_link_libraries(spark3d_airplane_flight_tests
        PRIVATE
            spark3d_compile_options
            spark3d::aircraft_flight
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_airplane_flight_tests DISCOVERY_TIMEOUT 60)

    add_executable(spark3d_ready_designs_tests
        ready_designs_tests.cpp
    )
    target_link_libraries(spark3d_ready_designs_tests
        PRIVATE
            spark3d_compile_options
            spark3d::aircraft_flight
            GTest::gtest
            GTest::gtest_main
    )
    target_compile_definitions(spark3d_ready_designs_tests
        PRIVATE SPARK3D_DESIGNS_FOLDER="${SPARK3D_SOURCE_DIR}/designs")
    if(TARGET spark3d::io)
        target_link_libraries(spark3d_ready_designs_tests PRIVATE spark3d::io)
        target_compile_definitions(spark3d_ready_designs_tests PRIVATE SPARK3D_READS_STEP)
    endif()
    if(TARGET spark3d_aerodynamics_program)
        add_dependencies(spark3d_ready_designs_tests spark3d_aerodynamics_program)
        target_compile_definitions(spark3d_ready_designs_tests
            PRIVATE SPARK3D_AERODYNAMICS_PROGRAM="$<TARGET_FILE:spark3d_aerodynamics_program>")
    endif()
    gtest_discover_tests(spark3d_ready_designs_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::rocket_flight)
    add_executable(spark3d_rocket_flight_tests
        rocket_flight_tests.cpp
    )
    target_link_libraries(spark3d_rocket_flight_tests
        PRIVATE
            spark3d_compile_options
            spark3d::rocket_flight
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_rocket_flight_tests DISCOVERY_TIMEOUT 60)
endif()

add_executable(spark3d_rocket_part_tests
    openrocket_import_tests.cpp
    openrocket_test_design.hpp
    rocket_part_tests.cpp
)
target_link_libraries(spark3d_rocket_part_tests
    PRIVATE
        spark3d_compile_options
        spark3d::kernel
        spark3d::document
        spark3d::rocket_shapes
        spark3d::rocketry
        GTest::gtest
        GTest::gtest_main
)
gtest_discover_tests(spark3d_rocket_part_tests DISCOVERY_TIMEOUT 60)

add_executable(spark3d_process_tests
    process_tests.cpp
)
target_link_libraries(spark3d_process_tests
    PRIVATE
        spark3d_compile_options
        spark3d::process
        GTest::gtest
        GTest::gtest_main
)
gtest_discover_tests(spark3d_process_tests DISCOVERY_TIMEOUT 60)

add_executable(spark3d_rocketry_tests
    rocketry_tests.cpp
)
target_link_libraries(spark3d_rocketry_tests
    PRIVATE
        spark3d_compile_options
        spark3d::rocketry
        GTest::gtest
        GTest::gtest_main
)
gtest_discover_tests(spark3d_rocketry_tests DISCOVERY_TIMEOUT 60)

if(TARGET spark3d::electronics)
    add_executable(spark3d_electronics_tests
        arm_firmware_tests.cpp
        circuit_tests.cpp
        electronics_tests.cpp
        esp32_firmware_tests.cpp
        kicad_library_tests.cpp
        kicad_program_tests.cpp
        plc_tests.cpp
        raspberry_pi_tests.cpp
        wiring_tests.cpp
    )
    target_link_libraries(spark3d_electronics_tests
        PRIVATE
            spark3d_compile_options
            spark3d::electronics
            spark3d::plc
            GTest::gtest
            GTest::gtest_main
    )
    if(TARGET spark3d::io)
        target_compile_definitions(spark3d_electronics_tests PRIVATE SPARK3D_HAS_KICAD_DEVICE=1)
    endif()
    if(TARGET spark3d_circuit_program)
        add_dependencies(spark3d_electronics_tests spark3d_circuit_program)
        target_compile_definitions(spark3d_electronics_tests
            PRIVATE SPARK3D_CIRCUIT_PROGRAM="$<TARGET_FILE:spark3d_circuit_program>")
        if(TARGET spark3d_esp32_library)
            target_compile_definitions(spark3d_electronics_tests PRIVATE SPARK3D_ESP32_SIMULATION=1)
        endif()
    endif()
    # Lets the tests find a Renode that scripts/setup_tools installed.
    gtest_discover_tests(spark3d_electronics_tests DISCOVERY_TIMEOUT 60
        PROPERTIES ENVIRONMENT "SPARK3D_TOOLCHAINS_DIR=${SPARK3D_SOURCE_DIR}/toolchains"
    )
endif()

add_executable(spark3d_material_tests
    material_tests.cpp
)
target_link_libraries(spark3d_material_tests
    PRIVATE
        spark3d_compile_options
        spark3d::materials
        GTest::gtest
        GTest::gtest_main
)
gtest_discover_tests(spark3d_material_tests DISCOVERY_TIMEOUT 60)

if(TARGET spark3d::drawing)
    add_executable(spark3d_drawing_tests
        drawing_tests.cpp
        drawing_arrange_tests.cpp
        drawing_bodies_tests.cpp
        drawing_view_store_tests.cpp
        drawing_first_tests.cpp
        drawing_cut_views_tests.cpp
        drawing_view_kinds_tests.cpp
    drawing_thread_lines_tests.cpp
        drawing_sources_tests.cpp
        drawing_feature_notes_tests.cpp
        drawing_styles_tests.cpp
        drawing_template_tests.cpp
    )
    target_link_libraries(spark3d_drawing_tests
        PRIVATE
            spark3d_compile_options
            spark3d::kernel
            spark3d::drawing
            GTest::gtest
            GTest::gtest_main
    )
    if(TARGET spark3d_dwg_program)
        add_dependencies(spark3d_drawing_tests spark3d_dwg_program)
        target_compile_definitions(spark3d_drawing_tests PRIVATE SPARK3D_DWG_PROGRAM="$<TARGET_FILE:spark3d_dwg_program>")
        target_link_libraries(spark3d_drawing_tests PRIVATE spark3d::process)
        if(SPARK3D_DWG2DXF_EXECUTABLE)
            target_compile_definitions(spark3d_drawing_tests PRIVATE SPARK3D_DWG2DXF_EXECUTABLE="${SPARK3D_DWG2DXF_EXECUTABLE}")
        endif()
    endif()
    gtest_discover_tests(spark3d_drawing_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::render)
    add_executable(spark3d_render_tests
        render_tests.cpp
    )
    # Some tests look at single steps of the renderer.
    target_include_directories(spark3d_render_tests PRIVATE ${SPARK3D_SOURCE_DIR}/viewport/render/src)
    target_link_libraries(spark3d_render_tests
        PRIVATE
            spark3d_compile_options
            spark3d::kernel
            spark3d::render
            GTest::gtest
            GTest::gtest_main
    )
    # The tests check that the libraries in this build are really used.
    foreach(_library IN ITEMS embree:SPARK3D_HAS_EMBREE OpenImageDenoise:SPARK3D_HAS_DENOISER)
        string(REPLACE ":" ";" _library "${_library}")
        list(GET _library 0 _target)
        list(GET _library 1 _name)
        if(TARGET ${_target})
            target_compile_definitions(spark3d_render_tests PRIVATE ${_name})
        endif()
    endforeach()
    gtest_discover_tests(spark3d_render_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::io)
    add_executable(spark3d_xcaf_tests
        xcaf_tests.cpp
    )
    target_include_directories(spark3d_xcaf_tests SYSTEM
        PRIVATE
            ${OpenCASCADE_INCLUDE_DIR}
    )
    target_link_libraries(spark3d_xcaf_tests
        PRIVATE
            spark3d_compile_options
            spark3d::kernel
            spark3d::io
            spark3d::assembly
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_xcaf_tests DISCOVERY_TIMEOUT 60)

    add_executable(spark3d_io_tests
        avi_writer_tests.cpp
        cut_thread_tests.cpp
        io_tests.cpp
    )
    target_include_directories(spark3d_io_tests PRIVATE ${PROJECT_SOURCE_DIR}/core/io/src)
    target_link_libraries(spark3d_io_tests
        PRIVATE
            spark3d_compile_options
            spark3d::kernel
            spark3d::io
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_io_tests DISCOVERY_TIMEOUT 60)

    add_executable(spark3d_file_formats_tests
        file_formats_tests.cpp
        scan_and_pdf_tests.cpp
    )
    target_link_libraries(spark3d_file_formats_tests
        PRIVATE
            spark3d_compile_options
            spark3d::kernel
            spark3d::document
            spark3d::io
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_file_formats_tests DISCOVERY_TIMEOUT 60)

    add_executable(spark3d_mesh_edit_tests
        lattice_tests.cpp
        mesh_edit_tests.cpp
        lightweight_feature_tests.cpp
        mesh_feature_tests.cpp
    )
    target_link_libraries(spark3d_mesh_edit_tests
        PRIVATE
            spark3d_compile_options
            spark3d::meshedit
            spark3d::document
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_mesh_edit_tests DISCOVERY_TIMEOUT 60)

    add_executable(spark3d_machining_tests
        machining_flat_tests.cpp
        machining_job_tests.cpp
        machining_machines_tests.cpp
        machining_mill_tests.cpp
        machining_reader_tests.cpp
        machining_replay_tests.cpp
        machining_simulation_tests.cpp
    )
    target_link_libraries(spark3d_machining_tests
        PRIVATE
            spark3d_compile_options
            spark3d::machining
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_machining_tests DISCOVERY_TIMEOUT 60)

    add_executable(spark3d_scan_tests
        exact_scan_tests.cpp
        free_surface_tests.cpp
        scan_solid_tests.cpp
        scan_tests.cpp
    )
    target_link_libraries(spark3d_scan_tests
        PRIVATE
            spark3d_compile_options
            spark3d::scan
            spark3d::meshedit
            spark3d::document
            GTest::gtest
            GTest::gtest_main
    )
    if(TARGET spark3d::io)
        target_link_libraries(spark3d_scan_tests PRIVATE spark3d::io)
        target_compile_definitions(spark3d_scan_tests PRIVATE SPARK3D_READS_STEP)
    endif()
    if(TARGET spark3d::recognition)
        target_link_libraries(spark3d_scan_tests PRIVATE spark3d::recognition)
        target_compile_definitions(spark3d_scan_tests PRIVATE SPARK3D_HAS_RECOGNITION)
    endif()
    gtest_discover_tests(spark3d_scan_tests DISCOVERY_TIMEOUT 60)

    add_executable(spark3d_connect_faces_tests
        connect_tests.cpp
    )
    target_link_libraries(spark3d_connect_faces_tests
        PRIVATE
            spark3d_compile_options
            spark3d::connect_faces
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_connect_faces_tests DISCOVERY_TIMEOUT 60)

    add_executable(spark3d_mesh_round_tests
        mesh_round_tests.cpp
    )
    target_link_libraries(spark3d_mesh_round_tests
        PRIVATE
            spark3d_compile_options
            spark3d::kernel
            spark3d::io
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_mesh_round_tests DISCOVERY_TIMEOUT 60)

    add_executable(spark3d_step_annotation_tests
        step_annotation_tests.cpp
        step_definition_tests.cpp
        step_rules_tests.cpp
        weld_file_tests.cpp
    )
    target_include_directories(spark3d_step_annotation_tests PRIVATE ${PROJECT_SOURCE_DIR}/core/io/src) # For step_text.hpp alone
    target_link_libraries(spark3d_step_annotation_tests
        PRIVATE
            spark3d_compile_options
            spark3d::document
            spark3d::io
            spark3d::mbd_step
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_step_annotation_tests DISCOVERY_TIMEOUT 60)

    add_executable(spark3d_inspection_tests
        inspection_tests.cpp
    )
    target_link_libraries(spark3d_inspection_tests
        PRIVATE
            spark3d_compile_options
            spark3d::inspection
            spark3d::io
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_inspection_tests DISCOVERY_TIMEOUT 60)

    add_executable(spark3d_v030_tests
        v030_tests.cpp
    )
    target_link_libraries(spark3d_v030_tests
        PRIVATE
            spark3d_compile_options
            spark3d::kernel
            spark3d::document
            spark3d::io
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_v030_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::io AND TARGET spark3d::recognition AND TARGET spark3d::electronics)
    add_library(spark3d_file_readers STATIC
        damaged_files/building_samples.cpp
        damaged_files/document_samples.cpp
        damaged_files/file_readers.cpp
        damaged_files/file_readers.hpp
        damaged_files/issue_samples.cpp
        damaged_files/model_samples.cpp
        damaged_files/sample_files.hpp
    )
    target_include_directories(spark3d_file_readers PUBLIC damaged_files)
    target_link_libraries(spark3d_file_readers
        PUBLIC
            spark3d_compile_options
        PRIVATE
            spark3d::kernel
            spark3d::io
            spark3d::document
            spark3d::drawing
            spark3d::mbd
            spark3d::simulation
            spark3d::electronics
            spark3d::machining
            spark3d::recognition
            spark3d::rocketry
            spark3d::aircraft
            spark3d::bim
            spark3d::bim_engines
            nlohmann_json::nlohmann_json
    )

    target_link_libraries(spark3d_file_readers PRIVATE TKernel TKMath TKBRep TKTopAlgo TKMesh)
    target_include_directories(spark3d_file_readers SYSTEM PRIVATE ${OpenCASCADE_INCLUDE_DIR})
    target_link_directories(spark3d_file_readers PRIVATE ${OpenCASCADE_LIBRARY_DIR})

    add_executable(spark3d_damaged_files_tests
        damaged_files/damage.cpp
        damaged_files/damage.hpp
        damaged_files/damaged_files_tests.cpp
    )
    target_link_libraries(spark3d_damaged_files_tests
        PRIVATE
            spark3d_file_readers
            spark3d::io
            spark3d::package
            nlohmann_json::nlohmann_json
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_damaged_files_tests DISCOVERY_TIMEOUT 60)

    # Not a test, because it can search for as long as one likes. scripts/search_damaged_files.py runs it.
    if(SPARK3D_MEMORY_CHECKS AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        add_executable(spark3d_damage_search
            damaged_files/damage_search.cpp
        )
        target_link_libraries(spark3d_damage_search PRIVATE spark3d_file_readers)
        target_link_options(spark3d_damage_search PRIVATE -fsanitize=fuzzer)
    endif()
endif()

if(TARGET spark3d::presentation)
    add_executable(spark3d_presentation_tests
        assembly_manual_tests.cpp
        presentation_tests.cpp
    )
    target_link_libraries(spark3d_presentation_tests
        PRIVATE
            spark3d_compile_options
            spark3d::kernel
            spark3d::presentation
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_presentation_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::assembly AND TARGET spark3d::presentation)
    add_executable(spark3d_v040_tests
        v040_tests.cpp
    )
    target_link_libraries(spark3d_v040_tests
        PRIVATE
            spark3d_compile_options
            spark3d::kernel
            spark3d::assembly
            spark3d::presentation
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_v040_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::sheetmetal AND TARGET spark3d::io)
    add_executable(spark3d_v050_tests
        v050_tests.cpp
    )
    target_link_libraries(spark3d_v050_tests
        PRIVATE
            spark3d_compile_options
            spark3d::kernel
            spark3d::sheetmetal
            spark3d::io
            GTest::gtest
            GTest::gtest_main
    )
    if(SPARK3D_DWG2DXF_EXECUTABLE)
        target_compile_definitions(spark3d_v050_tests PRIVATE
            SPARK3D_DWG2DXF_EXECUTABLE="${SPARK3D_DWG2DXF_EXECUTABLE}")
    endif()
    gtest_discover_tests(spark3d_v050_tests DISCOVERY_TIMEOUT 60)

    add_executable(spark3d_sheet_metal_tests
        sheet_check_tests.cpp
        sheet_metal_join_tests.cpp
        sheet_metal_shape_tests.cpp
        sheet_metal_tests.cpp
        sheet_motion_tests.cpp
    )
    target_link_libraries(spark3d_sheet_metal_tests
        PRIVATE
            spark3d_compile_options
            spark3d::kernel
            spark3d::sheetmetal
            spark3d::io
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_sheet_metal_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::assembly AND TARGET spark3d::automation AND TARGET spark3d::mcp AND TARGET spark3d::postproc)
    add_executable(spark3d_v060_tests
        v060_tests.cpp
    )
    target_link_libraries(spark3d_v060_tests
        PRIVATE
            spark3d_compile_options
            spark3d::kernel
            spark3d::document
            spark3d::assembly
            spark3d::automation
            spark3d::mcp
            spark3d::postproc
            nlohmann_json::nlohmann_json
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_v060_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::scene)
    add_executable(spark3d_model_scene_tests
        actor_cut_tests.cpp
        camera_tests.cpp
        colored_parts_tests.cpp
        exploded_weld_tests.cpp
        many_bodies_tests.cpp
        model_scene_select_tests.cpp
        model_scene_tests.cpp
        render_image_tests.cpp
        surroundings_tests.cpp
        text_shape_tests.cpp
        thread_look_tests.cpp
        bead_look_tests.cpp
    )
    target_link_libraries(spark3d_model_scene_tests
        PRIVATE
            spark3d_compile_options
            spark3d::kernel
            spark3d::document
            spark3d::scene
            TKernel
            TKMesh
            GTest::gtest
            GTest::gtest_main
    )
    target_include_directories(spark3d_model_scene_tests PRIVATE ${PROJECT_SOURCE_DIR}/viewport/src)
    target_include_directories(spark3d_model_scene_tests SYSTEM PRIVATE ${OpenCASCADE_INCLUDE_DIR})
    target_link_directories(spark3d_model_scene_tests PRIVATE ${OpenCASCADE_LIBRARY_DIR})
    gtest_discover_tests(spark3d_model_scene_tests DISCOVERY_TIMEOUT 60)
endif()

# Needs VTK's Qt Quick module, which not every VTK build has.
if(TARGET spark3d::ui_tablet AND TARGET VTK::GUISupportQtQuick)
    find_package(Qt6 COMPONENTS Test REQUIRED)
    add_executable(spark3d_tablet_viewport_tests
        tablet_viewport_tests.cpp
    )
    target_link_libraries(spark3d_tablet_viewport_tests
        PRIVATE
            spark3d_compile_options
            spark3d::ui_tablet
            spark3d::document
            Qt6::Test
            GTest::gtest
    )
    # These tests send input to a window, so another test's window must not cover it.
    gtest_discover_tests(spark3d_tablet_viewport_tests DISCOVERY_TIMEOUT 60
        PROPERTIES RESOURCE_LOCK display ${_spark3d_qml_test_properties}
    )
endif()

if(TARGET spark3d::ui_phone)
    find_package(Qt6 COMPONENTS Test REQUIRED)
    add_executable(spark3d_phone_tests
        phone_tests.cpp
        surface_turn_tests.cpp
        text_input_pause_tests.cpp
    )
    target_link_libraries(spark3d_phone_tests
        PRIVATE
            spark3d_compile_options
            spark3d::ui_phone
            spark3d::document
            spark3d::io
            Qt6::Test
            GTest::gtest
    )
    target_include_directories(spark3d_phone_tests PRIVATE ${PROJECT_SOURCE_DIR}/ui/tablet/src)
    gtest_discover_tests(spark3d_phone_tests DISCOVERY_TIMEOUT 60
        PROPERTIES RESOURCE_LOCK display ${_spark3d_qml_test_properties}
    )
endif()

if(TARGET spark3d::ui_registry AND TARGET spark3d::viewport)
    add_executable(spark3d_ui_registry_tests
        command_matching_tests.cpp
        ribbon_presets_tests.cpp
        ui_registry_tests.cpp
    )
    target_link_libraries(spark3d_ui_registry_tests
        PRIVATE
            spark3d_compile_options
            spark3d::ui_registry
            spark3d::viewport
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_ui_registry_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::ui_tablet AND TARGET spark3d::mcp AND TARGET spark3d::bim_engines)
    find_package(Qt6 COMPONENTS Test REQUIRED)
    add_executable(spark3d_tablet_controls_tests
        tablet_controls_tests.cpp
    )
    target_link_libraries(spark3d_tablet_controls_tests
        PRIVATE
            spark3d_compile_options
            spark3d::bim
            spark3d::mcp
            spark3d::ui_desktop
            spark3d::ui_tablet
            spark3d::ui_icons
            spark3d::document
            Qt6::Test
            GTest::gtest
    )
    target_include_directories(spark3d_tablet_controls_tests PRIVATE ${SPARK3D_SOURCE_DIR}/ui/desktop/src) # For the canvas of drawings
    gtest_discover_tests(spark3d_tablet_controls_tests DISCOVERY_TIMEOUT 60
        PROPERTIES ${_spark3d_qml_test_properties}
    )

    add_executable(spark3d_tablet_commands_tests
        tablet_commands_tests.cpp
    )
    target_link_libraries(spark3d_tablet_commands_tests
        PRIVATE
            spark3d_compile_options
            spark3d::ui_tablet
            spark3d::ui_icons
            spark3d::document
            GTest::gtest
            GTest::gtest_main
    )
    target_include_directories(spark3d_tablet_commands_tests PRIVATE ${SPARK3D_SOURCE_DIR}/ui/tablet/src)
    gtest_discover_tests(spark3d_tablet_commands_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::ui_help AND TARGET spark3d::ui_tablet)
    find_package(Qt6 COMPONENTS Test REQUIRED)
    add_executable(spark3d_help_tests
        help_tests.cpp
    )
    set_target_properties(spark3d_help_tests PROPERTIES AUTOMOC ON)
    target_link_libraries(spark3d_help_tests
        PRIVATE
            spark3d_compile_options
            spark3d::ui_desktop
            spark3d::ui_help
            spark3d::ui_icons
            spark3d::ui_tablet
            spark3d::document
            Qt6::Test
            GTest::gtest
    )
    target_compile_definitions(spark3d_help_tests PRIVATE
        SPARK3D_SOURCE_DIR="${SPARK3D_SOURCE_DIR}"
        $<$<BOOL:${VCPKG_TARGET_TRIPLET}>:SPARK3D_USES_VCPKG>
    )
    gtest_discover_tests(spark3d_help_tests DISCOVERY_TIMEOUT 60
        PROPERTIES ${_spark3d_qml_test_properties}
    )
    add_test(NAME AboutData.ReadsThePackagesOfVcpkg
        COMMAND "${CMAKE_COMMAND}" -DSOURCE=${SPARK3D_SOURCE_DIR} -DWORK=${CMAKE_CURRENT_BINARY_DIR}/about_data
            -P "${CMAKE_CURRENT_SOURCE_DIR}/about_data_test.cmake"
    )
endif()

if(TARGET spark3d::ui_help AND NOT SPARK3D_MOBILE)
    add_executable(spark3d_startup_screen_tests
        startup_screen_tests.cpp
    )
    target_link_libraries(spark3d_startup_screen_tests
        PRIVATE
            spark3d_compile_options
            spark3d::ui_help
            GTest::gtest
    )
    gtest_discover_tests(spark3d_startup_screen_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::ui_icons)
    add_executable(spark3d_icon_tests
        icon_tests.cpp
    )
    target_link_libraries(spark3d_icon_tests
        PRIVATE
            spark3d_compile_options
            spark3d::ui_icons
            spark3d::ui_registry
            GTest::gtest
    )
    gtest_discover_tests(spark3d_icon_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::ui_desktop)
    add_executable(spark3d_spacemouse_tests
        spacemouse_tests.cpp
    )
    target_link_libraries(spark3d_spacemouse_tests
        PRIVATE
            spark3d_compile_options
            spark3d::ui_desktop
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_spacemouse_tests DISCOVERY_TIMEOUT 60)

    if(TARGET spark3d::motors)
        add_executable(spark3d_motor_lookup_tests motor_lookup_tests.cpp motor_site.hpp)
        target_link_libraries(spark3d_motor_lookup_tests PRIVATE spark3d_compile_options spark3d::motors GTest::gtest)
        gtest_discover_tests(spark3d_motor_lookup_tests DISCOVERY_TIMEOUT 60)
    endif()

    find_package(Qt6 COMPONENTS Network Test REQUIRED)
    add_executable(spark3d_desktop_workspace_tests
        desktop_annotation_rules_tests.cpp
        desktop_annotation_tests.cpp
        desktop_drawing_cut_tests.cpp
        desktop_drawing_view_kinds_tests.cpp
        desktop_drawing_sizes_tests.cpp
        desktop_drawing_styles_tests.cpp
        desktop_drawing_tests.cpp
        desktop_drawing_tools_tests.cpp
        desktop_configuration_tests.cpp
        desktop_rules_tests.cpp
        desktop_properties_tests.cpp
        $<$<TARGET_EXISTS:spark3d::io>:desktop_animation_tests.cpp>
        $<$<TARGET_EXISTS:spark3d::scripting>:desktop_script_tests.cpp>
        $<$<AND:$<TARGET_EXISTS:spark3d::scripting>,$<TARGET_EXISTS:spark3d::plugins>,$<TARGET_EXISTS:spark3d::trade>>:desktop_plugin_tests.cpp>
        $<$<AND:$<TARGET_EXISTS:spark3d::scripting>,$<TARGET_EXISTS:spark3d::plugins>>:desktop_addon_tests.cpp>
        $<$<AND:$<TARGET_EXISTS:spark3d::scripting>,$<TARGET_EXISTS:spark3d::mcp>>:desktop_assistant_tests.cpp>
        $<$<AND:$<TARGET_EXISTS:spark3d::scripting>,$<TARGET_EXISTS:spark3d::mcp>,$<TARGET_EXISTS:spark3d::ai>,$<TARGET_EXISTS:spark3d::cloud>>:desktop_chat_tests.cpp>
        $<$<AND:$<TARGET_EXISTS:spark3d::voice>,$<TARGET_EXISTS:spark3d::automation>,$<TARGET_EXISTS:spark3d::sketch>>:desktop_voice_tests.cpp>
        desktop_browser_tests.cpp
        desktop_component_tests.cpp
        desktop_bom_tests.cpp
        desktop_part_tools_tests.cpp
        desktop_derive_tests.cpp
        desktop_file_contents_tests.cpp
        choice_search_tests.cpp
        finger_lists_tests.cpp
        desktop_picked_files_tests.cpp
        desktop_in_place_tests.cpp
        desktop_saved_feature_tests.cpp
        desktop_presentation_tests.cpp
        desktop_drawing_files_tests.cpp
        desktop_file_endings_tests.cpp
        desktop_documents_tests.cpp
        desktop_visibility_tests.cpp
        desktop_feature_tests.cpp
        desktop_part_command_tests.cpp
        desktop_print_feature_tests.cpp
        desktop_weld_tests.cpp
        desktop_frame_tests.cpp
        desktop_calculator_tests.cpp
        desktop_generator_tests.cpp
        desktop_render_tests.cpp
        desktop_interface_tests.cpp
        desktop_lightweight_tests.cpp
        desktop_material_tests.cpp
        desktop_mesh_tests.cpp
        desktop_scan_tests.cpp
        desktop_sheet_metal_tests.cpp
        desktop_spacemouse_tests.cpp
        desktop_surface_tests.cpp
        desktop_library_tests.cpp
        desktop_content_center_tests.cpp
        desktop_mold_tests.cpp
        desktop_smart_edit_tests.cpp
        desktop_fitting_tests.cpp
        desktop_fastener_places_tests.cpp
        $<$<TARGET_EXISTS:spark3d::bim_engines>:desktop_building_tests.cpp>
        $<$<TARGET_EXISTS:spark3d::bim_engines>:desktop_building_start_tests.cpp>
        $<$<TARGET_EXISTS:spark3d::bim_engines>:desktop_building_view_tests.cpp>
        $<$<TARGET_EXISTS:spark3d::bim_engines>:desktop_building_shapes_tests.cpp>
        $<$<TARGET_EXISTS:spark3d::bim_engines>:desktop_building_types_tests.cpp>
        $<$<TARGET_EXISTS:spark3d::bim_engines>:desktop_building_drawing_tests.cpp>
        $<$<TARGET_EXISTS:spark3d::bim_engines>:desktop_building_coordination_tests.cpp>
        $<$<TARGET_EXISTS:spark3d::bim_engines>:desktop_building_render_tests.cpp>
        $<$<TARGET_EXISTS:spark3d::bim_engines>:desktop_building_energy_tests.cpp>
        $<$<TARGET_EXISTS:spark3d::bim_engines>:desktop_building_site_tests.cpp>
        $<$<TARGET_EXISTS:spark3d::bim_engines>:desktop_building_service_tests.cpp>
        $<$<TARGET_EXISTS:spark3d::bim_engines>:desktop_building_structure_tests.cpp>
        desktop_machining_tests.cpp
        $<$<AND:$<TARGET_EXISTS:spark3d::motion>,$<TARGET_EXISTS:spark3d::io>>:desktop_motion_tests.cpp>
        desktop_press_pull_tests.cpp
        desktop_rocket_tests.cpp
        desktop_view_cube_tests.cpp
        desktop_files_tests.cpp
        desktop_electronics_tests.cpp
        desktop_kicad_tests.cpp
        desktop_recovery_tests.cpp
        desktop_units_tests.cpp
        desktop_workspace_tests.cpp
        page_pdf_tests.cpp
        picked_file_tests.cpp
        touch_dialogs_tests.cpp
        viewport_select_tests.cpp
    )
    target_compile_definitions(spark3d_desktop_workspace_tests PRIVATE
        $<$<TARGET_EXISTS:spark3d::bim_engines>:SPARK3D_HAS_BUILDINGS=1>
        SPARK3D_ROCKET_DATA="${PROJECT_SOURCE_DIR}/ui/desktop/data"
        $<$<TARGET_EXISTS:spark3d::rocket_flight>:SPARK3D_HAS_ROCKET_FLIGHT=1>)
    target_link_libraries(spark3d_desktop_workspace_tests
        PRIVATE
            spark3d_compile_options
            $<TARGET_NAME_IF_EXISTS:spark3d::bim>
            spark3d::machining
            $<TARGET_NAME_IF_EXISTS:spark3d::motion>
            spark3d::rocketry
            $<TARGET_NAME_IF_EXISTS:spark3d::rocket_flight>
            spark3d::ui_desktop
            spark3d::document
            $<TARGET_NAME_IF_EXISTS:spark3d::mcp>
            $<TARGET_NAME_IF_EXISTS:spark3d::mcp_bridge>
            $<TARGET_NAME_IF_EXISTS:spark3d::voice>
            $<TARGET_NAME_IF_EXISTS:spark3d::plugins>
            $<TARGET_NAME_IF_EXISTS:spark3d::bim_engines>
            $<TARGET_NAME_IF_EXISTS:spark3d::trade>
            $<TARGET_NAME_IF_EXISTS:spark3d::ai>
            $<TARGET_NAME_IF_EXISTS:spark3d::cloud>
            GTest::gtest
            Qt6::Network
            Qt6::Test
    )
    # For the canvases of sketches and drawings, and the file helpers, which the desktop library
    # keeps to itself.
    target_include_directories(spark3d_desktop_workspace_tests PRIVATE ${SPARK3D_SOURCE_DIR}/ui/desktop/src)
    if(TARGET spark3d::sketch)
        target_sources(spark3d_desktop_workspace_tests PRIVATE desktop_command_tests.cpp desktop_keys_tests.cpp desktop_panel_place_tests.cpp desktop_part_parameter_tests.cpp desktop_presets_tests.cpp desktop_quick_tests.cpp desktop_select_tests.cpp desktop_sketch_datum_tests.cpp desktop_sketch_repair_tests.cpp desktop_sketch_tests.cpp desktop_stale_tests.cpp)
    endif()
    if(TARGET spark3d::presentation AND TARGET spark3d::io)
        target_link_libraries(spark3d_desktop_workspace_tests PRIVATE spark3d::io)
        target_compile_definitions(spark3d_desktop_workspace_tests PRIVATE SPARK3D_HAS_KICAD_DEVICE=1)
    endif()
    if(TARGET spark3d::pdm)
        target_sources(spark3d_desktop_workspace_tests PRIVATE desktop_pdm_changes_tests.cpp desktop_pdm_find_tests.cpp desktop_guide_preview_tests.cpp desktop_pdm_instructions_tests.cpp desktop_pdm_items_tests.cpp desktop_pdm_mail_tests.cpp desktop_pdm_names_tests.cpp desktop_pdm_production_tests.cpp desktop_pdm_reviews_tests.cpp desktop_pdm_rules_tests.cpp desktop_pdm_structure_tests.cpp desktop_pdm_tests.cpp desktop_pdm_users_tests.cpp
                $<$<AND:$<TARGET_EXISTS:spark3d::scripting>,$<TARGET_EXISTS:spark3d::mcp>>:desktop_pdm_assistant_tests.cpp>
            $<$<TARGET_EXISTS:spark3d::bim_engines>:desktop_building_team_tests.cpp>)
        target_link_libraries(spark3d_desktop_workspace_tests PRIVATE spark3d::pdm OpenSSL::Crypto)
        target_include_directories(spark3d_desktop_workspace_tests PRIVATE ${SPARK3D_SOURCE_DIR}/services/pdm/src)
        add_dependencies(spark3d_desktop_workspace_tests spark3d_pdm_server)
        target_compile_definitions(spark3d_desktop_workspace_tests PRIVATE
            SPARK3D_INSTRUCTION_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data/instruction"
            SPARK3D_PDM_SERVER_PROGRAM="$<TARGET_FILE:spark3d_pdm_server>")
    endif()

    set(_desktop_environment)
    if(TARGET spark3d::aircraft_flight AND TARGET spark3d::io)
        target_sources(spark3d_desktop_workspace_tests PRIVATE desktop_aircraft_tests.cpp)
        target_compile_definitions(spark3d_desktop_workspace_tests PRIVATE SPARK3D_HAS_AIRCRAFT=1)
        target_link_libraries(spark3d_desktop_workspace_tests PRIVATE spark3d::aircraft_flight)
        target_compile_definitions(spark3d_desktop_workspace_tests
            PRIVATE SPARK3D_DESIGNS_FOLDER="${SPARK3D_SOURCE_DIR}/designs")
        if(TARGET spark3d_aerodynamics_program)
            add_dependencies(spark3d_desktop_workspace_tests spark3d_aerodynamics_program)
            target_compile_definitions(spark3d_desktop_workspace_tests
                PRIVATE SPARK3D_AERODYNAMICS_PROGRAM="$<TARGET_FILE:spark3d_aerodynamics_program>")
        endif()
    endif()
    if(TARGET spark3d::simulation_run)
        target_sources(spark3d_desktop_workspace_tests PRIVATE desktop_simulation_tests.cpp)
        target_link_libraries(spark3d_desktop_workspace_tests PRIVATE spark3d::simulation_run)
        target_compile_definitions(spark3d_desktop_workspace_tests PRIVATE SPARK3D_HAS_SIMULATION=1)
        # Lets the tests find a ccx that scripts/setup_tools.ps1 installed.
        set(_desktop_environment ENVIRONMENT "SPARK3D_TOOLCHAINS_DIR=${SPARK3D_SOURCE_DIR}/toolchains")
    endif()
    # Stands in for cadmpeg, so that the tests need no files of other programs.
    add_executable(spark3d_test_cadmpeg test_cadmpeg.cpp)
    target_link_libraries(spark3d_test_cadmpeg PRIVATE spark3d_compile_options)
    target_compile_features(spark3d_test_cadmpeg PRIVATE cxx_std_20)
    add_dependencies(spark3d_desktop_workspace_tests spark3d_test_cadmpeg)
    target_link_libraries(spark3d_desktop_workspace_tests PRIVATE nlohmann_json::nlohmann_json)
    target_compile_definitions(spark3d_desktop_workspace_tests PRIVATE SPARK3D_TEST_CADMPEG="$<TARGET_FILE:spark3d_test_cadmpeg>")
    if(TARGET spark3d_dwg_program)
        add_dependencies(spark3d_desktop_workspace_tests spark3d_dwg_program)
        target_compile_definitions(spark3d_desktop_workspace_tests PRIVATE SPARK3D_DWG_PROGRAM="$<TARGET_FILE:spark3d_dwg_program>")
    endif()
    if(TARGET spark3d_circuit_program)
        add_dependencies(spark3d_desktop_workspace_tests spark3d_circuit_program)
        target_compile_definitions(spark3d_desktop_workspace_tests
            PRIVATE SPARK3D_CIRCUIT_PROGRAM="$<TARGET_FILE:spark3d_circuit_program>")
        if(TARGET spark3d_esp32_library)
            target_compile_definitions(spark3d_desktop_workspace_tests PRIVATE SPARK3D_ESP32_SIMULATION=1)
        endif()
    endif()
    # ctest has no time limit of its own here, and a dialog that waits for an answer never ends.
    gtest_discover_tests(spark3d_desktop_workspace_tests DISCOVERY_TIMEOUT 60
        PROPERTIES TIMEOUT 900 ${_desktop_environment})
endif()

if(TARGET spark3d::ui_widgets)
    add_executable(spark3d_app_image_tests app_image_tests.cpp)
    target_link_libraries(spark3d_app_image_tests PRIVATE spark3d_compile_options spark3d::ui_widgets GTest::gtest_main)
    gtest_discover_tests(spark3d_app_image_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::vault_app AND TARGET spark3d::pdm AND TARGET spark3d::io)
    find_package(Qt6 COMPONENTS Test REQUIRED)
    add_executable(spark3d_vault_app_tests vault_app_tests.cpp)
    target_link_libraries(spark3d_vault_app_tests
        PRIVATE
            spark3d_compile_options
            spark3d::vault_app
            spark3d::ui_help
            spark3d::pdm
            spark3d::io
            GTest::gtest
            Qt6::Test
    )
    gtest_discover_tests(spark3d_vault_app_tests DISCOVERY_TIMEOUT 60 PROPERTIES TIMEOUT 300)
endif()

if(TARGET spark3d::vault_touch AND TARGET spark3d::pdm)
    find_package(Qt6 COMPONENTS Test REQUIRED)
    add_executable(spark3d_vault_touch_tests vault_touch_tests.cpp)
    target_link_libraries(spark3d_vault_touch_tests
        PRIVATE
            spark3d_compile_options
            spark3d::vault_touch
            spark3d::document
            spark3d::pdm
            GTest::gtest
            Qt6::Test
    )
    gtest_discover_tests(spark3d_vault_touch_tests DISCOVERY_TIMEOUT 60 PROPERTIES TIMEOUT 300)
endif()

if(TARGET spark3d::ui_tablet)
    add_executable(spark3d_tablet_workspace_tests
        tablet_workspace_tests.cpp
    )
    target_link_libraries(spark3d_tablet_workspace_tests
        PRIVATE
            spark3d_compile_options
            spark3d::ui_tablet
            spark3d::document
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_tablet_workspace_tests DISCOVERY_TIMEOUT 60
        PROPERTIES ${_spark3d_qml_test_properties}
    )
endif()

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME MakeInstallerTest
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/make_installer_tests.py"
    )
    add_test(NAME ReleaseFilesTest
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/release_files_tests.py"
    )
    add_test(NAME SignReleaseTest
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/sign_release_tests.py"
    )
    add_test(NAME CalculixPackageTest
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/calculix_package_tests.py"
    )
    add_test(NAME KicadLibrariesSetupTest
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/kicad_libraries_setup_tests.py"
    )
    add_test(NAME PersonalInfoCheckTest
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/personal_info_tests.py"
    )
    add_test(NAME BoundaryCheckTest
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/boundary_tests.py"
    )
    add_test(NAME AndroidBackupTest
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/android_backup_tests.py"
    )
endif()

if(TARGET spark3d::meshing)
    add_executable(spark3d_meshing_tests
        meshing_tests.cpp
    )
    target_link_libraries(spark3d_meshing_tests
        PRIVATE
            spark3d_compile_options
            spark3d::kernel
            spark3d::meshing
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_meshing_tests DISCOVERY_TIMEOUT 60)
endif()

add_executable(spark3d_study_tests
    printing_tests.cpp
    study_tests.cpp
)
target_link_libraries(spark3d_study_tests
    PRIVATE
        spark3d_compile_options
        spark3d::simulation
        GTest::gtest
        GTest::gtest_main
)
gtest_discover_tests(spark3d_study_tests DISCOVERY_TIMEOUT 60)

if(TARGET spark3d::simulation_run)
    add_executable(spark3d_simulation_tests
        flow_tests.cpp
        cooling_tests.cpp
        fatigue_tests.cpp
        impact_tests.cpp
        optimize_shape_tests.cpp
        simulation_tests.cpp
        weld_strength_tests.cpp
        weld_test_shapes.hpp
    )
    target_include_directories(spark3d_simulation_tests PRIVATE ${SPARK3D_SOURCE_DIR}/core/simulation/src) # For the air solver alone
    target_link_libraries(spark3d_simulation_tests
        PRIVATE
            spark3d_compile_options
            spark3d::simulation_run
            spark3d::rocket_shapes
            GTest::gtest
            GTest::gtest_main
    )
    # Lets the tests find the solvers that scripts/setup_tools.ps1 installed.
    gtest_discover_tests(spark3d_simulation_tests DISCOVERY_TIMEOUT 60
        PROPERTIES ENVIRONMENT "SPARK3D_TOOLCHAINS_DIR=${SPARK3D_SOURCE_DIR}/toolchains"
    )
endif()

if(TARGET spark3d::meshing AND TARGET spark3d::solvers AND TARGET spark3d::postproc)
    add_executable(spark3d_cae_tests
        cae_tests.cpp
    )
    target_link_libraries(spark3d_cae_tests
        PRIVATE
            spark3d_compile_options
            spark3d::kernel
            spark3d::meshing
            spark3d::solvers
            spark3d::postproc
            GTest::gtest
            GTest::gtest_main
    )
    # Lets the tests find the solvers that scripts/setup_tools.ps1 installed.
    gtest_discover_tests(spark3d_cae_tests DISCOVERY_TIMEOUT 60
        PROPERTIES ENVIRONMENT "SPARK3D_TOOLCHAINS_DIR=${SPARK3D_SOURCE_DIR}/toolchains"
    )
endif()

if(TARGET spark3d::scripting)
    add_executable(spark3d_scripting_tests
        model_api_tests.cpp
        model_requests_tests.cpp
        scripting_tests.cpp
    )
    target_link_libraries(spark3d_scripting_tests
        PRIVATE
            spark3d_compile_options
            spark3d::automation
            spark3d::document
            spark3d::scripting
            spark3d::sketch
            nlohmann_json::nlohmann_json
            Qt6::Core
            GTest::gtest
    )
    gtest_discover_tests(spark3d_scripting_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::voice)
    add_executable(spark3d_voice_tests
        voice_tests.cpp
    )
    target_link_libraries(spark3d_voice_tests
        PRIVATE
            spark3d_compile_options
            spark3d::voice
            nlohmann_json::nlohmann_json
            GTest::gtest
            GTest::gtest_main
    )
    gtest_discover_tests(spark3d_voice_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::plugins)
    if(TARGET spark3d_desktop_workspace_tests)
        # Add-ons that the tests start: one for them, and the samples of the add-on kit, so that these always fit the program.
        add_executable(spark3d_example_addon addon_example.cpp)
        add_executable(spark3d_body_table ${PROJECT_SOURCE_DIR}/addon-kit/samples/body-table/body_table.cpp)
        foreach(addon IN ITEMS spark3d_example_addon spark3d_body_table)
            target_include_directories(${addon} PRIVATE ${PROJECT_SOURCE_DIR}/addon-kit/cpp/include)
            target_link_libraries(${addon} PRIVATE spark3d_compile_options)
            target_compile_features(${addon} PRIVATE cxx_std_20)
        endforeach()
        # Only for the file that needs them, so that the others are not compiled again.
        set_property(SOURCE desktop_addon_tests.cpp APPEND PROPERTY COMPILE_DEFINITIONS
            "SPARK3D_EXAMPLE_ADDON=\"$<TARGET_FILE:spark3d_example_addon>\""
            "SPARK3D_SAMPLE_ADDON=\"$<TARGET_FILE:spark3d_body_table>\""
            "SPARK3D_ADDON_KIT=\"${PROJECT_SOURCE_DIR}/addon-kit\"")
        add_dependencies(spark3d_desktop_workspace_tests spark3d_example_addon spark3d_body_table)
    endif()
    add_executable(spark3d_plugin_tests
        addon_tests.cpp
        plugin_tests.cpp
    )
    target_link_libraries(spark3d_plugin_tests
        PRIVATE
            spark3d_compile_options
            spark3d::package
            spark3d::plugins
            GTest::gtest
            GTest::gtest_main
    )
    target_include_directories(spark3d_plugin_tests PRIVATE ${PROJECT_SOURCE_DIR}/addon-kit/cpp/include)
    gtest_discover_tests(spark3d_plugin_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::mcp AND TARGET spark3d::voice)
    add_executable(spark3d_services_tests
        services_tests.cpp
    )
    target_link_libraries(spark3d_services_tests
        PRIVATE
            spark3d_compile_options
            spark3d::document
            spark3d::mcp
            spark3d::mcp_bridge
            spark3d::voice
            nlohmann_json::nlohmann_json
            GTest::gtest
            GTest::gtest_main
    )
    target_compile_definitions(spark3d_services_tests PRIVATE SPARK3D_VERSION="${PROJECT_VERSION}")
    if(TARGET spark3d::ai)
        target_compile_definitions(spark3d_services_tests PRIVATE SPARK3D_HAS_AI=1)
        target_sources(spark3d_services_tests PRIVATE chat_client_tests.cpp chat_tests.cpp)
        target_link_libraries(spark3d_services_tests PRIVATE spark3d::ai)
    endif()
    if(TARGET spark3d::cloud)
        target_compile_definitions(spark3d_services_tests PRIVATE SPARK3D_HAS_CLOUD=1)
        target_link_libraries(spark3d_services_tests PRIVATE spark3d::cloud)
        target_include_directories(spark3d_services_tests PRIVATE "${SPARK3D_SOURCE_DIR}/services/cloud/src")
    endif()
    gtest_discover_tests(spark3d_services_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::pdm)
    find_package(Qt6 COMPONENTS Test REQUIRED)
    add_executable(spark3d_pdm_tests pdm_branches_tests.cpp pdm_mail_tests.cpp pdm_orders_tests.cpp pdm_storage_tests.cpp pdm_structure_tests.cpp pdm_tests.cpp)
    target_link_libraries(spark3d_pdm_tests
        PRIVATE
            spark3d_compile_options
            spark3d::pdm
            spark3d::document
            GTest::gtest
            Qt6::Test
            OpenSSL::Crypto
    )
    target_include_directories(spark3d_pdm_tests PRIVATE ${SPARK3D_SOURCE_DIR}/services/pdm/src) # The tests let time pass.
    add_dependencies(spark3d_pdm_tests spark3d_pdm_server)
    target_compile_definitions(spark3d_pdm_tests PRIVATE SPARK3D_PDM_SERVER="$<TARGET_FILE:spark3d_pdm_server>")
    if(Python3_Interpreter_FOUND)
        target_compile_definitions(spark3d_pdm_tests PRIVATE SPARK3D_PYTHON="${Python3_EXECUTABLE}" SPARK3D_VAULT_KIT="${PROJECT_SOURCE_DIR}/addon-kit/vault")
    endif()
    gtest_discover_tests(spark3d_pdm_tests DISCOVERY_TIMEOUT 60)

    add_executable(spark3d_drive_vault_tests drive_vault_tests.cpp google_stand_in.hpp pdm_find_tests.cpp pdm_instructions_tests.cpp pdm_names_tests.cpp pdm_production_tests.cpp pdm_items_tests.cpp pdm_reviews_tests.cpp pdm_rights_tests.cpp shared_vault.hpp)
    target_link_libraries(spark3d_drive_vault_tests PRIVATE spark3d_compile_options spark3d::pdm GTest::gtest)
    target_compile_definitions(spark3d_drive_vault_tests PRIVATE SPARK3D_INSTRUCTION_DATA="${CMAKE_CURRENT_SOURCE_DIR}/data/instruction")
    gtest_discover_tests(spark3d_drive_vault_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::pdm AND TARGET spark3d::ui_vault AND TARGET spark3d::ui_tablet)
    find_package(Qt6 COMPONENTS Test REQUIRED)
    add_executable(spark3d_vault_viewer_tests vault_viewer_tests.cpp)
    target_link_libraries(spark3d_vault_viewer_tests
        PRIVATE
            spark3d_compile_options
            spark3d::pdm
            spark3d::ui_vault
            spark3d::ui_tablet
            spark3d::document
            GTest::gtest
            Qt6::Test
    )
    gtest_discover_tests(spark3d_vault_viewer_tests DISCOVERY_TIMEOUT 60
        PROPERTIES ${_spark3d_qml_test_properties}
    )
endif()

if(TARGET spark3d::updates)
    if(TARGET spark3d_desktop_workspace_tests)
        target_sources(spark3d_desktop_workspace_tests PRIVATE desktop_update_tests.cpp fake_github.hpp)
        target_link_libraries(spark3d_desktop_workspace_tests PRIVATE OpenSSL::Crypto)
    endif()
    add_executable(spark3d_update_tests update_tests.cpp update_copy_tests.cpp fake_github.hpp)
    target_link_libraries(spark3d_update_tests PRIVATE spark3d_compile_options spark3d::updates OpenSSL::Crypto GTest::gtest_main)
    gtest_discover_tests(spark3d_update_tests DISCOVERY_TIMEOUT 60)
endif()

if(TARGET spark3d::bim)
    add_subdirectory(bim)
endif()

# Results that the program calculated before. README.md says how to renew them.
add_executable(spark3d_reference_tests
    reference_results/calculator_results_tests.cpp
    reference_results/drawing_results_tests.cpp
    reference_results/flight_results_tests.cpp
    reference_results/reference_results.cpp
    reference_results/reference_results.hpp
    reference_results/rocket_results_tests.cpp
    reference_results/sheet_metal_results_tests.cpp
)
target_link_libraries(spark3d_reference_tests
    PRIVATE
        spark3d_compile_options
        spark3d::aircraft
        spark3d::calculators
        spark3d::drawing
        spark3d::rocketry
        spark3d::sheetmetal
        nlohmann_json::nlohmann_json
        GTest::gtest
        GTest::gtest_main
)
target_compile_definitions(spark3d_reference_tests
    PRIVATE SPARK3D_REFERENCE_FOLDER="${CMAKE_CURRENT_SOURCE_DIR}/reference_results/values")
if(TARGET spark3d::aircraft_flight AND TARGET spark3d::rocket_flight)
    target_link_libraries(spark3d_reference_tests PRIVATE spark3d::aircraft_flight spark3d::rocket_flight)
    target_compile_definitions(spark3d_reference_tests PRIVATE SPARK3D_REFERENCE_FLIGHTS)
endif()
if(TARGET spark3d::simulation_run)
    target_sources(spark3d_reference_tests PRIVATE reference_results/study_results_tests.cpp)
    target_link_libraries(spark3d_reference_tests PRIVATE spark3d::simulation_run)
endif()
gtest_discover_tests(spark3d_reference_tests DISCOVERY_TIMEOUT 60
    PROPERTIES ENVIRONMENT "SPARK3D_TOOLCHAINS_DIR=${SPARK3D_SOURCE_DIR}/toolchains"
)
