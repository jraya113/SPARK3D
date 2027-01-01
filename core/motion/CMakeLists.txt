add_library(spark3d_motion STATIC
    src/chrono_engine.cpp
    src/chrono_joints.cpp
    src/chrono_joints.hpp
    src/convex_pieces.cpp
    src/holds.cpp
    src/live_motion.cpp
    src/motion_study.cpp
    src/run_motion.cpp
    src/study_scene.cpp
    src/vectors.hpp
)
add_library(spark3d::motion ALIAS spark3d_motion)

find_package(Threads REQUIRED)

target_include_directories(spark3d_motion
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_include_directories(spark3d_motion SYSTEM
    PRIVATE
        ${CHRONO_INCLUDE_DIRS}
        ${SPARK3D_VHACD_INCLUDE_DIR}
)

# Only the engine. The package also names models of robots.
set(_chrono_engine ${CHRONO_LIBRARIES})
list(FILTER _chrono_engine INCLUDE REGEX "ChronoEngine\\.")

target_link_libraries(spark3d_motion
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
        spark3d::assembly
        spark3d::document
    PRIVATE
        spark3d::constants
        ${_chrono_engine}
        nlohmann_json::nlohmann_json
        Threads::Threads
)

target_compile_features(spark3d_motion PUBLIC cxx_std_20)
