# Links neither Open CASCADE nor Qt, so that a server can read documents as well.
find_package(ZLIB REQUIRED)

add_library(spark3d_package STATIC
    src/file_names.cpp
    src/json_depth.cpp
    src/linked_file.cpp
    src/package.cpp
    src/packing.cpp
    src/packing.hpp
    src/zip_numbers.hpp
)
add_library(spark3d::package ALIAS spark3d_package)

target_include_directories(spark3d_package
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_package
    PUBLIC
        spark3d_compile_options
    PRIVATE
        ZLIB::ZLIB
)

target_compile_features(spark3d_package PUBLIC cxx_std_20)
