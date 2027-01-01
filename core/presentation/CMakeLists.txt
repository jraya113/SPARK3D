find_package(unofficial-libharu CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

set(SPARK3D_PRES_OCCT_LIBS
    TKernel
    TKMath
    TKBRep
    TKTopAlgo
    TKBO
)

add_library(spark3d_presentation STATIC
    src/embedded_model.cpp
    src/manual_pages.cpp
    src/manual_steps.cpp
    src/presentation_engine.cpp
    src/presentation_clearance.cpp
    src/presentation_export.cpp
    src/presentation_json.cpp
    src/presentation_json.hpp
)
add_library(spark3d::presentation ALIAS spark3d_presentation)

target_include_directories(spark3d_presentation
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(spark3d_presentation SYSTEM
    PRIVATE
        ${OpenCASCADE_INCLUDE_DIR}
)

target_link_directories(spark3d_presentation
    PRIVATE
        ${OpenCASCADE_LIBRARY_DIR}
)

target_link_libraries(spark3d_presentation
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
        spark3d::io
        spark3d::assembly
        spark3d::drawing
    PRIVATE
        spark3d::package
        spark3d::process
        ${SPARK3D_PRES_OCCT_LIBS}
        unofficial::libharu::hpdf
        nlohmann_json::nlohmann_json
)

target_compile_features(spark3d_presentation PUBLIC cxx_std_20)
