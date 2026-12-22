add_library(spark3d_aircraft STATIC
    src/airfoil.cpp
    src/wing.cpp
    src/multirotor.cpp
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
        spark3d::kernel
)

target_compile_features(spark3d_aircraft PUBLIC cxx_std_20)
