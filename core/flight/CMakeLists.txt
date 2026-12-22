add_library(spark3d_flight STATIC
    src/flight_engine.cpp
    src/flight_record.cpp
)
add_library(spark3d::flight ALIAS spark3d_flight)

target_include_directories(spark3d_flight
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_flight
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
    PRIVATE
        JSBSim::JSBSim
)

target_compile_features(spark3d_flight PUBLIC cxx_std_20)
