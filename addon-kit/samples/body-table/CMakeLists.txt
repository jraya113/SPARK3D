# An add-on for SPARK3D that is built on its own:
#
#   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH=<folder of Qt>
#   cmake --build build --config Release
#
# Then choose the folder build/body-table in SPARK3D, Addons > Add-On Manager > Add > From a Folder.
cmake_minimum_required(VERSION 3.21)
project(body_table VERSION 1.0 LANGUAGES CXX)

find_package(Qt6 REQUIRED COMPONENTS Widgets)

# MODULE, because SPARK3D loads the library and nothing links to it.
add_library(body_table MODULE body_table.cpp)
target_compile_features(body_table PRIVATE cxx_std_20)
target_include_directories(body_table PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../include")
target_link_libraries(body_table PRIVATE Qt6::Widgets)

# The folder that SPARK3D takes
set(folder "${CMAKE_CURRENT_BINARY_DIR}/body-table")
configure_file(addon.json.in "${folder}/addon.json" @ONLY)
set_target_properties(body_table PROPERTIES
    PREFIX ""
    CXX_EXTENSIONS OFF
    CXX_VISIBILITY_PRESET hidden
    LIBRARY_OUTPUT_DIRECTORY "$<1:${folder}>"
)
