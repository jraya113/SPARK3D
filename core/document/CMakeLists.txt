set(SPARK3D_OCAF_LIBS
    TKernel
    TKMath
    TKBRep
    TKCAF
    TKLCAF
    TKCDF
)

add_library(spark3d_document STATIC
    src/document_session.cpp
)
add_library(spark3d::document ALIAS spark3d_document)

target_include_directories(spark3d_document
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(spark3d_document SYSTEM
    PRIVATE
        ${OpenCASCADE_INCLUDE_DIR}
)

target_link_directories(spark3d_document
    PRIVATE
        ${OpenCASCADE_LIBRARY_DIR}
)

target_link_libraries(spark3d_document
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
    PRIVATE
        ${SPARK3D_OCAF_LIBS}
)

target_compile_features(spark3d_document PUBLIC cxx_std_20)
