find_package(nlohmann_json CONFIG REQUIRED)

# Separate from spark3d_aircraft, because it needs JSBSim.
add_library(spark3d_aircraft_flight STATIC
    src/aero_table.hpp
    src/airplane_autopilot.cpp
    src/airplane_flight.cpp
    src/drive_json.cpp
    src/drive_json.hpp
    src/flight_plan.cpp
    src/mass_items.cpp
    src/multirotor_flight.cpp
    src/own_design.cpp
    src/performance.cpp
    src/ready_designs.cpp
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
    PRIVATE
        spark3d::package
        nlohmann_json::nlohmann_json
)

target_compile_features(spark3d_aircraft_flight PUBLIC cxx_std_20)
