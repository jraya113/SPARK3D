find_package(Threads REQUIRED)

set(SPARK3D_OCCT_LIBS
    TKernel
    TKMath
    TKG2d
    TKG3d
    TKGeomBase
    TKGeomAlgo
    TKBRep
    TKTopAlgo
    TKPrim
    TKBO
    TKBool
    TKFillet
    TKOffset
    TKMesh
    TKShHealing
)

add_library(spark3d_kernel STATIC
    src/edge_checks.cpp
    src/edge_checks.hpp
    src/kernel_booleans.cpp
    src/kernel_brep_text.cpp
    src/kernel_direct_edit.cpp
    src/kernel_fillets.cpp
    src/kernel_helpers.cpp
    src/kernel_helpers.hpp
    src/kernel_holes_patterns.cpp
    src/kernel_primitives.cpp
    src/kernel_queries.cpp
    src/kernel_shape.cpp
    src/kernel_shell_draft.cpp
    src/layered_walls.cpp
    src/layered_walls.hpp
    src/open_shells.cpp
    src/open_shells.hpp
    src/shell_bodies.cpp
    src/shell_bodies.hpp
    src/time_limit.hpp
    src/wall_check.cpp
    src/wall_check.hpp
    src/weld_beads.cpp
    src/weld_grooves.cpp
    src/weld_joints.cpp
    src/weld_others.cpp
    src/weld_pieces.cpp
    src/weld_seam.cpp
    src/weld_seam.hpp
    src/weld_sweep.cpp
    src/weld_sweep.hpp
    src/kernel_surfaces.cpp
    src/kernel_sweeps.cpp
    src/topology_tracker.cpp
    src/topology_tracker.hpp
    src/checked_brep.cpp
    src/checked_brep.hpp
    src/placed_copy.cpp
    src/placed_copy.hpp
    src/shape_placement.cpp
    src/decal_place.cpp
    src/sketch_profile.cpp
    src/plastic_features.cpp
    src/print_shapes.cpp
    src/print_shapes.hpp
    src/teardrops.cpp
    src/flat_outline.cpp
    src/lightening.cpp
    src/knurl.cpp
    src/print_joints.cpp
    src/body_joint.cpp
    src/print_parts.cpp
    src/bed_split.cpp
    src/molded_part.cpp
    src/bonded_area.cpp
    src/ply.cpp
    src/solid_from_surfaces.cpp
    src/solid_on_mesh.cpp
    src/solid_features.cpp
    src/smooth_fillets.cpp
    src/solid_loft.cpp
    src/solid_options.cpp
    src/space_curves.cpp
    src/curve_bends.cpp
    src/fitted_surface.cpp
    src/free_surface.cpp
    src/surface_features.cpp
    src/surface_blend.cpp
    src/surface_jet.cpp
    src/surface_parts.cpp
    src/surface_samples.cpp
    src/surface_heal.cpp
    src/bridge_curve.cpp
    src/surface_points.cpp
    src/section_match.cpp
    src/sweep_law.cpp
    src/surface_smoothness.cpp
    src/tube_sweep.cpp
    src/helical_features.cpp
    src/compare.cpp
    src/measure.cpp
    src/related_items.cpp
    src/edit_faces.cpp
    src/face_travel.cpp
    src/library_faults.cpp
    src/ejector_pins.cpp
    src/mold_cavities.cpp
    src/mold_cooling.cpp
    src/mold_slides.cpp
    src/mold_split.cpp
    src/outline_solids.cpp
    src/small_holes.cpp
    src/bend_part.cpp
    src/sculpt.cpp
    src/unwrap.cpp
    src/envelope.cpp
    src/face_pattern.cpp
    src/mesh_shape.cpp
    src/mesh_round.cpp
    src/mesh_round_solid.cpp
    src/mesh_simplify.cpp
    src/shape_triangles.cpp
    src/body_inertia.cpp
    src/mirror_symmetry.cpp
    src/mass_properties.cpp
)
add_library(spark3d::kernel ALIAS spark3d_kernel)

if(MSVC)
    # Turning a fault inside Open CASCADE into an exception needs this, and Open CASCADE itself is built with it.
    set_source_files_properties(src/library_faults.cpp PROPERTIES COMPILE_OPTIONS /EHa)
endif()

target_include_directories(spark3d_kernel
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(spark3d_kernel SYSTEM
    PRIVATE
        ${OpenCASCADE_INCLUDE_DIR}
)

target_link_directories(spark3d_kernel
    PUBLIC
        ${OpenCASCADE_LIBRARY_DIR}
)

target_link_libraries(spark3d_kernel
    PUBLIC
        spark3d_compile_options
    PRIVATE
        Threads::Threads
        ${SPARK3D_OCCT_LIBS}
)

target_compile_features(spark3d_kernel PUBLIC cxx_std_20)
