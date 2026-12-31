find_package(nlohmann_json CONFIG REQUIRED)

add_library(spark3d_plugins STATIC
    src/new_plugin.cpp
    src/plugin.cpp
    src/plugin_answers.cpp
    src/plugin_folder.cpp
)
add_library(spark3d::plugins ALIAS spark3d_plugins)

target_include_directories(spark3d_plugins
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_plugins
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
    PRIVATE
        nlohmann_json::nlohmann_json
        spark3d::package
)

target_compile_features(spark3d_plugins PUBLIC cxx_std_20)
