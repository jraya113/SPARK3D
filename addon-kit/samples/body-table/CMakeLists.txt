# SPDX-FileCopyrightText: 2026 The SPARK3D contributors
# SPDX-License-Identifier: MIT

# An add-on for SPARK3D that is built on its own:
#
#   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
#   cmake --build build --config Release
#
# Then choose the folder build/body-table in SPARK3D, Addons > Add-On Manager > Add > From a Folder.
cmake_minimum_required(VERSION 3.21)
project(body_table VERSION 1.0 LANGUAGES CXX)

add_executable(body_table body_table.cpp)
target_compile_features(body_table PRIVATE cxx_std_20)
target_include_directories(body_table PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../cpp/include")
if(MSVC)
    target_compile_options(body_table PRIVATE /utf-8)
endif()

# The folder that SPARK3D takes
set(folder "${CMAKE_CURRENT_BINARY_DIR}/body-table")
configure_file(addon.json "${folder}/addon.json" COPYONLY)
set_target_properties(body_table PROPERTIES
    CXX_EXTENSIONS OFF
    RUNTIME_OUTPUT_DIRECTORY "$<1:${folder}>"
)
