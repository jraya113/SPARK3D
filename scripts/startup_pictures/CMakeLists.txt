# Renders the parts in the pictures of the startup screen. Not part of the program: README.md says how to use it.
add_executable(spark3d_startup_part EXCLUDE_FROM_ALL
    draw_part.cpp
    drone.cpp
    gearbox.cpp
    house.cpp
    part_shapes.cpp
    part_shapes.hpp
    radial_engine.cpp
    rocket_engine.cpp
    safe.cpp
    turbo_wheel.cpp
)
target_include_directories(spark3d_startup_part SYSTEM PRIVATE ${OpenCASCADE_INCLUDE_DIR})
target_link_directories(spark3d_startup_part PRIVATE ${OpenCASCADE_LIBRARY_DIR})
target_link_libraries(spark3d_startup_part
    PRIVATE
        spark3d_compile_options
        spark3d::generators
        spark3d::render
        TKernel
        TKMath
        TKG3d
        TKGeomBase
        TKGeomAlgo
        TKBRep
        TKTopAlgo
        TKPrim
        TKBO
        TKBool
        TKFillet
        TKOffset
)
target_compile_features(spark3d_startup_part PRIVATE cxx_std_20)
