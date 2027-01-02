find_package(nlohmann_json CONFIG REQUIRED)

# What is annotated on the model: sizes, tolerances, datums, surface texture and welds.
add_library(spark3d_mbd STATIC
    src/advice.cpp
    src/annotate_by_rules.cpp
    src/annotation_rule_sets.cpp
    src/annotation_rules.cpp
    src/annotation_rules_json.cpp
    src/annotations.cpp
    src/annotation_json.cpp
    src/annotation_placing.cpp
    src/annotation_views.cpp
    src/characteristics.cpp
    src/checks.cpp
    src/comparison.cpp
    src/component_annotations.cpp
    src/control_check.cpp
    src/hole_callout.cpp
    src/part_features.cpp
    src/product_data.cpp
    src/qif_file.cpp
    src/rule_table.cpp
    src/size_places.cpp
    src/sketch_sizes.cpp
    src/stack_calculation.cpp
    src/stack_up.cpp
    src/stack_angles.cpp
    src/stack_model_sizes.cpp
    src/stack_slanted.cpp
    src/stack_up_report.cpp
    src/update_by_rules.cpp
    src/tolerances.cpp
    src/weld_symbols.cpp
    src/welds.cpp
)
add_library(spark3d::mbd ALIAS spark3d_mbd)

target_include_directories(spark3d_mbd
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(spark3d_mbd SYSTEM
    PRIVATE
        ${OpenCASCADE_INCLUDE_DIR}
)

target_link_directories(spark3d_mbd
    PRIVATE
        ${OpenCASCADE_LIBRARY_DIR}
)

target_link_libraries(spark3d_mbd
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
        spark3d::document
        spark3d::drawing
    PRIVATE
        nlohmann_json::nlohmann_json
        TKernel
        TKMath
        TKG2d
        TKG3d
        TKGeomBase
        TKBRep
        TKTopAlgo
        TKGeomAlgo
        TKPrim
        TKBO
        TKBool
        TKOffset
        TKShHealing
)

target_compile_features(spark3d_mbd PUBLIC cxx_std_20)
