find_package(Qt6 COMPONENTS Core Network REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED)

add_library(spark3d_motors STATIC
    src/thrustcurve.cpp
)
add_library(spark3d::motors ALIAS spark3d_motors)

target_include_directories(spark3d_motors
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_motors
    PUBLIC
        spark3d_compile_options
        spark3d::rocketry
        Qt6::Core
        Qt6::Network
    PRIVATE
        nlohmann_json::nlohmann_json
)

target_compile_features(spark3d_motors PUBLIC cxx_std_20)
