find_package(ZLIB REQUIRED)
find_package(lib3mf CONFIG REQUIRED)
find_package(unofficial-libharu CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

set(SPARK3D_IO_OCCT_LIBS
    TKernel
    TKMath
    TKG2d
    TKG3d
    TKGeomBase
    TKGeomAlgo
    TKBRep
    TKTopAlgo
    TKMesh
    TKShHealing
    TKCAF
    TKLCAF
    TKCDF
    TKXCAF
    TKXSBase
    TKDESTEP
    TKDEIGES
    TKDESTL
    TKHLR
)

add_library(spark3d_io STATIC
    src/avi_writer.cpp
    src/brep_io.cpp
    src/part_looks.cpp
    src/part_looks.hpp
    src/step_annotation_parts.cpp
    src/step_annotation_parts.hpp
    src/step_annotation_reading.cpp
    src/step_annotations.cpp
    src/step_annotations.hpp
    src/step_callouts.cpp
    src/step_callouts.hpp
    src/step_completion.cpp
    src/step_completion.hpp
    src/step_cycles.cpp
    src/step_cycles.hpp
    src/step_text.cpp
    src/step_text.hpp
    src/step_tolerance_details.cpp
    src/step_tolerance_details.hpp
    src/step_sizes.cpp
    src/step_sizes.hpp
    src/step_views.cpp
    src/step_views.hpp
    src/tolerance_signs.cpp
    src/tolerance_signs.hpp
    src/mesh_io.cpp
    src/obj_io.cpp
    src/ply_io.cpp
    src/gltf_io.cpp
    src/slicer_project.cpp
    src/threemf_io.cpp
    src/file_formats.cpp
    src/drawing_io.cpp
    src/dxf_reader.cpp
    src/dxf_words.cpp
    src/flat_curves.cpp
    src/flat_curves.hpp
    src/pdf_reader.cpp
    src/pdf_file.cpp
    src/point_cloud.cpp
    src/svg_reader.cpp
)
add_library(spark3d::io ALIAS spark3d_io)

target_include_directories(spark3d_io
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(spark3d_io SYSTEM
    PRIVATE
        ${OpenCASCADE_INCLUDE_DIR}
)

target_link_directories(spark3d_io
    PRIVATE
        ${OpenCASCADE_LIBRARY_DIR}
)

target_link_libraries(spark3d_io
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
    PRIVATE
        spark3d::package
        spark3d::process
        ${SPARK3D_IO_OCCT_LIBS}
        lib3mf::lib3mf
        ZLIB::ZLIB
        unofficial::libharu::hpdf
        nlohmann_json::nlohmann_json
)

target_compile_features(spark3d_io PUBLIC cxx_std_20)
