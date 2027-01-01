# The materials with their properties. The data is in data/*.csv and becomes part of the program.
#
# Each line of a file is a text of its own, because compilers limit the length of a single one.
function(spark3d_embed_lines file variable)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${file}")
    file(READ "${file}" content)
    string(REPLACE "\r" "" content "${content}")
    string(REGEX REPLACE "\n+$" "" content "${content}")
    string(REPLACE "\n" ")csv\",\n    R\"csv(" content "${content}")
    set(${variable} "    R\"csv(${content})csv\"," PARENT_SCOPE)
endfunction()

spark3d_embed_lines("${CMAKE_CURRENT_SOURCE_DIR}/data/materials.csv" SPARK3D_MATERIAL_LINES)
spark3d_embed_lines("${CMAKE_CURRENT_SOURCE_DIR}/data/sources.csv" SPARK3D_SOURCE_LINES)
configure_file(src/material_data.cpp.in "${CMAKE_CURRENT_BINARY_DIR}/material_data.cpp" @ONLY)

add_library(spark3d_materials STATIC
    src/material_library.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/material_data.cpp"
)
add_library(spark3d::materials ALIAS spark3d_materials)

target_include_directories(spark3d_materials
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
)

target_link_libraries(spark3d_materials
    PUBLIC
        spark3d_compile_options
    PRIVATE
        spark3d::constants
)

target_compile_features(spark3d_materials PUBLIC cxx_std_20)
