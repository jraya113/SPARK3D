find_package(nlohmann_json CONFIG REQUIRED)

add_library(spark3d_automation STATIC
    src/check_collisions.cpp
    src/check_collisions.hpp
    src/draw_shapes.cpp
    src/feature_choices.cpp
    src/feature_choices.hpp
    src/feature_schema.cpp
    src/feature_schema.hpp
    src/list_geometry.cpp
    src/list_geometry.hpp
    src/model_api.cpp
    src/request_checks.cpp
    src/request_checks.hpp
    src/rule_engine.cpp
)
add_library(spark3d::automation ALIAS spark3d_automation)

target_include_directories(spark3d_automation
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_automation
    PUBLIC
        spark3d_compile_options
        spark3d::document
        spark3d::sketch
    PRIVATE
        nlohmann_json::nlohmann_json
        spark3d::rocketry
)

target_compile_features(spark3d_automation PUBLIC cxx_std_20)
