find_package(VTK COMPONENTS
    CommonCore
    CommonDataModel
    FiltersCore
    FiltersFlowPaths
    FiltersGeneral
    IOGeometry
    IOXML
    InteractionStyle
    InteractionWidgets
    RenderingAnnotation
    RenderingCore
    RenderingFreeType
    RenderingOpenGL2
    REQUIRED
)

# Pure headless VTK post-processing library (zero Qt dependencies) so headless CAE tests
# build and run even when SPARK3D_BUILD_UI=OFF.
set(SPARK3D_POSTPROC_VTK_LIBS
    VTK::CommonCore
    VTK::CommonDataModel
    VTK::FiltersCore
    VTK::FiltersFlowPaths
    VTK::FiltersGeneral
    VTK::IOGeometry
    VTK::IOXML
    VTK::InteractionStyle
    VTK::InteractionWidgets
    VTK::RenderingAnnotation
    VTK::RenderingCore
    VTK::RenderingFreeType
    VTK::RenderingOpenGL2
)

add_library(spark3d_postproc STATIC
    include/spark3d/viewport/pbr_materials.hpp
    include/spark3d/viewport/vtk_von_mises_filter.hpp
    include/spark3d/viewport/post_processing.hpp
    src/pbr_materials.cpp
    src/vtk_von_mises_filter.cpp
    src/post_processing.cpp
)
add_library(spark3d::postproc ALIAS spark3d_postproc)

target_include_directories(spark3d_postproc
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_postproc
    PUBLIC
        spark3d_compile_options
        ${SPARK3D_POSTPROC_VTK_LIBS}
)

vtk_module_autoinit(
    TARGETS spark3d_postproc
    MODULES ${SPARK3D_POSTPROC_VTK_LIBS}
)

target_compile_features(spark3d_postproc PUBLIC cxx_std_20)

# CAD scene shared by the desktop and tablet viewports. It needs OCCT's TKIVtk but no Qt.
if(OpenCASCADE_FOUND AND _spark3d_has_tkivtk)
    add_library(spark3d_scene STATIC
        include/spark3d/viewport/camera_math.hpp
        include/spark3d/viewport/exploded_view.hpp
        include/spark3d/viewport/viewport_types.hpp
        include/spark3d/viewport/model_scene.hpp
        include/spark3d/viewport/render_image.hpp
        include/spark3d/viewport/section_cut.hpp
        src/actor_cut.cpp
        src/annotation_layer.cpp
        src/annotation_layer.hpp
        src/body_groups.cpp
        src/body_groups.hpp
        src/datum_layer.cpp
        src/datum_layer.hpp
        include/spark3d/viewport/handle.hpp
        src/handle_layer.cpp
        src/handle_layer.hpp
        include/spark3d/viewport/study_scene.hpp
        src/camera_math.cpp
        src/exploded_view.cpp
        src/decal_actor.cpp
        src/face_actor.cpp
        src/face_actor.hpp
        src/cloud_layer.cpp
        src/cloud_layer.hpp
        src/part_layer.cpp
        src/part_layer.hpp
        src/part_window.cpp
        src/part_window.hpp
        src/ground_layer.cpp
        src/ground_layer.hpp
        src/line_layer.cpp
        src/line_layer.hpp
        src/model_scene.cpp
    src/model_scene_impl.hpp
    src/scene_bodies.cpp
    src/scene_layers.cpp
    src/scene_preview.cpp
    src/scene_camera.cpp
    src/scene_selection.cpp
    src/scene_section.cpp
        src/scene_body.hpp
        src/scene_capture.cpp
        src/scene_picker_lists.cpp
        src/area_layer.cpp
        src/area_layer.hpp
        src/body_cut.cpp
        src/body_cut.hpp
        src/body_looks.cpp
        src/body_looks.hpp
        src/display_shape.cpp
        src/display_shape.hpp
        src/grid_layer.cpp
        src/grid_layer.hpp
        src/line_actor.cpp
        src/line_actor.hpp
        src/painting_actor.cpp
        src/painting_actor.hpp
        src/part_fit.cpp
        src/part_fit.hpp
        src/pick_shapes.cpp
        src/pick_shapes.hpp
        src/scene_marks.cpp
        src/scene_marks.hpp
        src/scene_picker.cpp
        src/scene_picker.hpp
        src/scene_state.cpp
        src/scene_state.hpp
        src/section_planes.cpp
        src/section_planes.hpp
        src/selection_highlight.cpp
        src/selection_highlight.hpp
        include/spark3d/viewport/prepared_shapes.hpp
        src/prepared_shapes.cpp
        src/shared_looks.cpp
        src/shared_looks.hpp
        src/stand_in_layer.cpp
        src/stand_in_layer.hpp
        src/near_plane.cpp
        src/near_plane.hpp
        src/overlay_prop.cpp
        src/overlay_prop.hpp
        src/render_image.cpp
        src/screen_select.cpp
        src/screen_select.hpp
        src/section_cut.cpp
        src/section_handle.cpp
        src/section_handle.hpp
        src/shadow_maps.cpp
        src/shadow_maps.hpp
        src/study_scene.cpp
        src/bead_look.cpp
        src/bead_look.hpp
        src/text_shape.cpp
        src/text_shape.hpp
        src/thread_look.cpp
        src/thread_look.hpp
        src/triangle_pixels.hpp
        src/view_styles.cpp
        src/view_styles.hpp
    )
    add_library(spark3d::scene ALIAS spark3d_scene)

    target_include_directories(spark3d_scene
        PUBLIC
            ${CMAKE_CURRENT_SOURCE_DIR}/include
    )

    target_include_directories(spark3d_scene SYSTEM
        PRIVATE
            ${OpenCASCADE_INCLUDE_DIR}
    )

    target_link_directories(spark3d_scene
        PRIVATE
            ${OpenCASCADE_LIBRARY_DIR}
    )

    target_link_libraries(spark3d_scene
        PUBLIC
            spark3d_compile_options
            spark3d::postproc
            spark3d::document
            spark3d::drawing
        PRIVATE
            spark3d::assembly
            spark3d::mbd
            TKernel
            TKMath
            TKBRep
            TKTopAlgo
            TKMesh
            TKIVtk
    )

    vtk_module_autoinit(
        TARGETS spark3d_scene
        MODULES ${SPARK3D_POSTPROC_VTK_LIBS}
    )

    target_compile_features(spark3d_scene PUBLIC cxx_std_20)
endif()

# Interactive Qt 6 + VTK + OCCT TKIVtk viewport widget (built only when UI is enabled)
if(SPARK3D_BUILD_UI AND Qt6_FOUND AND _spark3d_has_tkivtk)
    find_package(Qt6 COMPONENTS Core Gui Widgets OpenGLWidgets REQUIRED)
    find_package(VTK COMPONENTS GUISupportQt REQUIRED)

    add_library(spark3d_viewport STATIC
        include/spark3d/viewport/compare_view.hpp
        include/spark3d/viewport/measurement.hpp
        include/spark3d/viewport/viewport_widget.hpp
        src/compare_view.cpp
        src/measurement.cpp
        src/viewport_widget.cpp
        src/viewport_widget_camera.cpp
        src/viewport_widget_content.cpp
        src/viewport_widget_input.cpp
        src/viewport_widget_parts.hpp
        src/viewport_widget_picking.cpp
    )
    add_library(spark3d::viewport ALIAS spark3d_viewport)

    set_target_properties(spark3d_viewport PROPERTIES AUTOMOC ON)

    target_include_directories(spark3d_viewport
        PUBLIC
            ${CMAKE_CURRENT_SOURCE_DIR}/include
    )

    target_link_libraries(spark3d_viewport
        PUBLIC
            spark3d_compile_options
            spark3d::scene
            spark3d::postproc
            spark3d::document
            Qt6::Core
            Qt6::Gui
            Qt6::Widgets
            Qt6::OpenGLWidgets
            VTK::GUISupportQt
    )

    vtk_module_autoinit(
        TARGETS spark3d_viewport
        MODULES ${SPARK3D_POSTPROC_VTK_LIBS} VTK::GUISupportQt
    )

    target_compile_features(spark3d_viewport PUBLIC cxx_std_20)
endif()
