# Separate from spark3d_mbd, because it needs the files of spark3d::io.
add_library(spark3d_mbd_step STATIC
    src/hole_rims.cpp
    src/hole_rims.hpp
    src/step_annotations.cpp
    src/step_annotations_reading.cpp
    src/step_product.cpp
    src/step_texts.hpp
    src/step_views.cpp
    src/tolerance_text.cpp
    src/tolerance_text.hpp
)
add_library(spark3d::mbd_step ALIAS spark3d_mbd_step)

target_include_directories(spark3d_mbd_step
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(spark3d_mbd_step SYSTEM
    PRIVATE
        ${OpenCASCADE_INCLUDE_DIR}
)

target_link_directories(spark3d_mbd_step
    PRIVATE
        ${OpenCASCADE_LIBRARY_DIR}
)

target_link_libraries(spark3d_mbd_step
    PUBLIC
        spark3d_compile_options
        spark3d::mbd
        spark3d::io
    PRIVATE
        TKernel
        TKBRep
)

target_compile_features(spark3d_mbd_step PUBLIC cxx_std_20)
