find_package(nlohmann_json CONFIG REQUIRED)

set(SPARK3D_RECOGNITION_OCCT_LIBS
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
    TKShHealing
)

add_library(spark3d_recognition STATIC
    src/base_shape.cpp
    src/blends.cpp
    src/groove_blends.cpp
    src/cadir.cpp
    src/closing.cpp
    src/arms.cpp
    src/coils.cpp
    src/design_history.cpp
    src/replay_sketches.cpp
    src/replay_sweeps.cpp
    src/replay_holes.cpp
    src/replay_edges.cpp
    src/replay_sheet_metal.cpp
    src/replay_shells.cpp
    src/face_graph.cpp
    src/feature_list.cpp
    src/feature_recognition.cpp
    src/form_steps.cpp
    src/geometry.cpp
    src/holes.cpp
    src/lofts.cpp
    src/plain_geometry.cpp
    src/pockets.cpp
    src/profile_faces.cpp
    src/profile_sketch.cpp
    src/repeats.cpp
    src/scan_features.cpp
    src/shape_signature.cpp
    src/sheet_bends.cpp
    src/shared_sizes.cpp
    src/shells.cpp
    src/sweeps.cpp
)
add_library(spark3d::recognition ALIAS spark3d_recognition)

target_include_directories(spark3d_recognition
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(spark3d_recognition SYSTEM
    PRIVATE
        ${OpenCASCADE_INCLUDE_DIR}
)

target_link_directories(spark3d_recognition
    PRIVATE
        ${OpenCASCADE_LIBRARY_DIR}
)

target_link_libraries(spark3d_recognition
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
        spark3d::document
    PRIVATE
        nlohmann_json::nlohmann_json
        spark3d::generators
        spark3d::sketch
        spark3d::sheetmetal
        ${SPARK3D_RECOGNITION_OCCT_LIBS}
)

target_compile_features(spark3d_recognition PUBLIC cxx_std_20)
