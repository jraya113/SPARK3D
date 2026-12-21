add_library(spark3d_automation STATIC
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
)

target_compile_features(spark3d_automation PUBLIC cxx_std_20)
