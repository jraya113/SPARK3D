# Physical constants, each with its source. Only a header: nothing here needs another module or library.
add_library(spark3d_constants INTERFACE)
add_library(spark3d::constants ALIAS spark3d_constants)

target_include_directories(spark3d_constants
    INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_compile_features(spark3d_constants INTERFACE cxx_std_20)
