find_package(nlohmann_json CONFIG REQUIRED)

add_library(spark3d_aircraft STATIC
    src/aerodynamics.cpp
    src/airfoil.cpp
    src/battery_types.cpp
    src/bought_drive.cpp
    src/fuselage.cpp
    src/wing.cpp
    src/multirotor.cpp
    src/propeller_estimate.cpp
    src/stall.cpp
    src/electric_drive.cpp
)
add_library(spark3d::aircraft ALIAS spark3d_aircraft)

target_include_directories(spark3d_aircraft
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_aircraft
    PUBLIC
        spark3d_compile_options
        spark3d::constants
        spark3d::hobby
        spark3d::kernel
    PRIVATE
        spark3d::process
        nlohmann_json::nlohmann_json
)

target_compile_features(spark3d_aircraft PUBLIC cxx_std_20)

# The program that calculates the flow around an airplane. See aerodynamics_program.cpp for why it is
# separate from the app.
if(flow5_FOUND)
    add_executable(spark3d_aerodynamics_program program/aerodynamics_program.cpp)
    # The app looks for it in its own folder.
    set_target_properties(spark3d_aerodynamics_program PROPERTIES
        OUTPUT_NAME "spark3d-aerodynamics"
        RUNTIME_OUTPUT_DIRECTORY "${SPARK3D_BINARY_DIR}/ui/shell"
    )
    # flow5 comes first, so that its panel.h is found before the one of ncurses.
    target_link_libraries(spark3d_aerodynamics_program
        PRIVATE
            spark3d_compile_options
            flow5::flow5
            nlohmann_json::nlohmann_json
    )
    target_compile_features(spark3d_aerodynamics_program PRIVATE cxx_std_20)
endif()
