# Finds the flat, round and free parts of the mesh of a 3D scanner, and compares a model with it.
add_library(spark3d_scan STATIC
    src/cover.cpp
    src/deviation.cpp
    src/exact.cpp
    src/free_pieces.cpp
    src/freeform.cpp
    src/outline.cpp
    src/outline.hpp
    src/placing.cpp
    src/regions.cpp
    src/region_search.cpp
    src/exact_search.cpp
    src/scan_mesh.cpp
    src/shapes.cpp
)
add_library(spark3d::scan ALIAS spark3d_scan)

target_include_directories(spark3d_scan PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

find_package(Threads REQUIRED)
target_link_libraries(spark3d_scan
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
    PRIVATE
        Threads::Threads
)

if(SPARK3D_CGAL_INCLUDE_DIR AND SPARK3D_BOOST_INCLUDE_DIR)
    # Its headers only. Nothing here needs its exact numbers, so GMP and MPFR are not linked.
    target_sources(spark3d_scan PRIVATE src/ransac.cpp)
    target_include_directories(spark3d_scan SYSTEM PRIVATE ${SPARK3D_CGAL_INCLUDE_DIR} ${SPARK3D_BOOST_INCLUDE_DIR})
    target_compile_definitions(spark3d_scan PRIVATE CGAL_DISABLE_GMP=1 CGAL_DISABLE_MPFR=1)
else()
    target_sources(spark3d_scan PRIVATE src/no_search.cpp)
endif()

target_compile_features(spark3d_scan PUBLIC cxx_std_20)
