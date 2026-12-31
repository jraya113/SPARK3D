add_library(spark3d_process STATIC
    src/dwg_converter.cpp
    src/native_cad_reader.cpp
    src/process_runner.cpp
    src/program_folders.cpp
    src/temporary_folder.cpp
)
add_library(spark3d::process ALIAS spark3d_process)

target_include_directories(spark3d_process
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_process
    PUBLIC
        spark3d_compile_options
)

target_compile_features(spark3d_process PUBLIC cxx_std_20)
