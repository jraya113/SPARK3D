# Flights of a rocket with wind, a tilted rail and a parachute. Apart from the rest of rocketry,
# because it needs the flight engine, which is optional.
add_library(spark3d_rocket_flight STATIC
    src/landing_spread.cpp
    src/rocket_flight.cpp
)
add_library(spark3d::rocket_flight ALIAS spark3d_rocket_flight)

target_include_directories(spark3d_rocket_flight
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_rocket_flight
    PUBLIC
        spark3d_compile_options
        spark3d::rocketry
        spark3d::flight
)

target_compile_features(spark3d_rocket_flight PUBLIC cxx_std_20)
