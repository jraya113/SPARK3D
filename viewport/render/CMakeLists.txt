find_package(Threads REQUIRED)

# Makes photorealistic pictures by following light through the scene, on the processor.
add_library(spark3d_render STATIC
    include/spark3d/render/building_looks.hpp
    include/spark3d/render/image.hpp
    include/spark3d/render/material.hpp
    include/spark3d/render/renderer.hpp
    include/spark3d/render/scene.hpp
    include/spark3d/render/shape_mesh.hpp
    include/spark3d/render/trees.hpp
    include/spark3d/render/vec.hpp
    src/building_looks.cpp
    src/building_patterns.cpp
    src/building_patterns.hpp
    src/denoiser.cpp
    src/denoiser.hpp
    src/environment.cpp
    src/lamps.cpp
    src/environment.hpp
    src/geometry.cpp
    src/geometry.hpp
    src/image.cpp
    src/material_library.cpp
    src/noise.cpp
    src/noise.hpp
    src/ray_tree.cpp
    src/ray_tree.hpp
    src/reflection.cpp
    src/renderer.cpp
    src/path_tracer.cpp
    src/sampling.hpp
    src/shape_mesh.cpp
    src/smoothing.cpp
    src/surface.cpp
    src/surface.hpp
    src/trees.cpp
)
add_library(spark3d::render ALIAS spark3d_render)

target_include_directories(spark3d_render PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_include_directories(spark3d_render SYSTEM PRIVATE ${OpenCASCADE_INCLUDE_DIR})
target_link_directories(spark3d_render PRIVATE ${OpenCASCADE_LIBRARY_DIR})
target_link_libraries(spark3d_render
    PUBLIC
        spark3d_compile_options
        spark3d::kernel
        Threads::Threads
    PRIVATE
        TKernel
        TKMath
        TKG3d
        TKBRep
        TKTopAlgo
        TKMesh
)
# Faster and cleaner pictures. Without these two, the renderer uses its own code.
if(TARGET embree)
    target_link_libraries(spark3d_render PRIVATE embree)
    target_compile_definitions(spark3d_render PRIVATE SPARK3D_HAS_EMBREE)
endif()
if(TARGET OpenImageDenoise)
    target_link_libraries(spark3d_render PRIVATE OpenImageDenoise)
    target_compile_definitions(spark3d_render PRIVATE SPARK3D_HAS_DENOISER)
endif()
target_compile_features(spark3d_render PUBLIC cxx_std_20)
