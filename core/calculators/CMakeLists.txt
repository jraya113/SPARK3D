# Strength and life of standard machine parts from a few numbers. Pure math, without any geometry.
add_library(spark3d_calculators STATIC
    src/calculators.cpp
    src/drive_calculators.cpp
    src/joint_calculators.cpp
    src/load_calculators.cpp
    src/vehicle_calculator.cpp
)
add_library(spark3d::calculators ALIAS spark3d_calculators)

target_include_directories(spark3d_calculators
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(spark3d_calculators
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
    PRIVATE
        spark3d::constants
        spark3d::generators
        spark3d::mbd
)

target_compile_features(spark3d_calculators PUBLIC cxx_std_20)
