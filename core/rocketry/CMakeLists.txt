add_library(spark3d_rocketry STATIC
    src/aerodynamics.cpp
    src/atmosphere.cpp
    src/flight_setup.cpp
    src/flutter.cpp
    src/parts_catalog.cpp
    src/mass_properties.cpp
    src/materials.cpp
    src/inflate.cpp
    src/inflate.hpp
    src/motor.cpp
    src/openrocket_file.cpp
    src/recovery.cpp
    src/rail_buttons.cpp
    src/rocket_design.cpp
    src/staging.cpp
    src/tubes.cpp
    src/vertical_flight.cpp
)
add_library(spark3d::rocketry ALIAS spark3d_rocketry)

target_include_directories(spark3d_rocketry
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_rocketry
    PUBLIC
        spark3d_compile_options
        spark3d::constants
    PRIVATE
        spark3d::package
)

target_compile_features(spark3d_rocketry PUBLIC cxx_std_20)
