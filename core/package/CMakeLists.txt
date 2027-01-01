# Links neither Open CASCADE nor Qt, so that a server can read documents as well.
find_package(ZLIB REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

add_library(spark3d_package STATIC
    src/documents.cpp
    src/file_links.cpp
    src/file_names.cpp
    src/instruction_link.cpp
    src/instruction_steps.cpp
    src/json_depth.cpp
    src/linked_file.cpp
    src/manifest.cpp
    src/package.cpp
    src/packing.cpp
    src/packing.hpp
    src/part_numbers.cpp
    src/property_texts.cpp
    src/revisions.cpp
    src/safe_file.cpp
    src/sha256.cpp
    src/xml_reader.cpp
    src/zip_directory.cpp
    src/zip_directory.hpp
    src/zip_numbers.hpp
    src/zip_writer.cpp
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
        nlohmann_json::nlohmann_json
)

target_compile_features(spark3d_package PUBLIC cxx_std_20)
