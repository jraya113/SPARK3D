find_package(nlohmann_json CONFIG REQUIRED)
find_path(EXPRTK_INCLUDE_DIR exprtk.hpp REQUIRED)

set(SPARK3D_OCAF_LIBS
    TKernel
    TKMath
    TKBRep
    TKCAF
    TKLCAF
    TKCDF
)

add_library(spark3d_document STATIC
    src/animation.cpp
    src/animation_json.hpp
    src/assembly_model.cpp
    src/joint_origin.cpp
    src/constraint_items.cpp
    src/base64.cpp
    src/base64.hpp
    src/bill_of_materials.cpp
    src/rebuild_checkpoints.cpp
    src/related_parts.cpp
    src/body_materials.cpp
    src/sheet_metal_style.cpp
    src/body_to_part.cpp
    src/linked_parts.cpp
    src/adaptive_parts.cpp
    src/mechanism.cpp
    src/part_drafts.cpp
    src/part_parameter.cpp
    src/part_parameters.cpp
    src/imates.cpp
    src/saved_feature.cpp
    src/browser_notes.cpp
    src/bom_settings.cpp
    src/bom_totals.cpp
    src/copy_names.cpp
    src/representations.cpp
    src/point_clouds.cpp
    src/scan_regions.cpp
    src/shape_signatures.cpp
    src/shape_signatures.hpp
    src/schema_migrations.cpp
    src/schema_migrations.hpp
    src/scan_cover.cpp
    src/scan_solid.cpp
    src/free_surfaces.cpp
    src/simplify.cpp
    src/clearance_settings.cpp
    src/component.cpp
    src/noted_threads.cpp
    src/component_copy.cpp
    src/curve_equation.cpp
    src/custom_parts.cpp
    src/document_changes.cpp
    src/document_file.cpp
    src/document_text.cpp
    src/document_text.hpp
    src/linked_copies.cpp
    src/linked_copies.hpp
    src/configuration_table.cpp
    src/design_rules.cpp
    src/document_session.cpp
    src/fastener_stack.cpp
    src/feature_operations.cpp
    src/body_features.cpp
    src/component_features.cpp
    src/constraint_features.cpp
    src/extrude_features.cpp
    src/hole_features.cpp
    src/patch_features.cpp
    src/pattern_features.cpp
    src/profile_features.cpp
    src/file_bytes.cpp
    src/file_contents.cpp
    src/file_bytes.hpp
    src/feature_params.cpp
    src/finishes.cpp
    src/decals.cpp
    src/edge_rounds.cpp
    src/part_commands.cpp
    src/bar_cuts.cpp
    src/cut_list.cpp
    src/other_bars.cpp
    src/datums.cpp
    src/form_from_mesh.cpp
    src/frame_features.cpp
    src/generated_features.cpp
    src/hole_place.cpp
    src/imported_body.cpp
    src/length_formula.cpp
    src/length_formula.hpp
    src/length_tokens.cpp
    src/length_tokens.hpp
    src/length_unit.cpp
    src/linked_file.cpp
    src/wire_list.cpp
    src/lightweight_features.cpp
    src/mating_bodies.cpp
    src/mesh_operations.cpp
    src/mold_features.cpp
    src/plastic_features.cpp
    src/print_features.cpp
    src/print_feature_params.cpp
    src/molded_features.cpp
    src/layup.cpp
    src/face_edits.cpp
    src/press_pull.cpp
    src/fastener_fill.cpp
    src/glue_joints.cpp
    src/weld_features.cpp
    src/weld_features.hpp
    src/welds.cpp
    src/goal_seek.cpp
    src/model_checks.cpp
    src/part_cost.cpp
    src/version_compare.cpp
    src/part_from_views.cpp
    src/space_sketch.cpp
    src/space_sketch_features.cpp
    src/part_fit.cpp
    src/plastic_rule.cpp
    src/rocket_features.cpp
    src/rocket_outside.cpp
    src/rocket_solids.cpp
    src/route_features.cpp
    src/sheet_metal_body.cpp
    src/sheet_metal_features.cpp
    src/shown_bodies.cpp
    src/stored_bodies.cpp
    src/thread_holes.cpp
    src/surface_operations.cpp
    src/work_features.cpp
    src/sketch_data.cpp
    src/sketch_sizes.cpp
    src/openrocket_import.cpp
    src/openrocket_parts.cpp
    src/parameter_sheet.cpp
    src/table_file.cpp
    src/parameter_sheet_text.hpp
    src/parameter_table.cpp
    src/presentation_file.cpp
    src/presentation_step.cpp
    src/sheet_file.cpp
    src/input_form.cpp
    src/parameter_counts.cpp
    src/parameter_counts.hpp
    src/parameter_notes.cpp
    src/project_properties.cpp
)
add_library(spark3d::document ALIAS spark3d_document)

target_include_directories(spark3d_document
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(spark3d_document SYSTEM
    PRIVATE
        ${OpenCASCADE_INCLUDE_DIR}
        ${EXPRTK_INCLUDE_DIR}
)

if(TARGET OpenXLSX::OpenXLSX)
    target_sources(spark3d_document PRIVATE src/excel_file.cpp src/excel_file.hpp)
    target_compile_definitions(spark3d_document PRIVATE SPARK3D_HAS_EXCEL=1)
    target_link_libraries(spark3d_document PRIVATE OpenXLSX::OpenXLSX)
endif()

if(MSVC)
    target_compile_options(spark3d_document PRIVATE /bigobj)
endif()

target_link_directories(spark3d_document
    PRIVATE
        ${OpenCASCADE_LIBRARY_DIR}
)

target_link_libraries(spark3d_document
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
        spark3d::generators
        spark3d::materials
        spark3d::assembly
        spark3d::connect_faces
        spark3d::freeform
        spark3d::meshedit
        spark3d::rocketry
        spark3d::rocket_shapes
        spark3d::scan
        spark3d::sheetmetal
        spark3d::package
    PRIVATE
        spark3d::process
        nlohmann_json::nlohmann_json
        ${SPARK3D_OCAF_LIBS}
)

target_compile_features(spark3d_document PUBLIC cxx_std_20)
