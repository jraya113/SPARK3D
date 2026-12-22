find_package(nlohmann_json CONFIG REQUIRED)

add_library(spark3d_mcp STATIC
    src/mcp_server.cpp
)
add_library(spark3d::mcp ALIAS spark3d_mcp)

target_include_directories(spark3d_mcp
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_mcp
    PUBLIC
        spark3d_compile_options
        spark3d::document
        spark3d::automation
    PRIVATE
        nlohmann_json::nlohmann_json
)

if(WIN32)
    target_link_libraries(spark3d_mcp PRIVATE ws2_32)
endif()

target_compile_definitions(spark3d_mcp PRIVATE SPARK3D_VERSION="${PROJECT_VERSION}")
target_compile_features(spark3d_mcp PUBLIC cxx_std_20)
