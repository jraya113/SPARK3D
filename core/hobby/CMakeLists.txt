# Parts that people buy for models: motors, propellers, servos, batteries, and electronics, with what their makers
# publish about them. Only tables: nothing here needs another module or library.
add_library(spark3d_hobby STATIC
    src/airframe.cpp
    src/boards.cpp
    src/motors.cpp
    src/power.cpp
    src/servos.cpp
)
add_library(spark3d::hobby ALIAS spark3d_hobby)

target_include_directories(spark3d_hobby
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_hobby
    PUBLIC
        spark3d_compile_options
)

target_compile_features(spark3d_hobby PUBLIC cxx_std_20)
