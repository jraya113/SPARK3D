find_package(Qt6 COMPONENTS Core Gui Network Widgets REQUIRED)

# What the windows of SPARK3D and of the program Spark Vault both use: colors, ribbon, lists, files and their previews.
add_library(spark3d_ui_widgets STATIC
    src/app_image.cpp
    include/spark3d/ui/desktop/app_image.hpp
    src/beside.cpp
    src/beside.hpp
    src/choice_search.cpp
    src/choice_search.hpp
    src/command_runner.cpp
    src/command_runner.hpp
    src/disk_changes.cpp
    src/disk_changes.hpp
    src/file_dialogs.hpp
    src/file_path.hpp
    src/file_preview.cpp
    src/file_preview.hpp
    src/guide_preview.cpp
    src/guide_preview.hpp
    src/material_catalog.cpp
    src/material_catalog.hpp
    src/model_rules.cpp
    src/model_rules.hpp
    src/model_versions.cpp
    src/model_versions.hpp
    src/open_handover.cpp
    include/spark3d/ui/desktop/open_handover.hpp
    src/own_files.cpp
    src/own_files.hpp
    src/pdf_pages.cpp
    src/pdf_pages.hpp
    src/picked_file.cpp
    src/picked_file.hpp
    src/read_model.cpp
    src/read_model.hpp
    src/ribbon_builder.cpp
    src/ribbon_builder.hpp
    src/settings.hpp
    src/shape_painter.cpp
    src/shape_painter.hpp
    src/spark_programs.cpp
    src/spark_programs.hpp
    src/text_outlines.cpp
    src/text_outlines.hpp
    src/theme.cpp
    src/theme.hpp
    src/touch_dialogs.cpp
    include/spark3d/ui/desktop/touch_dialogs.hpp
    src/tree_csv.cpp
    src/tree_csv.hpp
    src/typed_text.cpp
    src/typed_text.hpp
    src/whole_value_clicks.cpp
    src/whole_value_clicks.hpp
)
add_library(spark3d::ui_widgets ALIAS spark3d_ui_widgets)
set_target_properties(spark3d_ui_widgets PROPERTIES AUTOMOC ON)
target_include_directories(spark3d_ui_widgets
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)
target_link_libraries(spark3d_ui_widgets
    PUBLIC
        spark3d_compile_options
        spark3d::document
        spark3d::ui_files
        spark3d::ui_icons
        spark3d::ui_touch
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
    PRIVATE
        spark3d::postproc
        spark3d::render
        spark3d::ui_sheets
        Qt6::Network
)
if(TARGET spark3d_poppler) # Pages of PDF files
    target_link_libraries(spark3d_ui_widgets PRIVATE spark3d_poppler)
    target_compile_definitions(spark3d_ui_widgets PRIVATE SPARK3D_HAS_PDF_PAGES=1)
endif()
if(TARGET spark3d::sketch)
    target_link_libraries(spark3d_ui_widgets PUBLIC spark3d::sketch)
    target_compile_definitions(spark3d_ui_widgets PRIVATE SPARK3D_HAS_SKETCH=1)
endif()
if(TARGET spark3d::mbd_step) # Models with their annotations, for STEP files
    target_sources(spark3d_ui_widgets PRIVATE src/document_exports.cpp src/document_exports.hpp)
    target_link_libraries(spark3d_ui_widgets PUBLIC spark3d::io PRIVATE spark3d::mbd_step)
endif()
if(TARGET spark3d::recognition AND TARGET spark3d::io) # Shapes to compare
    target_sources(spark3d_ui_widgets PRIVATE src/shape_file.cpp src/shape_file.hpp)
    target_link_libraries(spark3d_ui_widgets PUBLIC spark3d::recognition PRIVATE spark3d::io)
    target_compile_definitions(spark3d_ui_widgets PUBLIC SPARK3D_HAS_SHAPE_FILES=1)
endif()
target_compile_features(spark3d_ui_widgets PUBLIC cxx_std_20)

# The page and the windows of Spark Vault, for the tab in SPARK3D and for the program of its own (ui/vault_app).
if(TARGET spark3d::pdm_client)
    add_library(spark3d_ui_vault_windows STATIC
        src/pdm_branches.cpp
        src/pdm_branches.hpp
        src/pdm_commands.cpp
        src/pdm_commands.hpp
        src/pdm_compare.cpp
        src/pdm_compare.hpp
        src/pdm_copies.cpp
        src/pdm_copies.hpp
        src/pdm_comments.cpp
        src/pdm_comments.hpp
        src/pdm_design_copy.cpp
        src/pdm_design_copy.hpp
        src/pdm_dialogs.cpp
        src/pdm_dialogs.hpp
        src/pdm_export.cpp
        src/pdm_export.hpp
        src/pdm_file_menu.cpp
        src/pdm_finder.cpp
        src/pdm_finder.hpp
        src/pdm_folders.cpp
        src/pdm_folders.hpp
        src/pdm_items.cpp
        src/pdm_items.hpp
        src/pdm_list_dialog.cpp
        src/pdm_list_dialog.hpp
        src/pdm_manufacturing.cpp
        src/pdm_manufacturing.hpp
        src/pdm_model_compare.cpp
        src/pdm_model_compare.hpp
        src/pdm_marks.cpp
        src/pdm_marks.hpp
        src/pdm_order_checks.cpp
        src/pdm_order_checks.hpp
        src/pdm_orders.cpp
        src/pdm_orders.hpp
        src/pdm_page.cpp
        src/pdm_page_changes.cpp
        src/pdm_page_commands.cpp
        src/pdm_page_connect.cpp
        src/pdm_page_details.cpp
        src/pdm_page_parts.hpp
        src/pdm_page_transfer.cpp
        src/pdm_page.hpp
        src/pdm_pictures.cpp
        src/pdm_pictures.hpp
        src/pdm_preview.cpp
        src/pdm_preview.hpp
        src/pdm_production.cpp
        src/pdm_production.hpp
        src/pdm_property_edit.cpp
        src/pdm_property_edit.hpp
        src/pdm_release_files.cpp
        src/pdm_release_files.hpp
        src/pdm_rules.cpp
        src/pdm_rules.hpp
        src/pdm_search.cpp
        src/pdm_search.hpp
        src/pdm_session.cpp
        src/pdm_session.hpp
        src/pdm_storage.cpp
        src/pdm_storage.hpp
        src/pdm_structure.cpp
        src/pdm_structure.hpp
        src/pdm_instructions.cpp
        src/pdm_instructions.hpp
        src/pdm_mail.cpp
        src/pdm_mail.hpp
        src/pdm_tasks.cpp
        src/pdm_tasks.hpp
        src/pdm_touch_window.cpp
        src/pdm_touch_window.hpp
        src/pdm_views.cpp
        src/pdm_views.hpp
        src/release_checks.cpp
        src/release_checks.hpp
        src/release_maker.cpp
        src/release_maker.hpp
    )
    add_library(spark3d::ui_vault_windows ALIAS spark3d_ui_vault_windows)
    set_target_properties(spark3d_ui_vault_windows PROPERTIES AUTOMOC ON)
    target_link_libraries(spark3d_ui_vault_windows
        PUBLIC
            spark3d::ui_widgets
            spark3d::pdm_client
        PRIVATE
            spark3d::generators
            spark3d::ui_help
            spark3d::ui_sheets
    )
    if(TARGET spark3d::sketch)
        target_compile_definitions(spark3d_ui_vault_windows PRIVATE SPARK3D_HAS_SKETCH=1)
    endif()
    if(TARGET spark3d::recognition AND TARGET spark3d::io)
        target_sources(spark3d_ui_vault_windows PRIVATE src/pdm_same_shape.cpp src/pdm_same_shape.hpp)
    endif()
    if(TARGET spark3d::mbd_step)
        target_compile_definitions(spark3d_ui_vault_windows PRIVATE SPARK3D_HAS_MODEL_EXPORT=1)
    endif()
    if(TARGET spark3d::pdm) # This device can also keep a vault for others.
        target_compile_definitions(spark3d_ui_vault_windows PRIVATE SPARK3D_HAS_PDM_SERVER=1)
        target_link_libraries(spark3d_ui_vault_windows PRIVATE spark3d::pdm)
    endif()
    if(TARGET spark3d::pdm_vault) # A vault in Google Drive
        target_compile_definitions(spark3d_ui_vault_windows PRIVATE SPARK3D_HAS_DRIVE_VAULT=1)
        target_link_libraries(spark3d_ui_vault_windows PRIVATE spark3d::pdm_vault)
    endif()
    target_compile_features(spark3d_ui_vault_windows PUBLIC cxx_std_20)
endif()

add_library(spark3d_ui_desktop STATIC
    include/spark3d/ui/desktop/marking_menu_widget.hpp
    include/spark3d/ui/desktop/spacemouse_controller.hpp
    include/spark3d/ui/desktop/view_cube_widget.hpp
    include/spark3d/ui/desktop/desktop_workspace.hpp
    src/annotation_commands.cpp
    src/advice_list.cpp
    src/advice_list.hpp
    src/annotate_by_rules_command.cpp
    src/annotation_checks.cpp
    src/company_rules.cpp
    src/company_rules.hpp
    src/rule_files.cpp
    src/rule_files.hpp
    src/rule_rows.cpp
    src/rule_rows.hpp
    src/annotation_rule_store.cpp
    src/annotation_rule_store.hpp
    src/annotation_rules_dialog.cpp
    src/annotation_rules_dialog.hpp
    src/annotation_commands.hpp
    src/annotation_editing.cpp
    src/annotation_editing.hpp
    src/annotation_view_commands.cpp
    src/annotation_view_commands.hpp
    src/annotation_reports.cpp
    src/annotation_reports.hpp
    src/model_page.cpp
    src/model_page.hpp
    src/shared_view.cpp
    src/shared_view.hpp
    web/model_page.qrc
    src/workspace_commands.cpp
    src/workspace_commands.hpp
    src/stack_up_chart.cpp
    src/stack_up_chart.hpp
    src/stack_up_commands.cpp
    src/circuit_dialog.cpp
    src/circuit_dialog_parts.hpp
    src/circuit_programs.cpp
    src/circuit_dialog.hpp
    src/circuit_graph.cpp
    src/circuit_graph.hpp
    src/circuit_screen.cpp
    src/circuit_screen.hpp
    src/component_commands.cpp
    src/partial_loading.cpp
    src/point_cloud_commands.cpp
    src/point_cloud_commands.hpp
    src/part_from_drawing.cpp
    src/composite_commands.cpp
    src/server_question.cpp
    src/show_in_folder.cpp
    src/derive_commands.cpp
    src/plc_editor.cpp
    src/plc_editor.hpp
    src/edit_in_place.cpp
    src/joint_forms.cpp
    src/body_material_commands.cpp
    src/bom_commands.cpp
    src/bom_dialog.cpp
    src/bom_dialog.hpp
    src/constraint_commands.cpp
    src/explode_commands.cpp
    src/document_address.cpp
    src/file_contents.cpp
    src/file_contents_window.cpp
    src/file_revisions.cpp
    src/linked_files.cpp
    src/document_commands.cpp
    src/drawing_canvas.cpp
    src/drawing_canvas_prompts.cpp
    src/drawing_canvas_picking.cpp
    src/drawing_canvas_items.cpp
    src/drawing_canvas_input.cpp
    src/drawing_canvas_paint.cpp
    src/drawing_canvas_parts.hpp
    src/drawing_canvas.hpp
    src/drawing_browser.cpp
    src/drawing_file_models.hpp
    src/drawing_files.cpp
    src/drawing_cut_tools.cpp
    src/drawing_view_commands.cpp
    src/drawing_view_commands.hpp
    src/drawing_model_sizes.cpp
    src/drawing_style_commands.cpp
    src/drawing_style_commands.hpp
    src/drawing_symbol_commands.cpp
    src/drawing_symbol_commands.hpp
    src/drawing_placing.cpp
    src/new_drawing_dialog.cpp
    src/new_drawing_dialog.hpp
    src/drawing_body_choice.cpp
    src/drawing_commands.cpp
    src/drawing_command_parts.hpp
    src/drawing_item_panels.cpp
    src/drawing_sheet_commands.cpp
    src/drawing_sheet_commands.hpp
    src/drawing_table_commands.cpp
    src/drawing_table_commands.hpp
    src/drawing_view_panels.cpp
    src/drawing_table_panels.cpp
    src/drawing_panel.hpp
    src/drawing_item_commands.cpp
    src/drawing_item_commands.hpp
    src/print_drawings.cpp
    src/drawing_template_commands.cpp
    src/sheet_painter.hpp
    src/document_file_commands.cpp
    src/automatic_saving.cpp
    src/automatic_saving.hpp
    src/recovery_store.cpp
    src/recovery_store.hpp
    src/recovery_window.cpp
    src/recovery_window.hpp
    src/crash_reports.cpp
    src/part_parameter_controller.cpp
    src/part_parameter_controller.hpp
    src/part_parameter_host.cpp
    src/part_parameter_host.hpp
    src/part_parameter_page.cpp
    src/part_parameter_page.hpp
    include/spark3d/ui/desktop/crash_reports.hpp
    src/board_update.cpp
    src/electronics_commands.cpp
    src/kicad_controller.cpp
    src/kicad_controller.hpp
    src/kicad_library_panel.cpp
    src/kicad_library_panel.hpp
    src/harness_dialog.cpp
    src/harness_dialog.hpp
    src/wiring_dialog.cpp
    src/fastener_stack_window.cpp
    src/feature_commands.cpp
    src/selecting.cpp
    src/selection_json.cpp
    src/selection_json.hpp
    src/feature_form.cpp
    src/feature_form_bolts.cpp
    src/feature_form_picks.cpp
    src/feature_form_repeats.cpp
    src/feature_form_sketches.cpp
    src/feature_form.hpp
    src/cut_list_dialog.cpp
    src/machining_controller.cpp
    src/machining_controller.hpp
    src/machining_forms.cpp
    src/machining_forms.hpp
    src/machining_outcome.hpp
    src/machining_panel.cpp
    src/machining_panel.hpp
    src/machining_programs.cpp
    src/machining_sheet_forms.cpp
    src/machining_view.cpp
    src/machining_view.hpp
    src/program_player.cpp
    src/program_player.hpp
    src/tool_table_dialog.cpp
    src/tool_table_dialog.hpp
    src/stock_bars_dialog.cpp
    src/stock_bars_dialog.hpp
    src/feature_form_frames.cpp
    src/calculator_window.cpp
    src/feature_form_drives.cpp
    src/feature_form_track.cpp
    src/feature_form_generated.cpp
    src/feature_form_routes.cpp
    src/feature_form_rocket.cpp
    src/feature_form_construction.cpp
    src/feature_form_types.cpp
    src/feature_form_sweeps.cpp
    src/feature_form_values.cpp
    src/feature_inputs.hpp
    src/feature_form_holes.cpp
    src/feature_form_lightweight.cpp
    src/feature_form_parts.cpp
    src/feature_form_rounds.cpp
    src/feature_form_view.cpp
    src/panel_presets.cpp
    src/panel_presets.hpp
    src/popup_replay.cpp
    src/popup_replay.hpp
    src/command_search.cpp
    src/command_search.hpp
    src/command_start.cpp
    src/last_command.cpp
    src/last_command.hpp
    src/edge_chain.cpp
    src/edge_chain.hpp
    src/stale_documents.cpp
    src/stale_documents.hpp
    src/live_readout.cpp
    src/live_readout.hpp
    src/form_commands.cpp
    src/mesh_forms.cpp
    src/flat_pattern_panel.cpp
    src/flat_pattern_tab.cpp
    src/flat_pattern_tab.hpp
    src/more_options.cpp
    src/more_options.hpp
    src/ribbon_preset_controller.cpp
    src/ribbon_preset_controller.hpp
    src/flat_sheet_view.cpp
    src/flat_drawing.cpp
    src/punch_library.cpp
    src/sheet_metal_defaults.cpp
    src/sheet_metal_forms.cpp
    src/background_work.cpp
    src/find_features_command.cpp
    src/document_window.hpp
    src/document_tiles.cpp
    src/document_tiles.hpp
    src/document_windows.cpp
    src/home_page.cpp
    src/ribbon_tabs.cpp
    src/browser_menu.cpp
    src/properties_window.cpp
    src/library_commands.cpp
    src/library_picker.cpp
    src/seat_places.cpp
    src/library_picker.hpp
    src/custom_part_files.cpp
    src/custom_part_files.hpp
    src/custom_part_form.cpp
    src/custom_part_form.hpp
    src/custom_parts_window.cpp
    src/custom_parts_window.hpp
    src/marking_menu_widget.cpp
    src/mold_checks.cpp
    src/fit_surfaces_command.cpp
    src/freeform_surface_command.cpp
    src/scan_commands.cpp
    src/scan_solid_command.cpp
    src/scan_panels.cpp
    src/surface_painting.hpp
    src/print_commands.cpp
    src/model_checks_command.cpp
    src/compare_command.cpp
    src/cost_command.cpp
    src/surface_analysis.cpp
    src/feature_form_mold.cpp
    src/feature_form_faces.cpp
    src/feature_form_pull.cpp
    src/feature_form_plastic.cpp
    src/feature_form_print.cpp
    src/feature_form_weld.cpp
    src/feature_form_loft.cpp
    src/feature_form_points.cpp
    src/feature_form_space.cpp
    src/space_drawing.cpp
    src/space_drawing.hpp
    src/material_commands.cpp
    src/material_form.cpp
    src/materials_window.cpp
    src/materials_window.hpp
    src/browser_icons.cpp
    src/browser_tree.cpp
    src/browser_tree.hpp
    src/model_browser.cpp
    src/model_files.cpp
    src/mesh_conversion.cpp
    src/mesh_conversion.hpp
    src/mesh_to_solid.cpp
    src/model_export.cpp
    src/model_file_parts.hpp
    src/model_files.hpp
    src/datum_commands.cpp
    src/navigation.cpp
    src/open_documents.cpp
    src/open_document.hpp
    src/document_tabs.cpp
    src/title_label.cpp
    src/title_label.hpp
    src/panel_place.cpp
    src/panel_place.hpp
    src/parameter_dialog.cpp
    src/parameter_dialog_parts.hpp
    src/parameter_inputs.cpp
    src/parameter_picks.cpp
    src/parameter_placing.cpp
    src/parameter_sheet_commands.cpp
    src/formula_reader.cpp
    src/formula_reader.hpp
    src/parameter_table.cpp
    src/parameter_units.cpp
    src/parameter_units.hpp
    src/unit_commands.cpp
    src/parameter_dialog.hpp
    src/page_pdf.cpp
    src/page_pdf.hpp
    src/ribbon_aircraft_tab.cpp
    src/ribbon_assemble_tab.cpp
    src/auto_drawing_command.cpp
    src/fill_holes_command.cpp
    src/weld_commands.cpp
    src/weld_commands.hpp
    src/goal_window.cpp
    src/input_form_window.cpp
    src/assembly_reuse_commands.cpp
    src/make_components.cpp
    src/saved_feature_commands.cpp
    src/rules_window.cpp
    src/ribbon_design_tab.cpp
    src/ribbon_drawing_tab.cpp
    src/ribbon_inspect_tab.cpp
    src/render_canvas.cpp
    src/render_canvas.hpp
    src/render_building.cpp
    src/render_building.hpp
    src/render_building_inputs.cpp
    src/render_building_inputs.hpp
    src/render_page.cpp
    src/render_page_controls.cpp
    src/render_page_panels.cpp
    src/render_page_parts.hpp
    src/render_page_saving.cpp
    src/render_page_selection.cpp
    src/render_page_settings.cpp
    src/render_page.hpp
    src/render_parts.cpp
    src/render_parts.hpp
    src/render_settings.cpp
    src/render_settings.hpp
    src/ribbon_part_tab.cpp
    src/ribbon_presentation_tab.cpp
    src/ribbon_render_tab.cpp
    src/rocket_tab.cpp
    src/rocket_tab.hpp
    src/ribbon_sheet_metal_tab.cpp
    rocket_data.qrc
    src/flight_units.cpp
    src/flight_units.hpp
    src/rocket_lists.cpp
    src/rocket_lists.hpp
    src/rocket_panel.cpp
    src/rocket_panel.hpp
    src/rocket_results.cpp
    src/rocket_results.hpp
    src/rocket_studies.cpp
    src/rocket_studies.hpp
    src/rocket_texts.cpp
    src/rocket_texts.hpp
    src/ribbon_simulate_tab.cpp
    src/ribbon_sketch_tab.cpp
    src/sign_form.cpp
    src/sign_form.hpp
    src/surface_commands.cpp
    src/suggest_commands.cpp
    src/surface_forms.cpp
    src/sweep_table.cpp
    src/sweep_table.hpp
    src/body_visibility.cpp
    src/presentation_commands.cpp
    src/ribbon_view_tab.cpp
    src/alias_box.cpp
    src/alias_box.hpp
    src/app_options.cpp
    src/app_options.hpp
    src/command_catalog.cpp
    src/command_catalog.hpp
    src/command_keys.cpp
    src/customize_window.cpp
    src/customize_window.hpp
    src/options_commands.cpp
    src/move_tool.cpp
    src/assemble_tool.cpp
    src/joint_points.cpp
    src/point_snap.cpp
    src/point_snap.hpp
    src/relation_marks.cpp
    src/relation_commands.cpp
    src/representation_commands.cpp
    src/simplify_command.cpp
    src/clearance_commands.cpp
    src/drive_command.cpp
    src/move_tool.hpp
    src/numbered_name.hpp
    src/relation_marks.hpp
    src/assemble_tool.hpp
    src/constraint_names.hpp
    src/part_tools.cpp
    src/place_tool.cpp
    src/place_tool.hpp
    src/section_tool.cpp
    src/section_tool.hpp
    src/view_look_commands.cpp
    src/spacemouse_controller.cpp
    src/spacemouse_input.cpp
    src/spacemouse_input.hpp
    src/spacemouse_axes.hpp
    src/spacemouse_axis_picture.hpp
    src/spacemouse_bar.hpp
    src/spacemouse_buttons.cpp
    src/spacemouse_buttons.hpp
    src/spacemouse_cap.hpp
    src/spacemouse_panel.cpp
    src/spacemouse_panel.hpp
    src/spacemouse_settings.cpp
    src/spacemouse_settings.hpp
    src/spacemouse_test.cpp
    src/spacemouse_test.hpp
    src/touch_keys.cpp
    src/touch_keys.hpp
    src/value_box.cpp
    src/value_box.hpp
    src/wrapped_button.hpp
    include/spark3d/ui/desktop/view_settings.hpp
    src/view_cube_controller.cpp
    src/view_cube_controller.hpp
    src/view_settings.cpp
    src/view_cube_widget.cpp
    src/workspace_host.cpp
    src/code_editor.cpp
    src/code_editor.hpp
    src/configuration_window.cpp
    src/desktop_workspace.cpp
)
add_library(spark3d::ui_desktop ALIAS spark3d_ui_desktop)

set_target_properties(spark3d_ui_desktop PROPERTIES AUTOMOC ON AUTORCC ON)

target_include_directories(spark3d_ui_desktop
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_ui_desktop
    PUBLIC
        spark3d_compile_options
        spark3d::ui_widgets
        spark3d::ui_files
        spark3d::ui_icons
        spark3d::ui_help
        spark3d::ui_registry
        spark3d::ui_sheets
        spark3d::viewport
        spark3d::render
        spark3d::document
        spark3d::generators
        spark3d::rocketry
        spark3d::drawing
        spark3d::mbd
        spark3d::calculators
        spark3d::materials
        spark3d::inspection
        spark3d::scan
        spark3d::electronics
        spark3d::process
    PRIVATE
        $<TARGET_NAME_IF_EXISTS:spark3d::bim>
        $<TARGET_NAME_IF_EXISTS:spark3d::bim_engines>
        spark3d::machining
    PUBLIC
        Qt6::Core
        Qt6::Gui
        Qt6::Widgets
)

# Looks for new versions.
if(TARGET spark3d::updates)
    target_compile_definitions(spark3d_ui_desktop PUBLIC SPARK3D_HAS_UPDATES=1)
    target_sources(spark3d_ui_desktop PRIVATE
        include/spark3d/ui/desktop/update_controller.hpp
        src/update_controller.cpp
        src/update_window.cpp
        src/update_window.hpp
    )
    target_link_libraries(spark3d_ui_desktop PUBLIC spark3d::updates)
endif()

# Writes a report when the program crashes.
if(TARGET sentry::sentry)
    target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_CRASH_REPORTS=1)
    target_link_libraries(spark3d_ui_desktop PRIVATE sentry::sentry)
endif()

if(TARGET spark3d::motors)
    target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_MOTOR_LOOKUP=1)
    target_sources(spark3d_ui_desktop PRIVATE src/motor_lookup.cpp src/motor_lookup.hpp)
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::motors)
endif()

if(TARGET spark3d::scripting)
    target_compile_definitions(spark3d_ui_desktop PUBLIC SPARK3D_HAS_SCRIPTING=1)
    target_sources(spark3d_ui_desktop PRIVATE src/script_window.cpp)
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::automation spark3d::scripting)
endif()

if(TARGET spark3d::scripting AND TARGET spark3d::plugins AND TARGET spark3d::trade)
    target_compile_definitions(spark3d_ui_desktop PUBLIC SPARK3D_HAS_PLUGINS=1)
    target_sources(spark3d_ui_desktop PRIVATE
        addons/bundled_addons.qrc
        plugins/plugin_samples.qrc
        src/addon_edit.cpp
        src/addon_edit.hpp
        src/addon_functions.cpp
        src/addon_host.cpp
        src/addon_host.hpp
        src/addon_panel.cpp
        src/addon_panel.hpp
        src/addon_process.cpp
        src/addon_process.hpp
        src/new_parts.cpp
        src/new_parts.hpp
        src/plugin_controller.cpp
        src/plugin_controller.hpp
        src/plugin_panel.cpp
        src/plugin_panel.hpp
        src/plugin_run.cpp
        src/plugin_run.hpp
        src/plugin_window.cpp
        src/plugin_window.hpp
        src/plugin_work.cpp
        src/plugin_work.hpp
    )
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::plugins spark3d::trade)
endif()

if(TARGET spark3d::scripting AND TARGET spark3d::mcp)
    target_compile_definitions(spark3d_ui_desktop PUBLIC SPARK3D_HAS_ASSISTANT=1)
    target_sources(spark3d_ui_desktop PRIVATE
        src/assistant_badge.cpp
        src/assistant_badge.hpp
        src/assistant_connection.cpp
        src/assistant_connection.hpp
        src/assistant_answers.cpp
        src/assistant_answers.hpp
        src/assistant_drawings.cpp
        src/assistant_drawings.hpp
        src/assistant_files.cpp
        src/assistant_files.hpp
        src/assistant_folders.cpp
        src/assistant_folders.hpp
        src/assistant_job.cpp
        src/assistant_job.hpp
        src/assistant_parts.cpp
        src/assistant_paths.cpp
        src/assistant_paths.hpp
        src/assistant_selection.cpp
        src/assistant_selection.hpp
        $<$<TARGET_EXISTS:spark3d::ui_vault_windows>:src/assistant_vault.cpp>
        $<$<TARGET_EXISTS:spark3d::ui_vault_windows>:src/assistant_vault.hpp>
        src/assistant_tools.cpp
        src/assistant_tools.hpp
        src/assistant_window.cpp
    )
    if(TARGET spark3d::plugins AND TARGET spark3d::trade)
        target_sources(spark3d_ui_desktop PRIVATE src/assistant_plugins.cpp src/assistant_plugins.hpp)
    endif()
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::mcp $<TARGET_NAME_IF_EXISTS:spark3d::mcp_bridge>)
    if(TARGET spark3d::mcp_bridge)
        target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_MCP_BRIDGE=1)
    endif()
    if(TARGET spark3d::ai AND TARGET spark3d::cloud) # AI Chat uses the same tools as AI programs.
        target_compile_definitions(spark3d_ui_desktop PUBLIC SPARK3D_HAS_CHAT=1)
        target_sources(spark3d_ui_desktop PRIVATE
            src/chat_controller.cpp
            src/chat_controller.hpp
            src/chat_panel.cpp
            src/chat_panel.hpp
            src/chat_settings.cpp
            src/chat_settings.hpp
            src/chat_text.cpp
            src/chat_text.hpp
        )
        target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::ai spark3d::cloud)
    endif()
endif()

if(TARGET spark3d::voice AND TARGET spark3d::automation AND TARGET spark3d::sketch AND NOT SPARK3D_MOBILE)
    target_compile_definitions(spark3d_ui_desktop PUBLIC SPARK3D_HAS_VOICE=1)
    target_sources(spark3d_ui_desktop PRIVATE
        src/voice_commands.cpp
        src/voice_control.hpp
        src/voice_window.cpp
    )
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::voice spark3d::automation nlohmann_json::nlohmann_json)
    if(TARGET Qt6::Multimedia)
        target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_MICROPHONE=1)
        target_sources(spark3d_ui_desktop PRIVATE src/voice_listener.cpp src/voice_listener.hpp)
        target_link_libraries(spark3d_ui_desktop PRIVATE Qt6::Multimedia)
    endif()
endif()

# Tablets have no printers for Qt to print on, and drawings go to a PDF file there.
if(TARGET Qt6::PrintSupport AND NOT SPARK3D_MOBILE)
    target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_PRINTER=1)
    target_link_libraries(spark3d_ui_desktop PRIVATE Qt6::PrintSupport)
endif()

if(TARGET spark3d::ui_vault_windows)
    target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_PDM=1)
    target_sources(spark3d_ui_desktop PRIVATE
        src/ribbon_pdm_tab.cpp
    )
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::ui_vault_windows)
endif()

# The Motion tab and Free Mode
if(TARGET spark3d::motion AND TARGET spark3d::io)
    target_compile_definitions(spark3d_ui_desktop PUBLIC SPARK3D_HAS_MOTION=1)
    target_sources(spark3d_ui_desktop PRIVATE
        src/free_mode_controller.cpp
        src/free_mode_controller.hpp
        src/motion_controller.cpp
        src/motion_controller.hpp
        src/motion_files.cpp
        src/motion_forms.cpp
        src/motion_forms.hpp
        src/motion_graph.cpp
        src/motion_graph.hpp
        src/motion_panel.cpp
        src/motion_panel.hpp
    )
    if(TARGET spark3d::scripting AND TARGET spark3d::mcp)
        target_sources(spark3d_ui_desktop PRIVATE src/assistant_motion.cpp src/assistant_motion.hpp)
    endif()
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::motion)
endif()

# The Building tab
if(TARGET spark3d::bim_engines AND TARGET spark3d::pdm_client)
    target_sources(spark3d_ui_desktop PRIVATE
        src/building_team.cpp
        src/building_team.hpp
        src/building_vault.cpp
        src/building_vault.hpp)
endif()
if(TARGET spark3d::bim_engines)
    set_source_files_properties(src/assistant_files.cpp src/desktop_workspace.cpp src/document_commands.cpp src/document_file_commands.cpp src/home_page.cpp src/model_files.cpp src/ribbon_render_tab.cpp src/ribbon_tabs.cpp
        PROPERTIES COMPILE_DEFINITIONS SPARK3D_HAS_BUILDINGS=1)
    target_sources(spark3d_ui_desktop PRIVATE
        src/building_change_forms.cpp
        src/building_clicks.cpp
        src/building_clicks.hpp
        src/building_collision_panels.cpp
        src/building_compare.cpp
        src/building_coordination.cpp
        src/building_coordination.hpp
        src/building_controller.cpp
        src/building_controller.hpp
        src/building_fields.hpp
        src/building_forms.cpp
        src/building_forms.hpp
        src/building_panel.cpp
        src/building_panel.hpp
        src/building_part_forms.cpp
        src/building_type_fields.hpp
        src/building_type_forms.cpp
        src/building_picture.cpp
        src/building_placed_part.cpp
        src/building_picture.hpp
        src/building_record.cpp
        src/building_record.hpp
        src/building_drawings.cpp
        src/building_results.cpp
        src/linked_buildings.cpp
        src/linked_buildings.hpp
        src/building_issue_panels.cpp
        src/building_schedules.cpp
        src/building_table.hpp
        src/building_shape_fields.hpp
        src/building_shape_forms.cpp
        src/building_site_forms.cpp
        src/building_start.cpp
        src/building_section_fields.cpp
        src/building_section_fields.hpp
        src/building_service_forms.cpp
        src/building_energy.cpp
        src/building_services.cpp
        src/building_structure.cpp
        src/building_structure_forms.cpp
        src/building_tools.cpp
        src/building_view.cpp
        src/building_way_fields.hpp
        src/building_view.hpp
    )
endif()

if(TARGET spark3d::io)
    target_compile_definitions(spark3d_ui_desktop PUBLIC SPARK3D_HAS_ANIMATION=1)
    target_sources(spark3d_ui_desktop PRIVATE
        src/animation_player.cpp
        src/animation_player.hpp
        src/animation_window.cpp
    )
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::io)
endif()

if(TARGET spark3d::presentation)
    target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_PRESENTATION=1)
    target_sources(spark3d_ui_desktop PRIVATE
        src/assembly_manual_command.cpp
        src/assembly_manual_command.hpp
        src/assembly_manual_dialog.cpp
        src/assembly_manual_dialog.hpp
        src/work_instructions.cpp
        src/work_instructions.hpp
    )
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::presentation spark3d::io spark3d::mbd_step)
endif()

target_sources(spark3d_ui_desktop PRIVATE src/picture_file.cpp src/picture_file.hpp src/undo_names.cpp src/undo_names.hpp)

if(TARGET spark3d::sketch)
    target_sources(spark3d_ui_desktop PRIVATE
        src/sketch_canvas.cpp
        src/sketch_canvas_camera.cpp
        src/sketch_canvas_picking.cpp
        src/sketch_canvas_input.cpp
        src/sketch_canvas_paint.cpp
        src/sketch_canvas_parts.hpp
        src/sketch_canvas_dimensions.cpp
        src/datum_rows.cpp
        src/datum_rows.hpp
        src/sketch_canvas_datums.cpp
        src/sketch_canvas_marks.cpp
        src/sketch_canvas_shapes.cpp
        src/sketch_canvas_snaps.cpp
        src/sketch_canvas.hpp
        src/sketch_commands.cpp
        src/sketch_command_parts.hpp
        src/sketch_open_commands.cpp
        src/sketch_constraint_commands.cpp
        src/sketch_constraint_commands.hpp
        src/sketch_shape_commands.cpp
        src/sketch_shape_commands.hpp
        src/sketch_diagnostics.cpp
        src/sketch_diagnostics.hpp
        src/sketch_insert.cpp
    )
    target_link_libraries(spark3d_ui_desktop PUBLIC spark3d::sketch)
    target_compile_definitions(spark3d_ui_desktop PUBLIC SPARK3D_HAS_SKETCH=1)
else()
    target_sources(spark3d_ui_desktop PRIVATE src/sketch_commands_unavailable.cpp)
endif()

if(TARGET spark3d::recognition)
    target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_RECOGNITION=1)
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::recognition)
    if(TARGET spark3d::io)
        target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_FIND_SIMILAR=1)
        target_sources(spark3d_ui_desktop PRIVATE src/find_similar.cpp)
    endif()
endif()

if(TARGET spark3d::assembly)
    target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_ASSEMBLY=1)
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::assembly)
endif()

if(TARGET spark3d::meshing)
    target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_MESHING=1)
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::meshing)
endif()

if(TARGET spark3d::rocket_flight)
    target_sources(spark3d_ui_desktop PRIVATE src/landing_map.cpp src/landing_map.hpp)
    target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_ROCKET_FLIGHT=1)
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::rocket_flight)
endif()

if(TARGET spark3d::simulation_run)
    target_sources(spark3d_ui_desktop PRIVATE
        src/fatigue_fields.cpp
        src/fatigue_fields.hpp
        src/study_welds.cpp
        src/study_welds.hpp
        src/simulation.cpp
        src/simulation.hpp
        src/simulation_board.cpp
        src/simulation_compare.cpp
        src/simulation_contacts.cpp
        src/simulation_cooling.cpp
        src/simulation_guide.cpp
        src/simulation_impact.cpp
        src/simulation_names.hpp
        src/simulation_panels.cpp
        src/simulation_panel_parts.hpp
        src/simulation_materials.cpp
        src/simulation_loads.cpp
        src/simulation_printing.cpp
        src/simulation_refine.cpp
        src/simulation_ribbon.cpp
        src/simulation_shapes.cpp
        src/simulation_solve.cpp
        src/simulation_studies.cpp
        src/simulation_view.cpp
        src/study_choices.cpp
        src/study_choices.hpp
        src/study_guide.cpp
        src/study_guide.hpp
    )
    target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_SIMULATION=1)
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::simulation_run)
    if(TARGET spark3d::io) # Lighter shapes as STL files
        target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_IO=1)
        target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::io)
    endif()
    if(TARGET spark3d::scripting AND TARGET spark3d::mcp)
        target_sources(spark3d_ui_desktop PRIVATE src/assistant_studies.cpp src/assistant_studies.hpp)
    endif()
endif()

if(TARGET spark3d::aircraft_flight AND TARGET spark3d::io)
    target_sources(spark3d_ui_desktop PRIVATE
        src/aircraft.cpp
        src/aircraft.hpp
        src/aircraft_analysis.cpp
        src/aircraft_analysis.hpp
        src/aircraft_dialogs.cpp
        src/aircraft_dialogs.hpp
        src/aircraft_texts.hpp
        src/bought_drive_fields.cpp
        src/bought_drive_fields.hpp
        src/drive_fields.cpp
        src/drive_fields.hpp
        src/flight_player.cpp
        src/flight_player.hpp
    )
    target_compile_definitions(spark3d_ui_desktop PRIVATE SPARK3D_HAS_AIRCRAFT=1)
    target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::aircraft_flight spark3d::io)
    # The app looks for the designs in its own folder. An installed app gets them from InstallApp.cmake.
    file(COPY "${SPARK3D_SOURCE_DIR}/designs" DESTINATION "${SPARK3D_BINARY_DIR}/ui/shell"
        PATTERN ".gitattributes" EXCLUDE)
endif()

target_link_libraries(spark3d_ui_desktop PRIVATE spark3d::constants)
target_compile_features(spark3d_ui_desktop PUBLIC cxx_std_20)
