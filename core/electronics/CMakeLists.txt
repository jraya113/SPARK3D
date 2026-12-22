find_package(nlohmann_json CONFIG REQUIRED)

add_library(spark3d_electronics STATIC
    src/device.cpp
    src/kicad_board.cpp
    src/kicad_cli.cpp
)
add_library(spark3d::electronics ALIAS spark3d_electronics)

target_include_directories(spark3d_electronics
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_electronics
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
    PRIVATE
        spark3d::process
        nlohmann_json::nlohmann_json
)

target_compile_features(spark3d_electronics PUBLIC cxx_std_20)

# Turning a board into a device reads STEP files, which needs the I/O pipeline.
if(TARGET spark3d::io)
    target_sources(spark3d_electronics PRIVATE src/kicad_device.cpp)
    target_link_libraries(spark3d_electronics PRIVATE spark3d::io)
endif()
