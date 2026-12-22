# Separate from spark3d_aircraft, because it needs JSBSim.
add_library(spark3d_aircraft_flight STATIC
    src/airplane_flight.cpp
    src/multirotor_flight.cpp
)
add_library(spark3d::aircraft_flight ALIAS spark3d_aircraft_flight)

target_include_directories(spark3d_aircraft_flight
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_aircraft_flight
    PUBLIC
        spark3d_compile_options
        spark3d::aircraft
        spark3d::flight
)

target_compile_features(spark3d_aircraft_flight PUBLIC cxx_std_20)
